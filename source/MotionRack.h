#pragma once
#include "Engine.h"
#include "MotionNames.h"
#include <array>

namespace orbit {
struct MotionSettings {
    int effect = 0, shapeA = 0, rateA = 2, shapeB = 0, rateB = 3, cycleBars = 1;
    float wet = 0, depthA = 0.4f, depthB = 0.3f;
    bool autopilot = false;
};

struct MotionPreset {
    int effect, shapeA, rateA, shapeB, rateB, bars;
    float wet, depthA, depthB;
    bool autoPlay;
};

inline constexpr std::array<MotionPreset, ORBIT_SCENE_COUNT - 1> motionPresets{{
    {0,0,3,0,4,2,.33f,.36f,.44f,true},
    {4,1,3,0,4,2,.41f,.44f,.28f,false},
    {2,0,2,1,3,1,.44f,.28f,.32f,false},
    {1,1,2,0,3,2,.43f,.62f,.41f,true},
    {0,0,3,0,4,2,.31f,.19f,.32f,false},
    {3,2,1,1,2,1,.58f,.48f,.33f,false},
    {4,0,4,1,4,4,.49f,.27f,.42f,true},
    {1,0,2,0,3,1,.39f,.35f,.67f,false},
    {3,1,1,2,1,1,.65f,.49f,.35f,true},
    {2,1,2,0,3,2,.50f,.51f,.46f,true},
    {4,0,4,0,4,4,.55f,.23f,.31f,false},
    {0,0,2,1,3,1,.48f,.55f,.62f,true}
}};

class MotionRack {
public:
    void prepare(double sampleRate)
    {
        rate = std::max(8000.0, sampleRate);
        audio.resize(static_cast<size_t>(rate * 2.0) + 4);
        smoothing = static_cast<float>(1.0 - std::exp(-1.0 / (rate * .018)));
        reset();
    }

    void reset()
    {
        std::fill(audio.begin(), audio.end(), Stereo{});
        cursor = filled = 0;
        internalBeat = 0;
        amounts.fill(0);
        taps = {};
        halo = {};
        phaser = {};
        wet = pan = valueA = valueB = 0;
    }

    void resync() { cursor = filled = 0; halo = {}; phaser = {}; }

    void begin(double bpm, bool sync, double position, const MotionSettings& settings)
    {
        tempo = std::clamp(bpm, 40.0, 240.0);
        increment = bpm / (60.0 * rate);
        if (sync) internalBeat = position;
        config = settings;
    }

    Stereo tick(Stereo input)
    {
        const double beat = internalBeat;
        internalBeat += increment;
        const double cycle = 4.0 * config.cycleBars;
        const auto section = static_cast<int>(std::floor(wrap(beat, cycle * ORBIT_MOTION_COUNT) / cycle));
        activeEffect = (config.effect + (config.autopilot ? section : 0)) % ORBIT_MOTION_COUNT;
        phaseA = static_cast<float>(wrap(beat, periods[static_cast<size_t>(config.rateA)]) /
                                     periods[static_cast<size_t>(config.rateA)]);
        const float phaseB = static_cast<float>(wrap(beat, periods[static_cast<size_t>(config.rateB)]) /
                                                periods[static_cast<size_t>(config.rateB)]);
        valueA = wave(config.shapeA, phaseA);
        valueB = wave(config.shapeB, phaseB);
        wet += (config.wet * (1.0f - config.depthA * (1.0f - valueA) * .5f) - wet) * smoothing;
        pan += (config.depthB * valueB * .62f - pan) * smoothing;
        audio[cursor] = input;

        Stereo result = input;
        for (int lane = 0; lane < ORBIT_MOTION_COUNT; ++lane) {
            auto& amount = amounts[static_cast<size_t>(lane)];
            amount += ((lane == activeEffect ? wet : 0.0f) - amount) * smoothing;
            if (amount < .00001f) continue;
            const auto effect = voice(lane, input, beat);
            result.left += amount * (effect.left * (1.0f - std::max(pan, 0.0f)) - input.left);
            result.right += amount * (effect.right * (1.0f + std::min(pan, 0.0f)) - input.right);
        }
        if (++cursor == audio.size()) cursor = 0;
        filled = std::min(filled + 1, audio.size());
        return result;
    }

