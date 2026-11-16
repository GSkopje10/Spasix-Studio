#pragma once

#include "Session.h"

#include <string>

namespace spasix
{

/** What SpasiX thinks is plugged into one input, from a few seconds of you playing / singing. */
struct InputGuess
{
    bool active = false;          // anything there at all?
    SourceType source = SourceType::Generic;
    float confidence = 0.0f;      // 0..1
    float peakDb = -100.0f;
    std::string why;              // plain words: "one clear pitch, sustained - a voice"
};

/** Listens to one input and guesses the instrument: voice, acoustic guitar (pickup or mic), electric guitar,
    bass, keys, drums. A suggestion - you confirm it in Setup. */
InputGuess guessInstrument (const float* x, int numSamples, double sampleRate);

} // namespace spasix
