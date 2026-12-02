#pragma once

#include <utility>
#include <vector>

namespace spasix
{

struct RepairReport
{
    int clicksFixed = 0;        // single-sample spikes / crackles smoothed over
    int gapsFixed = 0;          // short dropouts (audio missing for a moment) filled in
    int holesFixed = 0;         // runs of exact digital silence (the computer dropped audio while recording)
    int clipsFixed = 0;         // clipped peaks (input gain too high) rebuilt with a smooth curve
    float noiseReducedDb = 0;   // how much the background hiss / hum went down
};

/** Cleans one recorded track without changing its character:
    0. clipped peaks (the gain was too high) get their rounded tops back,
    1. clicks and crackles (sudden spikes) are interpolated over,
    2. short dropouts (the signal vanishing for 2-60 ms) are filled from the audio just before,
    3. steady background noise (hiss, hum, room, fan) is lowered with a gentle spectral gate whose
       noise print comes from the quietest moments of the track.
    strength 0..1 (0.5 = natural). Works in place. */
RepairReport repairTrack (std::vector<float>& x, double sampleRate, float strength = 0.5f,
                          const std::vector<std::pair<long, long>>* sharedDropouts = nullptr);

/** Moments where this track's sound suddenly falls away (36 dB+, to below -50 dBFS) for 3-20 ms and comes back:
    a dropout - or a note stopped by hand. Sample ranges [start, end). */
std::vector<std::pair<long, long>> findDropoutCandidates (const std::vector<float>& x, double sampleRate);

/** The ones that happen on EVERY input at the same moment: the computer lost audio (a note you stop affects one
    instrument, not every microphone in the room). Pass the result to repairTrack for each track. */
std::vector<std::pair<long, long>> sharedDropouts (const std::vector<std::vector<std::pair<long, long>>>& perTrack, double sampleRate);

} // namespace spasix
