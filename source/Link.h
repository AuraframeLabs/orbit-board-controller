#pragma once
#include "PerformanceProtocol.h"
#include <array>
#include <juce_core/juce_core.h>
#include <atomic>
#include <mutex>

class OrbitLink final : private juce::Thread {
public:
    OrbitLink() : juce::Thread("Orbit Board network") {}
    ~OrbitLink() override { stopThread(1000); }

    bool arm(uint32_t code, uint32_t instance, int initialBank = 0)
    {
        const std::scoped_lock lock(mutex);
        if (armedCode == code && armedInstance == instance && socket) return true;
        if (!socket) {
            auto opened = std::make_unique<juce::DatagramSocket>(false);
            if (!opened->bindToPort(ORBIT_PORT, "0.0.0.0")) return false;
            socket = std::move(opened);
        }
        armedCode = code;
        armedInstance = instance;
        setBank(initialBank);
        sender = {};
        peerSession = 0;
        seenAt = 0;
        remote.store(0, std::memory_order_relaxed);
        if (!isThreadRunning()) startThread();
        return true;
    }

    void disarm(uint32_t instance)
    {
        const std::scoped_lock lock(mutex);
        if (armedInstance != instance) return;
        armedCode = armedInstance = 0;
        setBank(0);
        peerSession = 0;
        seenAt = 0;
        remote.store(0, std::memory_order_relaxed);
    }

    bool isArmed(uint32_t instance)
    {
        const std::scoped_lock lock(mutex);
        return armedInstance == instance;
    }

    struct Live {
        std::array<float, 4> axes{};
        int buttons = 0;
        bool connected = false;
    };

    Live live(uint32_t instance) const noexcept
    {
        Live result;
        const auto value = remote.load(std::memory_order_relaxed);
        if ((value >> 40) != instance) return result;
        result.buttons = static_cast<int>(value & 255);
        result.connected = true;
        for (size_t i = 0; i < result.axes.size(); ++i)
            result.axes[i] = (static_cast<int>((value >> (8 + i * 8)) & 255) - 127) / 127.0f;
        return result;
    }

    bool connected(uint32_t instance) const noexcept { return live(instance).connected; }
    int buttons(uint32_t instance) const noexcept { return live(instance).buttons; }

    struct Update {
        int bank = 0;
        std::array<uint8_t, ORBIT_ACTION_COUNT> presses{};
    };

    Update sync(uint32_t instance, int localBank, uint8_t options, uint16_t rhythm, uint32_t motion, uint32_t chain)
    {
        const std::scoped_lock lock(mutex);
        if (armedInstance != instance) return {localBank, {}};
        feedbackOptions = options;
        feedbackRhythm = rhythm;
        feedbackMotion = motion;
        feedbackChain = chain;
        if (!bankPending) bank = localBank;
        bankPending = false;
        const Update result{bank, pendingPresses};
        pendingPresses.fill(0);
        return result;
    }


private:
    void setBank(int value)
    {
        bank = value;
        peerCounter = 0;
        bankPending = false;
        pendingPresses.fill(0);
        peerPresses.fill(0);
        feedbackOptions = 0;
        feedbackRhythm = 0;
        feedbackMotion = feedbackChain = 0;
    }

