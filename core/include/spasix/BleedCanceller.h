#pragma once

#include "Biquad.h"

#include <vector>

namespace spasix
{

/** Removes guitar bleed from the vocal microphone in "Split Rig" mode.

    The guitar's DI/line signal is a clean reference of what the guitar is playing. An NLMS
    adaptive filter learns the acoustic path from the guitar (amp / guitar body) into the vocal
    mic and subtracts the predicted bleed. Adaptation slows down while the singer is singing
    ("double talk") so the filter keeps tracking the room instead of the voice.

    Works best with electric guitar (DI -> amp in the room) and acoustic guitars with a pickup.
    It reduces bleed substantially; it cannot reach the isolation of separate rooms. */
class BleedCanceller
{
public:
    void prepare (double sampleRate, float filterMs = 8.0f)
    {
        fs = sampleRate;
        taps = std::max (16, (int) (filterMs * 0.001 * fs));
        weights.assign ((size_t) taps, 0.0f);
        history.assign ((size_t) taps * 2, 0.0f);
        envC = timeCoeff (fs, 30.0);
        learnPhase = (long) (2.0 * fs);
        reset();
    }

    void reset()
    {
        std::fill (weights.begin(), weights.end(), 0.0f);
        std::fill (history.begin(), history.end(), 0.0f);
        pos = 0; learnedSamples = 0; refPower = 0; errEnv = estEnv = 0; reductionDb = 0;
    }

    void setEnabled (bool e)      { enabled = e; }
    void setStrength (float s01)  { strength = std::clamp (s01, 0.0f, 1.0f); }

    /** mic is processed in place, ref is the guitar line input of the same block. */
    void process (float* mic, const float* ref, int n) noexcept
    {
        if (! enabled || weights.empty()) return;

        for (int i = 0; i < n; ++i)
        {
            const float r = ref[i];
            const float m = mic[i];

            // circular history duplicated so the dot product can run on a contiguous span
            const float leaving = history[(size_t) pos];
            refPower += (double) r * r - (double) leaving * leaving;
            if (refPower < 0) refPower = 0;
            history[(size_t) pos] = r;
            history[(size_t) (pos + taps)] = r;
            const float* h = &history[(size_t) pos + 1];   // h[0] = oldest ... h[taps-1] = newest
            if (++pos >= taps) pos = 0;

            float est = 0;
            for (int k = 0; k < taps; ++k) est += weights[(size_t) k] * h[k];

            const float err = m - est;

            errEnv = envC * errEnv + (1.0f - envC) * err * err;
            estEnv = envC * estEnv + (1.0f - envC) * est * est;

            // double-talk control: when the voice dominates the residual, adapt very slowly
            // (only after an initial learning phase, otherwise un-learned bleed looks like voice)
            if (refPower > 1.0e-7 && learnedSamples < learnPhase) ++learnedSamples;
            const bool voiceActive = learnedSamples >= learnPhase && errEnv > 4.0f * estEnv + 1.0e-7f;
            const float mu = (voiceActive ? 0.002f : 0.03f);
            const float norm = mu * err / (float) (refPower + 1.0e-6);

            if (refPower > 1.0e-7)
                for (int k = 0; k < taps; ++k) weights[(size_t) k] += norm * h[k];

            mic[i] -= strength * est;

            if (! voiceActive && estEnv > 1.0e-8f)
                reductionDb = 0.9995f * reductionDb + 0.0005f * powerToDb ((double) (estEnv + errEnv) / (double) (errEnv + 1.0e-9f));
        }
    }

    float getApproxReductionDb() const noexcept { return std::max (0.0f, reductionDb); }

private:
    double fs = 48000.0;
    int taps = 384, pos = 0;
    long learnedSamples = 0, learnPhase = 96000;
    std::vector<float> weights, history;
    double refPower = 0;
    float errEnv = 0, estEnv = 0, envC = 0.999f, strength = 1.0f, reductionDb = 0;
    bool enabled = true;
};

} // namespace spasix
