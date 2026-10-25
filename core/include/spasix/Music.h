#pragma once

#include "Session.h"

#include <string>
#include <vector>

namespace spasix
{

struct Chord
{
    int    root = 0;        // pitch class 0 = C
    bool   minor = false;
    double startSec = 0, endSec = 0;
    std::string name() const;
};

/** What the AI band needs to know about a song. */
struct SongAnalysis
{
    double bpm = 0;
    double firstBeatSec = 0;
    int    beatsPerBar = 4;
    int    keyRoot = 0;          // pitch class
    bool   keyMinor = false;
    float  keyConfidence = 0;    // 0..1
    std::vector<Chord> chords;   // one per bar (or half bar when the harmony moves faster)
    std::vector<float> barEnergy;// 0..1 loudness per bar (verse vs chorus)
    double durationSec = 0;

    std::string keyName() const;
    double barLength() const { return beatsPerBar * 60.0 / bpm; }
};

/** Tempo (unless known), key, chords and section energy from the performance tracks. */
SongAnalysis analyseSong (const std::vector<const float*>& tracks, int numSamples, double fs, double knownBpm = 0, int beatsPerBar = 4);

/** Time-domain PSOLA pitch shifter for voice. `semitones` is evaluated per pitch period
    (time in seconds, detected f0 in Hz or 0 when unvoiced). Duration and formants are kept. */
std::vector<float> shiftVoice (const float* x, int n, double fs, const std::vector<float>& semitonesPerFrame, double frameSec);

struct BackingVocalOptions
{
    bool doubles = true;          // tight double left + right
    bool harmonyAbove = true;     // diatonic 3rd above
    bool harmonyBelow = false;    // diatonic 3rd below an octave down (a 6th below)
    bool octaveBelow = false;
    bool loudPartsOnly = true;    // only where the lead is in its louder sections (choruses)
};

struct VocalStem
{
    std::string name;
    std::vector<float> audio;     // mono, same length as the lead
    float pan = 0.0f;
    float gainDb = -8.0f;
};

/** Generates backing vocals from the lead vocal, in the song's key. */
std::vector<VocalStem> makeBackingVocals (const float* lead, int n, double fs, const SongAnalysis& song, const BackingVocalOptions& opts);

} // namespace spasix