    int effect() const { return activeEffect; }
    float phase() const { return phaseA; }
    float signalA() const { return valueA; }
    float signalB() const { return valueB; }

private:
    static constexpr std::array<double, 5> periods{.5, 1, 2, 4, 8};
    static constexpr double tau = 6.283185307179586;

    static double wrap(double value, double length)
    {
        return value - std::floor(value / length) * length;
    }
    static float wave(int shape, float phase)
    {
        if (shape == 1) return 1.0f - 4.0f * std::abs(phase - .5f);
        if (shape == 2) return 1.0f - 2.0f * phase;
        return static_cast<float>(std::sin(phase * tau));
    }
    Stereo read(double frames) const
    {
        const auto offset = static_cast<size_t>(std::clamp(frames, 1.0, static_cast<double>(audio.size()-2)));
        if (offset > filled) return {};
        return audio[(cursor + audio.size() - offset) % audio.size()];
    }
    Stereo voice(int lane, Stereo input, double beat)
    {
        const double beatFrames = rate * 60.0 / tempo;
        if (lane == 0) {
            const float g = .47f + .20f * valueB;
            for (auto& memory : phaser) {
                const Stereo stage{memory.left - g * input.left, memory.right - g * input.right};
                memory = {input.left + g * stage.left, input.right + g * stage.right};
                input = stage;
            }
            const Stereo direct = audio[cursor];
            return {(direct.left + input.left) * .58f, (direct.right + input.right) * .58f};
        }
        if (lane == 1) {
            const auto a = read(beatFrames * .75), b = read(beatFrames * 1.5);
            return {input.left * .71f + a.right * .47f + b.left * .21f,
                    input.right * .71f + a.left * .47f + b.right * .21f};
        }
        if (lane == 2) {
            const double phase = wrap(beat, .5) * 2.0;
            const auto reversed = read(beatFrames * (.5 + phase));
            const auto fade = static_cast<float>(std::min({phase * 12.0, (1.0 - phase) * 12.0, 1.0}));
            return {input.left * (1.0f - fade * .75f) + reversed.right * fade * .83f,
                    input.right * (1.0f - fade * .75f) + reversed.left * fade * .83f};
        }
        if (lane == 3) {
            constexpr std::array<float, 8> accents{1,.15f,.84f,.23f,.93f,.52f,.15f,.70f};
            const double step = wrap(beat,2.0) * 4.0;
            const auto index = static_cast<size_t>(step);
            const float edge = static_cast<float>(std::min(1.0,(step - index) * 14.0));
            const float gain = accents[(index + 7) % 8] + (accents[index] - accents[(index + 7) % 8]) * edge;
            return {input.left * gain,input.right * gain};
        }
        const auto a = read(rate * .039), b = read(rate * .071), c = read(rate * .119), d = read(rate * .173);
        taps = {.31f*a.left + .21f*b.right - .15f*c.left + .13f*d.right,
                .31f*a.right + .21f*b.left - .15f*c.right + .13f*d.left};
        halo.left += .09f * (taps.left - halo.left);
        halo.right += .09f * (taps.right - halo.right);
        return {input.left * .72f + halo.left * .82f, input.right * .72f + halo.right * .82f};
    }

    double rate = 48000, tempo = 120, internalBeat = 0, increment = 0;
    size_t cursor = 0, filled = 0;
    std::vector<Stereo> audio;
    std::array<float, ORBIT_MOTION_COUNT> amounts{};
    std::array<Stereo, 4> phaser{};
    Stereo taps{}, halo{};
    MotionSettings config;
    float smoothing = .001f, wet = 0, pan = 0, phaseA = 0, valueA = 0, valueB = 0;
    int activeEffect = 0;
};
}
