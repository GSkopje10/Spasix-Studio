#pragma once

#include "Music.h"

#include <string>
#include <vector>

namespace spasix
{

struct ArrangeOptions
{
    SoundStyle style = SoundStyle::Pop;
    bool drums = true, bass = true, keys = true, pad = true;
    float energy = 0.6f;     // 0..1 how busy/full
    unsigned seed = 1;       // different seeds = different variations
};

struct InstrumentStem
{
    std::string name;
    std::vector<float> left, right;
    float gainDb = 0.0f;
};

/** Builds an arrangement that follows the song's tempo, chords and sections.
    Instruments are synthesised (no sample libraries needed). */
std::vector<InstrumentStem> arrangeSong (const SongAnalysis& song, double fs, int numSamples, const ArrangeOptions& opts);

} // namespace spasix
