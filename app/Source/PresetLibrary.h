#pragma once

#include <JuceHeader.h>

#include "spasix/ChannelStrip.h"
#include "spasix/PresetImport.h"

/** Built-in SpasiX presets plus vocal chains imported from Cubase track presets.
    Imported files are copied to the user's SpasiX folder and re-read at start-up. */
namespace PresetLibrary
{
    struct Entry
    {
        juce::String name;
        juce::String group;          // "SpasiX", "Cubase", "Effects"
        juce::String description;
        spasix::ChannelSettings settings;
        bool isEffect = false;
    };

    juce::File folder();
    void reload();
    const std::vector<Entry>& imported();

    /** Copies .trackpreset files into the library. Returns a human-readable summary. */
    juce::String importFiles (const juce::Array<juce::File>& files);

    /** Everything that fits a track of this source: built-in first, then imported chains for vocals. */
    std::vector<Entry> forSource (spasix::SourceType source);

    bool acceptsImportedChains (spasix::SourceType source);
}
