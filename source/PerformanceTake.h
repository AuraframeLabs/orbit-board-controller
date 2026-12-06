#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <vector>

namespace orbit {

struct TakeControls {
    std::array<float, 4> axes{};
    uint16_t rhythm = 0;
    uint8_t buttons = 0, options = 0, bank = 0, timing = 0, answerDelay = 1;

    bool operator==(const TakeControls& other) const noexcept
    {
        return axes == other.axes && rhythm == other.rhythm && buttons == other.buttons
            && options == other.options && bank == other.bank && timing == other.timing
            && answerDelay == other.answerDelay;
    }
};

struct TakeEvent {
    double beat = 0;
    TakeControls controls;
};

struct TakeData {
    double start = 0, end = 0;
    std::vector<TakeEvent> events;

    bool empty() const noexcept { return events.empty(); }
};

// Completed takes cross the audio/message boundary through one preallocated
// exchange buffer. The audio thread never waits on project state or the UI.
class PerformanceTake {
public:
    static constexpr size_t limit = 16384;
    enum class Status { idle, armed, recording, saved, full };

    PerformanceTake()
    {
        for (auto* buffer : {&active, &working, &exchange}) buffer->events.reserve(limit);
    }

    void setRecord(bool enabled) noexcept
    {
        record.store(enabled, std::memory_order_release);
        if (enabled) status.store(Status::armed, std::memory_order_relaxed);
    }
    bool recordEnabled() const noexcept { return record.load(std::memory_order_acquire); }

    void setReplay(bool enabled) noexcept
    {
        replay.store(enabled, std::memory_order_relaxed);
    }
    bool replayEnabled() const noexcept { return replay.load(std::memory_order_relaxed); }

    Status currentStatus() const noexcept { return status.load(std::memory_order_relaxed); }
    int eventCount() const noexcept { return publishedSize.load(std::memory_order_relaxed); }
    float shownStart() const noexcept { return rangeStart.load(std::memory_order_relaxed); }
    float shownEnd() const noexcept { return rangeEnd.load(std::memory_order_relaxed); }

    TakeData snapshot() const
    {
        const std::scoped_lock lock(mutex);
        return exchange;
    }

    void restore(TakeData data, bool enabled)
    {
        const std::scoped_lock lock(mutex);
        copy(exchange, data);
        updateSummary(exchange);
        requestedLoad.store(true, std::memory_order_release);
        record.store(false, std::memory_order_release);
        replay.store(enabled && !exchange.empty(), std::memory_order_relaxed);
        status.store(exchange.empty() ? Status::idle : Status::saved, std::memory_order_relaxed);
    }

    void process(double beat, double beatPerFrame, int frames, bool usableClock, bool realtime,
                 const TakeControls& controls)
    {
        transfer();
        playing = usableClock;
        if (inProgress) {
            const double tolerance = std::max(1.0e-7, beatPerFrame * 3.0);
            const bool discontinuity = usableClock && std::abs(beat - priorEnd) > tolerance;
            if (!recordEnabled() || !usableClock || discontinuity || !realtime) finish(priorEnd);
        }
        if (!inProgress && recordEnabled() && usableClock && realtime) {
            working.events.clear();
            working.start = beat;
            priorEnd = beat;
            hasPerformance = false;
            inProgress = true;
            status.store(Status::recording, std::memory_order_relaxed);
        }
        if (inProgress) {
            const bool needsEvent = working.empty() || !(working.events.back().controls == controls);
            if (needsEvent) {
                if (working.events.size() == limit) {
                    finish(priorEnd, Status::full);
                } else {
                    if (working.empty() || beat > working.events.back().beat)
                        working.events.push_back({beat, controls});
                    else
                        working.events.back().controls = controls;
                    hasPerformance = hasPerformance || controls.buttons != 0 || controls.options != 0 ||
                                     controls.rhythm != 0 ||
                                     std::any_of(controls.axes.begin(), controls.axes.end(),
                                                 [](float position) { return position != 0; }) ||
                                     working.events.size() > 1;
                }
            }
            if (inProgress) priorEnd = beat + beatPerFrame * frames;
        } else if (!recordEnabled() && currentStatus() == Status::armed) {
            status.store(active.empty() ? Status::idle : Status::saved, std::memory_order_relaxed);
        }
        transfer();
    }

    bool shouldReplay() const noexcept
    {
        return playing && replayEnabled() && !recordEnabled() && !active.empty();
    }

    struct Section {
        TakeControls controls;
        double nextBeat = std::numeric_limits<double>::infinity();
    };

    Section section(double at) const
    {
        // Rounding tolerances account for host readback at exactly an event.
        constexpr double epsilon = 1.0e-9;
        if (active.empty()) return {};
        if (at + epsilon < active.start) return {{}, active.start};
        if (at + epsilon >= active.end) {
            TakeControls tail;
            tail.options = active.events.back().controls.options & 1u; // Allow an Answer Back tail after release.
            tail.answerDelay = active.events.back().controls.answerDelay;
            return {tail};
        }
        const auto next = std::upper_bound(active.events.begin(), active.events.end(), at + epsilon,
                                            [](double beat, const auto& event) { return beat < event.beat; });
        return {next == active.events.begin() ? TakeControls{} : (next - 1)->controls,
                next == active.events.end() ? active.end : next->beat};
    }

private:
    static void copy(TakeData& dst, const TakeData& source)
    {
        dst.start = source.start;
        dst.end = source.end;
        dst.events.assign(source.events.begin(), source.events.end());
    }

    void updateSummary(const TakeData& take) noexcept
    {
        rangeStart.store(static_cast<float>(take.start), std::memory_order_relaxed);
        rangeEnd.store(static_cast<float>(take.end), std::memory_order_relaxed);
        publishedSize.store(static_cast<int>(take.events.size()), std::memory_order_relaxed);
    }

    void finish(double end, Status reason = Status::saved)
    {
        inProgress = false;
        record.store(false, std::memory_order_release);
        if (hasPerformance && !working.empty() && end > working.start && end > working.events.back().beat) {
            working.end = end;
            std::swap(active, working);
            replay.store(true, std::memory_order_relaxed);
            needsPublication = true;
            updateSummary(active);
            status.store(reason, std::memory_order_relaxed);
        } else {
            status.store(active.empty() ? Status::idle : Status::saved, std::memory_order_relaxed);
        }
    }

    void transfer()
    {
        if (!needsPublication && !requestedLoad.load(std::memory_order_acquire)) return;
        const std::unique_lock lock(mutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        if (requestedLoad.exchange(false, std::memory_order_acq_rel)) {
            copy(active, exchange);
            inProgress = false;
        } else if (needsPublication) {
            copy(exchange, active);
        }
        needsPublication = false;
    }

    TakeData active, working, exchange;
    mutable std::mutex mutex;
    std::atomic<bool> record{false}, replay{false}, requestedLoad{false};
    std::atomic<Status> status{Status::idle};
    std::atomic<int> publishedSize{0};
    std::atomic<float> rangeStart{0}, rangeEnd{0};
    double priorEnd = 0;
    bool inProgress = false, hasPerformance = false, needsPublication = false, playing = false;
};

}
