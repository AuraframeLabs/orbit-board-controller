#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace orbit {

// An overlap-add spectral memory. Decaying bins continue at their measured
// phase velocity after the input changes, while the dry path stays immediate.
class SpectralSmear {
public:
    void prepare(double sampleRate)
    {
        constexpr double pi = 3.14159265358979323846;
        for (size_t i = 0; i < size; ++i)
            window[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * pi * i / size));
        for (size_t i = 0; i < size / 2; ++i)
            twiddle[i] = std::polar(1.0f, static_cast<float>(-2.0 * pi * i / size));
        rate = sampleRate;
        reset();
    }

    void reset()
    {
        channels = {};
        index = 0;
        seen = 0;
        active = false;
    }

    Stereo tick(Stereo dry, float amount)
    {
        const bool enabled = amount > 0.0001f;
        if (enabled != active) {
            if (enabled) {
                for (auto& channel : channels) {
                    channel.magnitude.fill(0);
                    channel.previous.fill(0);
                    channel.phase.fill(0);
                    channel.velocity.fill(0);
                    channel.output.fill(0);
                }
            }
            active = enabled;
        }
        Stereo out;
        if (active && seen >= size && (index & (hop - 1)) == 0) {
            const float decay = static_cast<float>(std::exp(-static_cast<double>(hop) /
                                                       (rate * (0.14f + 1.65f * amount))));
            for (auto& channel : channels) transform(channel, decay);
        }
        out.left = active ? channels[0].output[index] : 0.0f;
        out.right = active ? channels[1].output[index] : 0.0f;
        channels[0].output[index] = channels[1].output[index] = 0;
        channels[0].input[index] = dry.left;
        channels[1].input[index] = dry.right;
        index = (index + 1) & (size - 1);
        if (seen < size) ++seen;
        return out;
    }

private:
    static constexpr size_t size = 1024, hop = size / 4, bins = size / 2 + 1;
    static constexpr float tau = 6.283185307179586f;
    using Complex = std::complex<float>;
    struct Channel {
        std::array<float, size> input{}, output{};
        std::array<float, bins> magnitude{}, previous{}, phase{}, velocity{};
    };

    std::array<Channel, 2> channels{};
    std::array<float, size> window{};
    std::array<Complex, size / 2> twiddle{};
    std::array<Complex, size> frame{};
    size_t index = 0, seen = 0;
    double rate = 48000;
    bool active = false;

    void fft(bool inverse)
    {
        for (size_t i = 1, j = 0; i < size; ++i) {
            size_t bit = size >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(frame[i], frame[j]);
        }
        for (size_t length = 2; length <= size; length <<= 1) {
            const size_t half = length / 2;
            const size_t stride = size / length;
            for (size_t i = 0; i < size; i += length) {
                for (size_t k = 0; k < half; ++k) {
                    const auto w = twiddle[k * stride];
                    const auto even = frame[i + k];
                    const auto odd = frame[i + k + half] * (inverse ? std::conj(w) : w);
                    frame[i + k] = even + odd;
                    frame[i + k + half] = even - odd;
                }
            }
        }
    }

    void transform(Channel& c, float decay)
    {
        for (size_t i = 0; i < size; ++i) frame[i] = c.input[(index + i) & (size - 1)] * window[i];
        fft(false);
        for (size_t k = 1; k < size / 2; ++k) {
            const float magnitude = std::abs(frame[k]);
            const float phase = std::arg(frame[k]);
            const float predicted = tau * static_cast<float>(k * hop) / size;
            if (magnitude > std::max(0.0003f, c.magnitude[k] * decay * 0.95f)) {
                c.velocity[k] = predicted + std::remainder(phase - c.previous[k] - predicted, tau);
                c.phase[k] = phase;
                c.magnitude[k] = std::max(magnitude, c.magnitude[k] * decay);
            } else {
                c.phase[k] = std::remainder(c.phase[k] + c.velocity[k], tau);
                c.magnitude[k] *= decay;
            }
            c.previous[k] = phase;
            const float held = std::max(0.0f, c.magnitude[k] - magnitude * 0.80f);
            frame[k] = std::polar(held, c.phase[k]);
            frame[size - k] = std::conj(frame[k]);
        }
        frame[0] = frame[size / 2] = {};
        fft(true);
        for (size_t i = 0; i < size; ++i)
            c.output[(index + i) & (size - 1)] += frame[i].real() * window[i] * (2.0f / (3.0f * size));
    }
};

}
