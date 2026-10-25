#pragma once

#include "ChannelStrip.h"
#include "Session.h"

#include <string>
#include <vector>

namespace spasix
{

// ---------------------------------------------------------------- pitch

struct PitchFrame
{
    double timeSec = 0;
    float  hz = 0;          // 0 when unvoiced
    float  confidence = 0;  // 0..1
};

/** YIN fundamental-frequency tracker (de Cheveigne & Kawahara 2002), run on a 16 kHz-ish downsampled copy. */
std::vector<PitchFrame> trackPitch (const float* mono, int numSamples, double fs,
                                    float minHz = 70.0f, float maxHz = 1000.0f);

// ---------------------------------------------------------------- take review

enum class IssueType
{
    Clipping, TooHot, TooQuiet, NoisyRoom, Plosive, Sibilance,
    PitchFlat, PitchSharp, Rushing, Dragging,
    Muddy, Boomy, Thin, Harsh, Dull, Boxy, LowBandwidth
};

enum class Severity { Info, Minor, Major, Critical };

struct Issue
{
    IssueType   type;
    Severity    severity = Severity::Minor;
    double      startSec = 0, endSec = 0;   // equal (0,0) for whole-take issues
    bool        fixableInMix = false;       // true: AI chain fixes it, no retake needed
    std::string title;
    std::string detail;
    std::string fix;
};

enum class Verdict { Keep, PunchIn, Redo };

struct TimeRange { double startSec = 0, endSec = 0; };

/** Energy of each tonal region relative to a reference curve for this source type (dB, + = too much). */
struct ToneProfile
{
    float boomDb = 0;      //  40-120 Hz
    float mudDb = 0;       // 120-500 Hz
    float boxDb = 0;       // 500-1.5k Hz
    float presenceDb = 0;  // 1.5-5 kHz
    float sibilanceDb = 0; // 5-10 kHz
    float airDb = 0;       // 10-16 kHz
};

struct TakeReport
{
    SourceType source = SourceType::Generic;
    double durationSec = 0;
    float  peakDb = -120;
    float  truePeakDb = -120;
    float  loudnessLufs = -70;
    float  noiseFloorDb = -120;
    float  dynamicRangeDb = 0;      // loud vs quiet passages (95th - 10th percentile of active frames)
    float  bandwidthHz = 20000;     // highest frequency with real content (phone / Bluetooth mics stop near 4-8 kHz)
    float  sibilanceHz = 0;         // centre of strongest sibilance, 0 if none
    float  sibilanceAmount = 0;     // 0..1
    float  tuningOffsetCents = 0;   // singer's/instrument's overall reference vs A440
    float  pitchAccuracyCents = 0;  // mean absolute deviation of sustained notes
    int    plosiveCount = 0;
    int    clipCount = 0;
    ToneProfile tone;

    std::vector<Issue> issues;
    std::vector<TimeRange> retakeRanges;   // merged sections worth punching in
    int     score = 100;                   // 0..100 overall take quality
    Verdict verdict = Verdict::Keep;
    std::string summary;
};

struct AnalysisOptions
{
    double bpm = 0;           // > 0 enables timing analysis and bar numbers
    int    beatsPerBar = 4;
    double gridOffsetSec = 0; // time of bar 1 beat 1 in the take
};

/** "Listens" to a recorded take and produces producer-style feedback. */
TakeReport analyzeTake (const float* mono, int numSamples, double fs, SourceType source, const AnalysisOptions& opts = {});

/** Formats a time range as "Bar 12-14 (0:31-0:37)" (or just the clock time without a tempo). */
std::string describeRange (double startSec, double endSec, const AnalysisOptions& opts);

const char* toString (Verdict v);
const char* toString (Severity s);

// ---------------------------------------------------------------- AI chain

struct ChainSuggestion
{
    ChannelSettings settings;
    std::vector<std::string> changes;   // human-readable explanation of each decision
};

/** Builds a processing chain from the analysis: EQ from the tone profile, de-esser tuned to the
    measured sibilance, compression from the dynamics, gate from the noise floor, gain staging. */
ChainSuggestion suggestChain (const TakeReport& report, const ChannelSettings& base);

struct ChainCandidate
{
    std::string name;
    ChannelSettings settings;
    bool isEffect = false;   // creative effects (telephone, lo-fi...) are never auto-picked
};

struct ChainMatch
{
    std::string name;
    int score = 0;           // 0..100
    std::string why;
    ChannelSettings settings;
};

/** "Which chain suits THIS voice?" - renders a section of the take through every candidate chain
    and measures the result against a finished-vocal target (tonal balance, sibilance, dynamics).
    Best match first. */
std::vector<ChainMatch> rankChains (const float* x, int n, double fs, const TakeReport& report, const std::vector<ChainCandidate>& candidates);

} // namespace spasix