    void run() override
    {
        while (!threadShouldExit()) {
            const int ready = socket->waitUntilReady(true, 25);
            uint8_t bytes[ORBIT_PERFORMANCE_PACKET + 1]{};
            juce::String incoming;
            int port = 0;
            const int size = ready == 1 ? socket->read(bytes, sizeof bytes, false, incoming, port) : 0;
            OrbitPacket message{};
            const auto now = juce::Time::getMillisecondCounter();
            const std::scoped_lock lock(mutex);
            const bool fresh = peerSession != 0 && now - seenAt < 250;
            if (!fresh) remote.store(0, std::memory_order_relaxed);
            if ((size != ORBIT_PACKET && size != ORBIT_V4_PERFORMANCE_PACKET && size != ORBIT_V5_PERFORMANCE_PACKET && size != ORBIT_PERFORMANCE_PACKET)
                || !orbit_decode(&message, bytes, ORBIT_PACKET) || message.kind != ORBIT_STATE
                || message.code != armedCode || port <= 0) continue;
            OrbitPerformance performance{};
            const bool extended = size != ORBIT_PACKET;
            const bool motionSupported = size >= ORBIT_V5_PERFORMANCE_PACKET;
            if (extended && !orbit_decode_performance(&performance, bytes, size, ORBIT_STATE)) continue;
            const auto distance = static_cast<uint16_t>(message.sequence - sequence);
            const bool samePeer = sender == incoming && peerPort == port && peerSession == message.session;
            if ((fresh && !samePeer) || (samePeer && (distance == 0 ||
                (distance > 32767 && now - seenAt < 1000)))) continue;
            if (!samePeer) peerCounter = message.bank & ORBIT_BANK_MASK;
            if (message.bank & ORBIT_BANK_META) {
                const int nextCounter = message.bank & ORBIT_BANK_MASK;
                if (nextCounter != peerCounter) {
                    bank = (bank + nextCounter - peerCounter + 4) & ORBIT_BANK_MASK;
                    bankPending = true;
                }
                peerCounter = nextCounter;
                message.bank = static_cast<uint8_t>(ORBIT_BANK_META | bank);
            }
            peerSession = message.session;
            sender = incoming;
            peerPort = port;
            sequence = message.sequence;
            seenAt = now;
            uint64_t frame = (static_cast<uint64_t>(armedInstance) << 40) | message.buttons | performance.flags;
            for (size_t i = 0; i < 4; ++i)
                frame |= static_cast<uint64_t>(performance.axes[i] + 127) << (8 + i * 8);
            remote.store(frame, std::memory_order_relaxed);
            if (extended) {
                for (size_t i = 0; i < pendingPresses.size(); ++i) {
                    if (21 + i >= static_cast<size_t>(size)) continue;
                    const auto delta = static_cast<uint8_t>(performance.actions[i] - peerPresses[i]);
                    if (samePeer && delta <= 16)
                        pendingPresses[i] = static_cast<uint8_t>(pendingPresses[i] + delta);
                    peerPresses[i] = performance.actions[i];
                }
            }
            message.kind = ORBIT_ACK;
            orbit_encode(bytes, &message);
            if (extended) {
                OrbitPerformance reply{};
                reply.flags = feedbackOptions;
                reply.actions[0] = static_cast<uint8_t>(feedbackRhythm >> 8);
                reply.actions[1] = static_cast<uint8_t>(feedbackRhythm);
                if (motionSupported) {
                    reply.flags |= static_cast<uint8_t>((feedbackMotion >> 24) & 24u);
                    reply.actions[2] = static_cast<uint8_t>(feedbackMotion);
                    reply.actions[3] = static_cast<uint8_t>(feedbackMotion >> 8);
                    reply.actions[4] = static_cast<uint8_t>(feedbackMotion >> 16);
                }
                if (size == ORBIT_PERFORMANCE_PACKET)
                    for (int i=0; i<4; ++i) reply.actions[5+i] = static_cast<uint8_t>(feedbackChain >> (i*8));
                orbit_encode_performance(bytes, &reply);
            }
            socket->write(incoming, port, bytes, size);
        }
    }

    std::mutex mutex;
    std::unique_ptr<juce::DatagramSocket> socket;
    std::atomic<uint64_t> remote{0};
    uint32_t armedCode = 0, armedInstance = 0, peerSession = 0, seenAt = 0;
    uint16_t sequence = 0;
    int peerPort = 0, bank = 0, peerCounter = 0;
    bool bankPending = false;
    std::array<uint8_t, ORBIT_ACTION_COUNT> pendingPresses{}, peerPresses{};
    uint8_t feedbackOptions = 0;
    uint16_t feedbackRhythm = 0;
    uint32_t feedbackMotion = 0, feedbackChain = 0;
    juce::String sender;
};
