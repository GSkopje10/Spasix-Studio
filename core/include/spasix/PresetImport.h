#pragma once

#include "ChannelStrip.h"

#include <string>
#include <vector>

namespace spasix
{

/** A vocal / instrument chain converted from a Cubase track preset (.trackpreset). */
struct ImportedChain
{
    std::string name;
    bool isEffect = false;                    // "SFX - Telephone" style presets: never auto-picked by the AI
    std::vector<ModuleSettings> modules;
    std::vector<std::string> approximated;    // plugins recreated approximately
    std::vector<std::string> skipped;         // plugins SpasiX can't recreate yet
    std::string error;                        // non-empty if the file couldn't be read

    ChannelSettings toChannelSettings() const;
};

/** Reads the Steinberg stock-plugin inserts (StudioEQ, EQ, Compressor, Tube/Vintage Compressor,
    DeEsser, RoomWorks, PingPong/Stereo Delay, Chorus, ...) from a .trackpreset file's text and
    recreates them with SpasiX modules. */
ImportedChain importCubaseTrackPreset (const std::string& fileText, const std::string& presetName);

} // namespace spasix
