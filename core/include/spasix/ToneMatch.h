#pragma once

#include "ChannelStrip.h"

#include <string>
#include <vector>

namespace spasix
{

/** How a recording's energy is spread (dB share of the total, active moments only). */
struct ToneShares
{
    float low = 0, lowMid = 0, mid = 0, presence = 0, sib = 0, air = 0;   // 80-250, 250-800, 800-2.5k, 2.5-6k, 6-10k, 10k+
    bool valid = false;
};

/** Measures the tone of a mono recording (skips silence). */
ToneShares measureTone (const float* x, int n, double sampleRate);

/** Where a finished track of this kind should land - learned from this singer's best-sounding takes. */
ToneShares toneTarget (SourceType source);

/** Fits a preset to one recording: renders a short excerpt through it, measures the tone and nudges the preset's
    own tone EQ (low shelf, presence bells, air shelf) until the result lands on the target - the same preset
    gives the same finished sound on a dark take and on a bright one. Limited to +-6 dB of change.
    Returns a short note of what changed ("presence +2.5 dB, air -1.0 dB"), empty if nothing needed. */
std::string fitToneToRecording (ChannelSettings& s, const std::vector<float>& dry, double sampleRate, SourceType source);

} // namespace spasix
