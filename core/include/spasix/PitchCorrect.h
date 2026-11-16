#pragma once

#include <array>
#include <cmath>
#include <vector>

namespace spasix
{

/** Gentle, musical pitch correction ("autotune" you don't notice). It listens to the voice, finds the nearest
    note (in the song's key when it knows it), and nudges held notes towards it - but steps aside whenever the
    pitch is moving fast, so runs, scoops, slides and vibrato stay yours. Stereo-linked, ~25 ms latency. */
class PitchCorrector
{
public:
    void prepare (double sampleRate);
    void reset();
    /** key: -1 = any semitone, else 0 = C .. 11 = B; scale: 0 major, 1 minor (ignored when key < 0).
        speed 0..1: 0 = instant (the "T-Pain" effect), 1 = slow and natural. amount 0..1: how far notes move. */
    void setParams (int key, int scale, float speed, float amount);
    void processStereo (float* l, float* r, int n) noexcept;
    float getCorrectionCents() const { return lastCents; }

private:
    void detect() noexcept;
    float readTap (const std::vector<float>& buf, double delay) const noexcept;

    double fs = 48000.0;
    int key = -1, scale = 0;
    float speed = 0.6f, amount = 0.6f;

    // detection (on a 2x decimated mono copy)
    std::vector<float> detBuf;     // ring of decimated samples
    int detPos = 0, decimCount = 0, hopCount = 0;
    float decimAcc = 0.0f;
    std::vector<float> work, diff;
    float detectedMidi = 0.0f, prevMidi = 0.0f;
    bool voiced = false;

    // shifting: two crossfaded read heads on a delay line
    std::vector<float> bufL, bufR;
    int writePos = 0;
    double phase = 0.0;
    float ratio = 1.0f, targetRatio = 1.0f, wet = 0.0f, lastCents = 0.0f;
    int window = 1536, minDelay = 64;
};

} // namespace spasix
