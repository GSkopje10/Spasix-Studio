#pragma once

#include "Modules.h"
#include "Mastering.h"

#include <string>
#include <vector>

namespace spasix
{

/** Simple, musical controls for improving a finished stereo song (an imported mix).
    Everything at 0 means: the song plays exactly as it was imported. */
struct SongPolish
{
    std::string preset = "Original";
    float reverb = 0.0f;       // 0..1 extra space / depth
    float roomSize = 0.75f;    // 0..1 small room .. big hall
    float warmth = 0.0f;       // 0..1 tape-style saturation, fuller low-mids
    float brightness = 0.0f;   // -1..1 darker .. brighter top
    float presence = 0.0f;     // -1..1 vocal / lead forward or back (around 3 kHz)
    float lowEnd = 0.0f;       // -1..1 less .. more bass
    float glue = 0.0f;         // 0..1 gentle compression that holds the mix together

    bool isOriginal() const;
};

/** The insert chain these settings produce (empty when nothing is on). */
std::vector<ModuleSettings> buildSongChain (const SongPolish& p);

struct SongPolishPreset
{
    std::string name, description;
    SongPolish settings;
};
const std::vector<SongPolishPreset>& songPolishPresets();

/** Listens to the song (spectral balance against a modern reference, dynamics, how much space it already has)
    and suggests settings. `why` explains each move in plain words. */
SongPolish suggestSongPolish (const float* left, const float* right, int numSamples, double fs, std::vector<std::string>& why);

/** AI mastering: listens to the finished mix and sets the master (tone, glue, warmth, width) for the chosen target. */
MasterSettings suggestMaster (const float* left, const float* right, int numSamples, double fs, MasterTarget target, std::vector<std::string>& why);

} // namespace spasix
