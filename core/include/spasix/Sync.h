#pragma once

#include <vector>

namespace spasix
{

/** How late (or early) a newly recorded part is against what the player heard while recording it: the tracks that
    were already there, or the click. It compares WHEN things start (strums, words, hits), not how they sound, so a
    voice can be lined up against a guitar, or a bass against the click.

    lagMs > 0: the new part is late by that much (move it earlier). confidence: how clearly one lag stands out
    (real matches score far above 12; unrelated parts stay under ~5); found = false when the two have too little in common to tell. */
struct SyncResult
{
    double lagMs = 0.0;
    double confidence = 0.0;
    bool found = false;
};

SyncResult findLateness (const float* part, int partLength, const float* reference, int referenceLength, double sampleRate,
                         double maxEarlyMs = 60.0, double maxLateMs = 250.0);

/** A reference made of clicks: a short burst on every beat (beat 0 at sample `firstBeat`), for findLateness. */
std::vector<float> clickReference (int length, double sampleRate, double bpm, long long firstBeat);

/** The delay test: short noise bursts at uneven times (so no burst can be mistaken for another), 4.6 s long.
    Played out of the headphones / speakers while every input listens. */
std::vector<float> delayTestSignal (double sampleRate);

/** How long it took the delay test to come back in on an input: the computer's real recording delay (out + in),
    which Windows drivers often report 50-200 ms wrong. found = false: this input didn't hear it. */
SyncResult findRoundTrip (const float* sent, int sentLength, const float* heard, int heardLength, double sampleRate);

/** Moves a recording earlier by lagSamples (negative: later), keeping its length: the start is dropped, silence at the end. */
void shiftEarlier (std::vector<float>& x, long long lagSamples);

} // namespace spasix
