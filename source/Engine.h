#pragma once
#include "protocol.h"
#include "Banks.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace orbit {
struct Stereo { float left = 0, right = 0; };

class Engine {
public:
    void prepare(double sampleRate)
    {
        rate = std::max(8000.0, sampleRate);
        history.assign(static_cast<size_t>(rate * 2) + 2, {});
        frozen.assign(static_cast<size_t>(rate * 0.75) + 4, {});
        delay.assign(static_cast<size_t>(rate * 1.2) + 2, {});
        reset();
    }

    void reset()
    {
        std::fill(history.begin(), history.end(), Stereo{});
        std::fill(delay.begin(), delay.end(), Stereo{});
        head = delayHead = seen = heldSlice = repeatPhase = phraseStart = 0;
        chop = phrase = echo = 0;
        echoFilter = {};
        phraseFilter = {};
        lastStep = -1;
        punchFrames = 0;
        phraseWasHeld = false;
        freeBeat = 0;
        playing = false;
    }

    void beginBlock(double bpm, bool isRunning, bool hasPpq, double ppq, int buttons,
                    float mixAmount, float feedbackAmount, bool pocketTiming = false, int bank = 0)
    {
        if (delay.empty()) return;
        selectedBank = std::clamp(bank, 0, ORBIT_BANK_COUNT - 1);
        bpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 40.0, 240.0);
        beatSpacing = bpm / (60.0 * rate);
        const int nextSlice = std::max(4, static_cast<int>(std::round(0.25 / beatSpacing)));
        if (nextSlice != slice) { lastStep = -1; punchFrames %= 4 * nextSlice; }
        slice = nextSlice;
        echoLength = std::clamp(static_cast<int>(std::round(0.75 / beatSpacing)), 1,
                                static_cast<int>(delay.size()) - 1);
        if (isRunning && hasPpq && std::isfinite(ppq)) {
            const auto nextBeat = normalBeat(ppq);
            if (!playing || std::abs(std::remainder(nextBeat - freeBeat, 4.0)) > beatSpacing * 2.5) {
                lastStep = -1;
                seen = 0;
                heldSlice = 0;
            }
            freeBeat = nextBeat;
        }
        playing = isRunning;
        if (pocketTiming != pocket) { lastStep = -1; punchFrames = 0; }
        pocket = pocketTiming;
        mask = buttons;
        mix = std::clamp(mixAmount, 0.0f, 1.0f);
        feedback = std::clamp(feedbackAmount, 0.0f, 0.72f);
    }

    Stereo tick(Stereo input)
    {
        if (history.empty()) return input;
        const bool wantPhrase = (mask & ORBIT_PHRASE) != 0;
        if (wantPhrase && !phraseWasHeld && !pocket) {
            punchFrames = 0;
            lastStep = -1;
        }
        phraseWasHeld = wantPhrase;
        const int step = pocket ? std::min(15, static_cast<int>(freeBeat * 4.0)) : 12 + punchFrames / slice;
        const int phase = pocket ? std::max(0, static_cast<int>((freeBeat - step * 0.25) / beatSpacing + 0.5))
                                 : punchFrames % slice;
        if (!pocket && (wantPhrase || phrase > 0)) punchFrames = (punchFrames + 1) % (4 * slice);
        if (step != lastStep) {
            lastStep = step;
            phraseStart = wrap(head - slice, static_cast<int>(history.size()));
            phraseValid = seen >= slice;
            activeBank = selectedBank;
            phraseFilter = input;
        }

        const bool wantChop = !wantPhrase && (mask & ORBIT_CHOP) != 0;
        Stereo output = input;

        if (wantChop && heldSlice == 0 && seen >= slice * 2) {
            heldSlice = slice * 2;
            const int start = wrap(head - heldSlice, static_cast<int>(history.size()));
            const int first = std::min(heldSlice, static_cast<int>(history.size()) - start);
            std::copy_n(history.data() + start, first, frozen.data());
            std::copy_n(history.data(), heldSlice - first, frozen.data() + first);
            repeatPhase = 0;
        }
        chop = smooth(chop, wantChop && heldSlice > 0, 220.0);
        phrase = smooth(phrase, wantPhrase, 260.0);
        if (heldSlice > 0 && chop > 0) {
            output = blend(input, frozen[static_cast<size_t>(repeatPhase)],
                           chop * mix * seam(repeatPhase, heldSlice));
            repeatPhase = (repeatPhase + 1) % heldSlice;
        } else if (chop == 0) {
            heldSlice = 0;
        }

        if (phrase > 0 && step >= 12 && phase < slice) {
            const auto action = banks[static_cast<size_t>(activeBank)][static_cast<size_t>(step - 12)];
            output = processPhrase(action, output, phase);
        }

        const auto tap = delay[static_cast<size_t>(wrap(delayHead - echoLength, static_cast<int>(delay.size())))];
        const auto coefficient = static_cast<float>(9000.0 / (rate + 9000.0));
        echoFilter = blend(echoFilter, tap, coefficient);
        echo = smooth(echo, (mask & ORBIT_ECHO) != 0, 200.0);
        delay[static_cast<size_t>(delayHead)] = {
            output.left * echo * 0.72f + echoFilter.right * feedback,
            output.right * echo * 0.72f + echoFilter.left * feedback
        };
        output.left += echoFilter.left * mix * 0.55f;
        output.right += echoFilter.right * mix * 0.55f;
        history[static_cast<size_t>(head)] = input;
        if (++head == static_cast<int>(history.size())) head = 0;
        if (++delayHead == static_cast<int>(delay.size())) delayHead = 0;
        seen = std::min(seen + 1, static_cast<int>(history.size()));
        freeBeat += beatSpacing;
        if (freeBeat >= 4.0) freeBeat -= 4.0;
        return output;
    }

