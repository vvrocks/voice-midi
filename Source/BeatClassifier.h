#pragma once
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>

enum class Drum { Kick, Snare, Hat };

// Classifies a short transient snapshot as kick / snare / hat from its spectrum.
// Heuristic: thresholds below are starting points, tune them to the voice.
class BeatClassifier
{
public:
    static constexpr int fftOrder = 9;
    static constexpr int fftSize  = 1 << fftOrder;   // 512 samples (~11.6 ms at 44.1 kHz)

    BeatClassifier() : fft (fftOrder)
    {
        // Flat start so the transient isn't attenuated, Hann-style fade over the second half.
        for (int i = 0; i < fftSize; ++i)
            win[(size_t) i] = i < fftSize / 2
                ? 1.0f
                : 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * (float) (i - fftSize / 2) / (float) (fftSize / 2)));
    }

    void prepare (double sampleRate) { fs = (float) sampleRate; }

    Drum classify (const float* seg)
    {
        for (int i = 0; i < fftSize; ++i)
            buf[(size_t) i] = seg[i] * win[(size_t) i];
        std::fill (buf.begin() + fftSize, buf.end(), 0.0f);

        fft.performFrequencyOnlyForwardTransform (buf.data());

        const float binHz = fs / (float) fftSize;
        double total = 0.0, low = 0.0, high = 0.0, cen = 0.0;

        for (int k = 1; k < fftSize / 2; ++k)
        {
            const float  f = (float) k * binHz;
            const double p = (double) buf[(size_t) k] * (double) buf[(size_t) k];
            total += p;
            cen   += p * f;
            if (f < lowHz)  low  += p;
            if (f > highHz) high += p;
        }

        if (total < 1.0e-12)
            return Drum::Snare;

        const double lowRatio  = low / total;
        const double highRatio = high / total;
        const double centroid  = cen / total;

        if (lowRatio > kickLowRatio)                          return Drum::Kick;
        if (highRatio > hatHighRatio || centroid > hatCentroid) return Drum::Hat;
        return Drum::Snare;
    }

private:
    static constexpr float lowHz = 300.0f, highHz = 5000.0f;
    static constexpr double kickLowRatio = 0.50, hatHighRatio = 0.40, hatCentroid = 4500.0;

    float fs = 44100.0f;
    juce::dsp::FFT fft;
    std::array<float, fftSize> win {};
    std::array<float, fftSize * 2> buf {};
};
