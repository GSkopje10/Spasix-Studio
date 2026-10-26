#pragma once

#include "Music.h"

#include <string>
#include <vector>

namespace spasix
{

struct ArrangeOptions
{
    ProductionStyle style = ProductionStyle::Pop;
    bool drums = true, bass = true, keys = true, pad = true;   // keys = the main harmony instrument, pad = the sustained layer
    float energy = 0.6f;     // 0..1 how busy/full
    unsigned seed = 1;       // different seeds = different variations
};

/** Instrument names for a style, in the order drums, bass, keys, pad (e.g. Soul: Drums, Bass, Rhodes, Organ). */
std::vector<std::string> instrumentNames (ProductionStyle style);

struct InstrumentStem
{
    std::string name;
    std::vector<float> left, right;
    float gainDb = 0.0f;
};

/** Builds an arrangement that follows the song's tracked beats (so it stays with a live performance),
    its chords and its sections (sparse verses, full choruses). Instruments are synthesised. */
std::vector<InstrumentStem> arrangeSong (const SongAnalysis& song, double fs, int numSamples, const ArrangeOptions& opts);

} // namespace spasix
