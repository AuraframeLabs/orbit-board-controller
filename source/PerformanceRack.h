#pragma once
#include "Engine.h"
#include "SpectralSmear.h"
#include <cstdint>

namespace orbit {
struct RackControls {
    bool half = false, freeze = false, phrase = false, answer = false, bass = false, scene = false;
    float glide = 0, speed = 0, scan = 0, spread = 0, smear = 0, morph = 0, depth = 1;
    int answerEighths = 1;
    uint16_t rhythm = 0;
};

class PerformanceRack {
public:
    void prepare(double sampleRate)
    {
        rate = std::max(8000.0, sampleRate);
        recent.allocate(rate * 3.0);
        played.allocate(rate * 1.0);
        pitch.allocate(rate * 0.13);
        halfAudio.resize(static_cast<size_t>(rate * 1.51) + 4);
        grainsAudio.resize(static_cast<size_t>(rate * 0.58) + 4);
        answerAudio.resize(static_cast<size_t>(rate * 0.40) + 4);
        spectral.prepare(rate);
        splitAlpha = 1.0f - static_cast<float>(std::exp(-6.2831853 * 160.0 / rate));
        reset();
    }

    void reset()
    {
        recent.clear(); played.clear(); pitch.clear();
        spectral.reset();
        historyFrames = halfLength = grainLength = answerLength = 0;
        halfPosition = answerPosition = 0;
        answerWait = -1;
        phraseWasHeld = false;
        halfMix = freezeMix = glideMix = smearMix = sceneMix = bassMix = 0;
        rhythmGain = 1;
        scenePosition = 0.5f;
        glideRatio = 1;
        glidePhase = 0;
        grainPhase = {};
        grainStart = {};
        grainWidth = 0.5f;
        glideSpan = rate * 0.040;
        wasBending = false;
        dryFilters = {};
        wetFilters = {};
        step = 0;
        clock = 0;
    }

    void beginBlock(double bpm, bool running, bool validPpq, double ppq, const RackControls& inputs)
    {
        if (running && validPpq && std::isfinite(ppq)) clock = barPosition(ppq);
        bpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 40.0, 240.0);
        beatFrames = static_cast<int>(std::round(rate * 60.0 / bpm));
        increment = bpm / (60.0 * rate);
        controls = inputs;
    }

    int tapStep() const { return static_cast<int>(std::floor(clock * 4.0 + 0.5)) & 15; }
    int activeStep() const { return step; }

