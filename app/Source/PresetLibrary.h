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
        juce::String group;          // "Your sound", "SpasiX", "Song", "Cubase", "Effects"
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

    /** Where Cubase keeps your own track presets (AppData\Roaming\Steinberg\Track Presets, Documents\Steinberg...). */
    juce::Array<juce::File> cubaseFolders();
    /** Every .trackpreset in those folders that isn't in SpasiX yet. */
    juce::Array<juce::File> findCubasePresets();

    /** Single studio effects to drop onto a track (plate, hall, delay, compressor, de-esser, tape...). */
    const std::vector<Entry>& effects();

    /** The single effects inside your VIP presets (Warm Ballad reverb, echo, Soul Power low-note lift...),
        exactly as tuned there - to add one to any track or put one back. */
    const std::vector<Entry>& vipEffects();

    /** What the preset browser shows: for a recorded track of this source, or for a finished song.
        Order: Your sound, SpasiX, (Song), Your Cubase presets, Effects. */
    std::vector<Entry> browser (bool forSong, spasix::SourceType source);
}
