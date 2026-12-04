#pragma once
#include <juce_core/juce_core.h>
#include <vector>
#include <cmath>

struct PitchResult
{
    bool  voiced  = false;
    float hz      = 0.0f;
    float clarity = 0.0f;   // 1 - cmnd at the chosen lag, 0..1
};

// Monophonic pitch tracker based on YIN (de Cheveigne & Kawahara, 2002).
class PitchTracker
{
public:
    void prepare (double sampleRate)
    {
        fs     = (float) sampleRate;
        tauMin = juce::jmax (2, (int) (fs / maxHz));
        tauMax = (int) (fs / minHz);
        window = juce::jmax (256, (int) (fs * 0.016));
        diff.assign ((size_t) tauMax + 2, 0.0f);
        cmnd.assign ((size_t) tauMax + 2, 1.0f);
    }

    // Number of contiguous samples process() reads.
    int frameSize() const noexcept { return window + tauMax + 1; }

    PitchResult process (const float* x)
    {
        PitchResult r;

        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float s = 0.0f;
            for (int j = 0; j < window; ++j)
            {
                const float d = x[j] - x[j + tau];
                s += d * d;
            }
            diff[(size_t) tau] = s;
        }

        cmnd[0] = 1.0f;
        float running = 0.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            running += diff[(size_t) tau];
            cmnd[(size_t) tau] = running > 1.0e-9f ? diff[(size_t) tau] * (float) tau / running : 1.0f;
        }

        int best = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
        {
            if (cmnd[(size_t) tau] < threshold)
            {
                while (tau + 1 < tauMax && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau])
                    ++tau;
                best = tau;
                break;
            }
        }

        if (best < 0)
            return r;

        float t = (float) best;
        if (best > 1 && best < tauMax)
        {
            const float a = cmnd[(size_t) best - 1], b = cmnd[(size_t) best], c = cmnd[(size_t) best + 1];
            const float den = a - 2.0f * b + c;
            if (std::abs (den) > 1.0e-9f)
                t += 0.5f * (a - c) / den;
        }

        r.hz      = fs / t;
        r.clarity = 1.0f - cmnd[(size_t) best];
        r.voiced  = true;
        return r;
    }

private:
    static constexpr float minHz = 70.0f, maxHz = 1000.0f, threshold = 0.15f;
    float fs = 44100.0f;
    int tauMin = 44, tauMax = 630, window = 705;
    std::vector<float> diff, cmnd;
};