    Stereo tick(Stereo dry, Stereo base)
    {
        if (recent.data.empty()) return base;
        const float depth = controls.depth;
        step = std::min(15, static_cast<int>(clock * 4.0));
        const float stepPhase = static_cast<float>(clock * 4.0 - step);
        sceneMix = ease(sceneMix, controls.scene ? 1.0f : 0.0f, 115.0f);
        scenePosition = ease(scenePosition, (controls.morph + 1.0f) * 0.5f, 75.0f);
        const float sceneGrain = sceneMix * (1.0f - scenePosition) * 0.75f;
        const float sceneRhythm = sceneMix * scenePosition * 0.75f;
        captureIfNeeded(sceneGrain);
        Stereo output = base;

        halfMix = ramp(halfMix, controls.half && halfLength > 0, 200.0f);
        if (halfMix > 0.0f && halfLength > 0) {
            const auto wet = sample(halfAudio, halfLength, halfPosition);
            const auto boundary = std::min(halfPosition, halfLength - 1.0 - halfPosition);
            const float window = std::clamp(static_cast<float>(boundary * (350.0 / rate)), 0.0f, 1.0f);
            output = mix(output, wet, halfMix * window * depth);
            halfPosition += 0.5;
            if (halfPosition >= halfLength) halfPosition -= halfLength;
        } else if (!controls.half) {
            halfLength = 0;
        }

        if (sceneRhythm > 0.0001f && historyFrames >= beatFrames * 3 / 4) {
            const int slice = std::max(8, beatFrames / 8);
            const int phase = std::min(slice - 1, static_cast<int>(stepPhase * slice * 2.0f) % slice);
            const auto chop = recent.read(static_cast<float>(slice * 3 - phase));
            const auto echo = recent.read(static_cast<float>(beatFrames * 3 / 4));
            const float boundary = static_cast<float>(std::min(phase, slice - 1 - phase));
            const float fade = std::min(1.0f, boundary * static_cast<float>(480.0 / rate));
            output = mix(output, {chop.left + echo.right * 0.21f, chop.right + echo.left * 0.21f},
                         sceneRhythm * fade * depth);
        }

        freezeMix = ramp(freezeMix, controls.freeze && grainLength > 0, 130.0f);
        const float freezeAmount = std::max(freezeMix, sceneGrain);
        if (freezeAmount > 0.0001f && grainLength > 0)
            output = mix(output, grain(), freezeAmount * 0.88f * depth);
        else if (!controls.freeze && sceneGrain <= 0.0001f)
            grainLength = 0;

        const bool bend = controls.phrase && std::abs(controls.glide) > 0.06f;
        if (bend && !wasBending) {
            glideSpan = bestGlideSpan();
            glidePhase = 0;
        }
        wasBending = bend;
        const float ratio = bend ? (controls.glide < 0 ? 0.5f : 2.0f) : 1.0f;
        glideRatio = ease(glideRatio, ratio, 3.0f + (controls.speed + 1.0f) * 15.0f);
        glideMix = ramp(glideMix, bend, 210.0f);
        if (glideMix > 0.0f) {
            const double span = glideSpan;
            glidePhase += (1.0 - glideRatio) / span;
            if (glidePhase < 0.0) glidePhase += 1.0;
            if (glidePhase >= 1.0) glidePhase -= 1.0;
            const auto alternate = glidePhase < 0.5 ? glidePhase + 0.5 : glidePhase - 0.5;
            const auto a = pitch.read(static_cast<float>(2.0 + glidePhase * span));
            const auto b = pitch.read(static_cast<float>(2.0 + alternate * span));
            const auto voice = mix(b, a, static_cast<float>(1.0 - std::abs(2.0 * glidePhase - 1.0)));
            output = mix(output, mix(dry, voice, 0.72f), glideMix * depth);
        }

        if (controls.answer && phraseWasHeld && !controls.phrase && answerWait < 0 &&
            historyFrames >= beatFrames / 4) {
            answerLength = std::min(beatFrames / 4, static_cast<int>(answerAudio.size()) - 1);
            played.copyLast(answerAudio, answerLength);
            answerPosition = 0;
            answerWait = controls.answerEighths * beatFrames / 2;
        }
        if (!controls.answer) answerWait = -1;
        if (answerWait > 0) {
            --answerWait;
        } else if (answerWait == 0) {
            const auto i = static_cast<int>(answerPosition);
            const float fade = std::clamp(static_cast<float>(std::min(i, answerLength - 1 - i) * 300.0 / rate), 0.0f, 1.0f);
            const auto voice = answerAudio[static_cast<size_t>(answerLength - 1 - i)];
            output.left += voice.right * (0.62f * fade * depth);
            output.right += voice.left * (0.62f * fade * depth);
            answerPosition += 1.0;
            if (answerPosition >= answerLength) answerWait = -1;
        }
        phraseWasHeld = controls.phrase;

        const float spectralTarget = std::max(controls.smear, sceneGrain * 0.73f);
        smearMix = ease(smearMix, spectralTarget, spectralTarget > smearMix ? 65.0f : 3.0f);
        const auto haze = spectral.tick(dry, smearMix);
        output.left += haze.left * smearMix * depth * 0.82f;
        output.right += haze.right * smearMix * depth * 0.82f;

        const bool rhythmOpen = controls.rhythm == 0 ||
            (((controls.rhythm & (uint16_t(1) << step)) != 0) && stepPhase < 0.68f);
        rhythmGain = ease(rhythmGain, rhythmOpen ? 1.0f : 0.0f, 500.0f);
        if (rhythmGain != 1.0f) {
            const float scale = 1.0f - (1.0f - rhythmGain) * depth;
            output = {output.left * scale, output.right * scale};
        }

        dryFilters[0] = mix(dryFilters[0], dry, splitAlpha);
        dryFilters[1] = mix(dryFilters[1], dryFilters[0], splitAlpha);
        wetFilters[0] = mix(wetFilters[0], output, splitAlpha);
        wetFilters[1] = mix(wetFilters[1], wetFilters[0], splitAlpha);
        bassMix = ramp(bassMix, controls.bass, 140.0f);
        output.left += (dryFilters[1].left - wetFilters[1].left) * bassMix;
        output.right += (dryFilters[1].right - wetFilters[1].right) * bassMix;

        recent.put(dry); played.put(base); pitch.put(base);
        historyFrames = std::min(historyFrames + 1, static_cast<int>(recent.data.size()));
        clock += increment;
        if (clock >= 4.0) clock -= 4.0;
        return output;
    }

private:
    static Stereo mix(Stereo a, Stereo b, float value)
    {
        return {a.left + (b.left - a.left) * value, a.right + (b.right - a.right) * value};
    }

