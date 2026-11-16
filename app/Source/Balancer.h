#pragma once

#include <JuceHeader.h>

#include <array>
#include <cmath>
#include <vector>

/** Keeps vocal and guitar in balance through the whole song, the way an engineer rides the faders:
    - vocal rider: quiet words come up, shouted ones go down (at most +-2.5 dB, slow and smooth),
    - guitar dips 1.5 dB while you sing and comes back between the lines.
    Works on the dry inputs, before the track chains, so reverb tails and compressors stay natural. */
class Balancer
{
public:
    enum Role { Other = 0, Vocal = 1, Guitar = 2 };
    static constexpr int maxTracks = 32;

    void prepare (double sampleRate) { fs = sampleRate; reset(); }

    void reset()
    {
        env = 0.0f; avgDb = -30.0f; peakDb = -60.0f; riderDb = 0.0f; duckDb = 0.0f;
        haveAvg = false;
    }

    /** ins[t]: track t's dry samples (changed in place). roles[t]: what the track is. */
    void process (float* const* ins, const int* roles, int numTracks, int n)
    {
        if (n <= 0) return;
        const float blockSec = (float) n / (float) fs;

        // how loud is the voice right now?
        double p = 0; int vocals = 0;
        for (int t = 0; t < numTracks && t < maxTracks; ++t)
            if (roles[t] == Vocal) { ++vocals; for (int i = 0; i < n; ++i) p += (double) ins[t][i] * ins[t][i]; }
        if (vocals == 0) return;
        const float blockRms = (float) std::sqrt (p / (double) (n * vocals));
        const float a = 1.0f - std::exp (-blockSec / 0.08f);            // ~80 ms envelope
        env += a * (blockRms - env);
        const float envDb = 20.0f * std::log10 (env + 1e-9f);

        peakDb = juce::jmax (envDb, peakDb - blockSec * 1.0f);          // loudest recent singing, falls 1 dB/s
        const bool singing = envDb > peakDb - 24.0f && envDb > -55.0f;

        if (singing)
        {
            if (! haveAvg) { avgDb = envDb; haveAvg = true; }
            avgDb += (1.0f - std::exp (-blockSec / 4.0f)) * (envDb - avgDb);   // the song's typical vocal level
        }

        // gentle and slow, like a careful engineer - never audible as "pumping"
        const float riderTarget = singing ? juce::jlimit (-2.5f, 2.5f, 0.4f * (avgDb - envDb)) : riderDb;
        riderDb += (1.0f - std::exp (-blockSec / 0.6f)) * (riderTarget - riderDb);
        const float duckTarget = singing ? -1.5f : 0.0f;
        duckDb += (1.0f - std::exp (-blockSec / (duckTarget < duckDb ? 0.4f : 0.9f))) * (duckTarget - duckDb);

        const float gv = juce::Decibels::decibelsToGain (riderDb), gg = juce::Decibels::decibelsToGain (duckDb);
        for (int t = 0; t < numTracks && t < maxTracks; ++t)
        {
            auto& last = lastGain[(size_t) t];
            const float target = roles[t] == Vocal ? gv : roles[t] == Guitar ? gg : 1.0f;
            if (juce::approximatelyEqual (target, 1.0f) && juce::approximatelyEqual (last, 1.0f)) continue;
            const float step = (target - last) / (float) n;   // ramp inside the block: no clicks
            for (int i = 0; i < n; ++i) { last += step; ins[t][i] *= last; }
            last = target;
        }
    }

private:
    double fs = 48000.0;
    float env = 0, avgDb = -30, peakDb = -60, riderDb = 0, duckDb = 0;
    bool haveAvg = false;
    std::array<float, maxTracks> lastGain = [] { std::array<float, maxTracks> a {}; a.fill (1.0f); return a; }();
};
