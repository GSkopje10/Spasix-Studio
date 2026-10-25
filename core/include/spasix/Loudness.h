#pragma once

#include "Biquad.h"

#include <vector>

namespace spasix
{

/** ITU-R BS.1770-4 K-weighting filter (works at any sample rate). */
class KWeighting
{
public:
    void prepare (double fs);
    void reset() { shelf.reset(); hp.reset(); }
    float process (float x) noexcept { return hp.process (shelf.process (x)); }

private:
    Biquad shelf, hp;
};

struct LoudnessResult
{
    float integratedLufs = -70.0f;
    float shortTermMaxLufs = -70.0f;   // loudest 3 s window
    float loudnessRangeLu = 0.0f;      // EBU R128 LRA
    float samplePeakDb = -120.0f;
    float truePeakDb = -120.0f;        // 4x oversampled estimate
};

/** Offline loudness measurement of a planar buffer (1 or 2 channels). */
LoudnessResult measureLoudness (const float* const* channels, int numChannels, int numSamples, double fs);

/** Realtime momentary (400 ms) loudness meter for the UI. Not thread safe: run on the audio thread, read the value atomically. */
class MomentaryLoudness
{
public:
    void prepare (double fs);
    void process (const float* l, const float* r, int n) noexcept;
    float getLufs() const noexcept { return lufs; }

private:
    KWeighting kl, kr;
    std::vector<double> ring;   // per-100ms block energies
    double blockSum = 0;
    int blockSamples = 4800, blockCount = 0, ringPos = 0;
    float lufs = -70.0f;
};

} // namespace spasix