    struct Ring {
        std::vector<Stereo> data;
        int head = 0;

        void allocate(double frames) { data.resize(static_cast<size_t>(frames) + 4); }
        void clear() { std::fill(data.begin(), data.end(), Stereo{}); head = 0; }
        void put(Stereo x)
        {
            data[static_cast<size_t>(head)] = x;
            if (++head == static_cast<int>(data.size())) head = 0;
        }

        int wrap(int i) const
        {
            const int length = static_cast<int>(data.size());
            return i < 0 ? i + length : i >= length ? i - length : i;
        }

        Stereo atDistance(int distance) const { return data[static_cast<size_t>(wrap(head - distance))]; }

        Stereo read(float distance) const
        {
            const int whole = static_cast<int>(distance);
            return mix(atDistance(whole), atDistance(whole + 1), distance - whole);
        }

        void copyLast(std::vector<Stereo>& dst, int count) const
        {
            const int start = wrap(head - count);
            const int first = std::min(count, static_cast<int>(data.size()) - start);
            std::copy_n(data.data() + start, first, dst.data());
            std::copy_n(data.data(), count - first, dst.data() + first);
        }
    };

    static double barPosition(double ppq)
    {
        const double rem = std::fmod(ppq, 4.0);
        return rem < 0 ? rem + 4.0 : rem;
    }

    static Stereo sample(const std::vector<Stereo>& samples, int length, double position)
    {
        const auto i = std::min(length - 1, static_cast<int>(position));
        const auto j = i + 1 == length ? 0 : i + 1;
        return mix(samples[static_cast<size_t>(i)], samples[static_cast<size_t>(j)], static_cast<float>(position - i));
    }

    float ease(float current, float target, float speed) const
    {
        const float delta = target - current;
        return std::abs(delta) < 0.00002f ? target : current + delta * static_cast<float>(std::min(1.0, speed / rate));
    }

    float ramp(float current, bool up, float speed) const
    {
        const auto change = static_cast<float>(speed / rate);
        return std::clamp(current + (up ? change : -change), 0.0f, 1.0f);
    }

    void captureIfNeeded(float sceneGrain)
    {
        if (controls.half && halfLength == 0 && historyFrames >= beatFrames) {
            halfLength = beatFrames;
            recent.copyLast(halfAudio, halfLength);
            halfPosition = 0;
        }
        const int target = static_cast<int>(rate * 0.55);
        if ((controls.freeze || sceneGrain > 0.001f) && grainLength == 0 && historyFrames >= target) {
            grainLength = target;
            recent.copyLast(grainsAudio, grainLength);
            const auto centre = grainLength * (0.5 + controls.scan * 0.42);
            for (size_t i = 0; i < grainPhase.size(); ++i) {
                grainPhase[i] = i * 0.25;
                grainStart[i] = centre;
            }
        }
    }