private:
    double rate = 48000, freeBeat = 0, beatSpacing = 1.0 / 24000.0;
    bool playing = false, phraseValid = false, phraseWasHeld = false, pocket = false;
    int head = 0, delayHead = 0, seen = 0, heldSlice = 0, repeatPhase = 0;
    int phraseStart = 0, lastStep = -1, slice = 6000, echoLength = 18000, mask = 0, punchFrames = 0;
    float chop = 0, phrase = 0, echo = 0, mix = 1, feedback = 0.44f;
    enum class Action { dry, chop2, chop4, chop8, reverse, reverse2, octaveUp, octaveDown, lowPass, gate };
    inline static constexpr std::array<std::array<Action, 4>, ORBIT_BANK_COUNT> banks{{
        {Action::chop2, Action::reverse, Action::octaveUp, Action::chop4},
        {Action::reverse, Action::dry, Action::reverse2, Action::chop2},
        {Action::lowPass, Action::dry, Action::octaveDown, Action::octaveUp},
        {Action::chop4, Action::gate, Action::reverse2, Action::chop8}
    }};
    int selectedBank = 0, activeBank = 0;
    Stereo echoFilter, phraseFilter;
    std::vector<Stereo> history, delay, frozen;

    static int wrap(int index, int size) { return index < 0 ? index + size : index >= size ? index - size : index; }
    static double normalBeat(double beat) { beat = std::fmod(beat, 4.0); return beat < 0 ? beat + 4.0 : beat; }
    static Stereo blend(Stereo a, Stereo b, float amount)
    {
        return {a.left + (b.left - a.left) * amount, a.right + (b.right - a.right) * amount};
    }
    float smooth(float value, bool on, double reciprocalTime) const
    {
        auto delta = static_cast<float>(reciprocalTime / rate);
        return std::clamp(value + (on ? delta : -delta), 0.0f, 1.0f);
    }
    float seam(int position, int length) const
    {
        return std::clamp(static_cast<float>(std::min(position, length - 1 - position) * (390.0 / rate)),
                          0.0f, 1.0f);
    }
    Stereo read(int start, int offset) const
    {
        return history[static_cast<size_t>(wrap(start + offset, static_cast<int>(history.size())))];
    }
    Stereo processPhrase(Action action, Stereo dry, int phase)
    {
        const float amount = phrase * mix;
        if (action == Action::dry) return dry;
        if (action == Action::gate) {
            if (phase < slice / 2) return dry;
            return blend(dry, {}, amount * seam(phase - slice / 2, slice - slice / 2));
        }
        if (action == Action::lowPass) {
            const auto progress = static_cast<float>(phase) / slice;
            const auto corner = 6.2831853f * (240.0f + 5300.0f * (1.0f - progress * progress));
            const auto coefficient = static_cast<float>(corner / (rate + corner));
            phraseFilter = blend(phraseFilter, dry, coefficient);
            return blend(dry, phraseFilter, amount * seam(phase, slice));
        }
        if (!phraseValid) return dry;

        const int repeats = action == Action::chop8 ? 8 : action == Action::chop4 ? 4 :
                            (action == Action::reverse || action == Action::octaveDown) ? 1 : 2;
        const int repeat = (phase * repeats) / slice;
        const int first = (repeat * slice + repeats - 1) / repeats;
        const int next = ((repeat + 1) * slice + repeats - 1) / repeats;
        const int local = phase - first;
        Stereo wet;
        switch (action) {
            case Action::octaveUp:
                wet = octaveUp(std::min(local * 2, slice - 1));
                break;
            case Action::octaveDown:
                wet = read(phraseStart, local / 2);
                if (local & 1) wet = blend(wet, read(phraseStart, (local / 2) + 1), 0.5f);
                break;
            case Action::reverse:
            case Action::reverse2:
                wet = read(phraseStart, slice - 1 - local);
                break;
            default:
                wet = read(phraseStart, local);
                break;
        }
        return blend(dry, wet, amount * seam(local, next - first));
    }

    Stereo octaveUp(int offset) const
    {
        constexpr std::array<int, 5> offsets{-3, -1, 0, 1, 3};
        constexpr std::array<float, 5> weights{-0.0456359f, 0.2956359f, 0.5f, 0.2956359f, -0.0456359f};
        Stereo result;
        for (size_t i = 0; i < offsets.size(); ++i) {
            auto frame = read(phraseStart, std::clamp(offset + offsets[i], 0, slice - 1));
            result.left += frame.left * weights[i];
            result.right += frame.right * weights[i];
        }
        return result;
    }
};
}
