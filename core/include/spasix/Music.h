#pragma once

#include "Session.h"

#include <array>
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

enum class SectionType { Intro, Verse, PreChorus, Chorus, Bridge, Outro };
const char* toString (SectionType t);

struct Section
{
    SectionType type = SectionType::Verse;
    int firstBar = 0, numBars = 0;   // bars of SongAnalysis
    int number = 1;                  // Verse 1, Verse 2, ...
    std::string name() const;
};

/** What the AI band needs to know about a song. */
struct SongAnalysis
{
    double bpm = 0;              // median tempo
    double firstBeatSec = 0;     // start of bar 0
    int    beatsPerBar = 4;
    bool   tripletFeel = false;  // 12/8, shuffle / soul feel: beats split in three
    int    keyRoot = 0;          // pitch class
    bool   keyMinor = false;
    float  keyConfidence = 0;    // 0..1
    std::vector<double> beats;   // time of every beat; bar b starts at beats[b * beatsPerBar]. Follows a live tempo.
    std::vector<Chord> chords;   // one per bar
    std::vector<float> barEnergy;// 0..1 loudness per bar
    std::vector<Section> sections;
    double durationSec = 0;

    std::string keyName() const;
    double barLength() const { return beatsPerBar * 60.0 / bpm; }
    int numBars() const { return (int) chords.size(); }

    /** Time of a (fractional) beat counted from the start of bar 0, following the tracked beats. */
    double timeAtBeat (double beat) const;
    double barStart (int bar) const { return timeAtBeat ((double) bar * beatsPerBar); }
    /** Section a bar belongs to (nullptr when none). */
    const Section* sectionAt (int bar) const;
    int barAt (double sec) const;
};

/** Beats (following a live tempo), key, chords per bar, sections and energy from the performance tracks.
    knownBpm > 0: recorded to the click from time 0, so the grid is exact.
    tempoHint > 0: no click, but the user says roughly this tempo (tap / x2 / half): beats are tracked around it. */
SongAnalysis analyseSong (const std::vector<const float*>& tracks, int numSamples, double fs, double knownBpm = 0, int beatsPerBar = 4,
                          double tempoHint = 0);

/** Pulls the lead vocal out of a finished stereo mix: keeps what sits in the centre (same in left and right)
    in the voice range, and fades out what's panned or outside it. Lets the AI work on imported songs. */
std::vector<float> extractCentre (const float* left, const float* right, int numSamples, double fs);

/** Time-domain PSOLA pitch shifter for voice. `semitones` is evaluated per pitch period
    (time in seconds, detected f0 in Hz or 0 when unvoiced). Duration and formants are kept. */
std::vector<float> shiftVoice (const float* x, int n, double fs, const std::vector<float>& semitonesPerFrame, double frameSec);

/** Production presets: they set both the AI band and where / how the backing vocals sing. */
enum class ProductionStyle { Pop, Soul, Classic, Modern };
const char* toString (ProductionStyle s);
const char* describe (ProductionStyle s);

/** What the backing singers do in one section. */
struct SectionVocals
{
    bool doubles = false;       // the lead sung again, left and right
    bool harmonyHigh = false;   // a chord tone above the melody
    bool harmonyLow = false;    // a chord tone below the melody
    bool octaveLow = false;     // the melody an octave down (depth)
    bool echoes = false;        // the end of each line answered in harmony
    bool any() const { return doubles || harmonyHigh || harmonyLow || octaveLow || echoes; }
};

/** One entry per song section (same order as SongAnalysis::sections). */
struct BackingVocalPlan
{
    std::vector<SectionVocals> sections;
    std::vector<std::string> reasons;   // why, in plain words, per section
};

/** The AI's suggestion: where backing vocals go for this song and style (e.g. harmonies on choruses). */
BackingVocalPlan suggestBackingVocals (const SongAnalysis& song, ProductionStyle style);

struct VocalStem
{
    std::string name;
    std::vector<float> audio;     // mono, same length as the lead
    float pan = 0.0f;
    float gainDb = -8.0f;
};

/** Sings the plan from the lead vocal: chord-aware harmonies, natural doubles (moving timing and pitch),
    consonants kept out of the backing parts so they stay clean. */
std::vector<VocalStem> makeBackingVocals (const float* lead, int n, double fs, const SongAnalysis& song, const BackingVocalPlan& plan);

} // namespace spasix