    double bestGlideSpan() const
    {
        const int shortest = static_cast<int>(rate * 0.014);
        const int longest = static_cast<int>(rate * 0.025);
        const int stride = std::max(2, static_cast<int>(rate / 10000.0));
        if (historyFrames < longest + stride * 100) return rate * 0.040;

        // Align the two read heads to similar waveform phases before crossfading.
        // Use both channels so an out-of-phase stereo source still has a match.
        const auto similarity = [&](int lag)
        {
            float dot = 0, aEnergy = 0, bEnergy = 0;
            for (int i = 2; i < stride * 96; i += stride) {
                const auto a = pitch.atDistance(i);
                const auto b = pitch.atDistance(i + lag);
                dot += a.left * b.left + a.right * b.right;
                aEnergy += a.left * a.left + a.right * a.right;
                bEnergy += b.left * b.left + b.right * b.right;
            }
            const float scale = std::sqrt(aEnergy * bEnergy);
            return scale > 0.002f ? dot / scale : 0.0f;
        };

        int bestLag = static_cast<int>(rate * 0.020);
        float bestScore = 0.43f;
        for (int i = shortest; i <= longest; i += stride) {
            const float score = similarity(i);
            if (score > bestScore) { bestScore = score; bestLag = i; }
        }
        const int coarse = bestLag;
        for (int i = coarse - stride + 1; i < coarse + stride; ++i) {
            const float score = similarity(i);
            if (score > bestScore) { bestScore = score; bestLag = i; }
        }
        return 2.0 * bestLag;
    }

    Stereo grain()
    {
        grainWidth = ease(grainWidth, (controls.spread + 1.0f) * 0.5f, 75.0f);
        const float width = grainWidth;
        const double duration = rate * (0.032 + 0.087 * width);
        const double centre = grainLength * (0.5 + controls.scan * 0.42);
        constexpr std::array<float, 4> spots{-0.85f, 0.85f, -0.36f, 0.36f};
        Stereo result;
        for (size_t i = 0; i < grainPhase.size(); ++i) {
            const auto phase = grainPhase[i];
            double position = grainStart[i] + phase * duration;
            if (position >= grainLength) position -= grainLength;
            if (position < 0) position += grainLength;
            const auto voice = sample(grainsAudio, grainLength, position);
            const float fade = static_cast<float>(4.0 * phase * (1.0 - phase)) * 0.38f;
            result.left += voice.left * fade * (1.0f - spots[i] * width * 0.34f);
            result.right += voice.right * fade * (1.0f + spots[i] * width * 0.34f);
            grainPhase[i] += 1.0 / duration;
            if (grainPhase[i] >= 1.0) {
                grainPhase[i] -= 1.0;
                grainStart[i] = centre + duration * (spots[i] * width * 0.5 - 0.5);
            }
        }
        return result;
    }

    double rate = 48000, clock = 0, increment = 1.0 / 24000.0;
    double halfPosition = 0, answerPosition = 0, glidePhase = 0, glideSpan = 1920;
    int beatFrames = 24000, historyFrames = 0, step = 0;
    int halfLength = 0, grainLength = 0, answerLength = 0, answerWait = -1;
    bool phraseWasHeld = false, wasBending = false;
    float halfMix = 0, freezeMix = 0, glideMix = 0, glideRatio = 1, smearMix = 0;
    float grainWidth = 0.5f, sceneMix = 0, scenePosition = 0.5f, bassMix = 0, rhythmGain = 1, splitAlpha = 0;
    std::array<double, 4> grainPhase{}, grainStart{};
    std::array<Stereo, 2> dryFilters{}, wetFilters{};
    Ring recent, played, pitch;
    std::vector<Stereo> halfAudio, grainsAudio, answerAudio;
    SpectralSmear spectral;
    RackControls controls;
};
}
