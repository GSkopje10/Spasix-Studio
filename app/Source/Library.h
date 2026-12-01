#pragma once

#include <JuceHeader.h>

/** Where everything lives - one tidy place:

        Documents / SpasiX Studio /
            Exports /
                Dry Original recordings /   every take exactly as recorded, always kept   "Song - Take 2 - Lead Vocal - 2026-12-01.wav"
                Mastered /                  every finished, mastered song                   "Song - Take 2 - 2026-12-01.wav"
            Songs /                         the studio's working folders (takes, mixes, versions)
            Logs /

    Anything else you keep in "SpasiX Studio" (your own folders) is never touched. */
namespace Library
{
    inline juce::File root()        { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SpasiX Studio"); }
    inline juce::File songsRoot()   { return root().getChildFile ("Songs"); }
    inline juce::File exportsRoot() { return root().getChildFile ("Exports"); }
    inline juce::File dryDir()      { return exportsRoot().getChildFile ("Dry Original recordings"); }
    inline juce::File masteredDir() { return exportsRoot().getChildFile ("Mastered"); }

    /** "2026-12-01" - goes at the end of every exported file name. */
    inline juce::String dateStamp (juce::Time t = juce::Time::getCurrentTime()) { return t.formatted ("%Y-%m-%d"); }

    /** A song that was never given a real name ("My Song", "My Song 3", "New song"...). */
    inline bool isUnnamed (const juce::String& name)
    {
        const auto n = name.trim().toLowerCase();
        if (n.isEmpty() || n == "untitled" || n == "new song" || n == "song") return true;
        if (n.startsWith ("my song"))
        {
            const auto rest = n.fromFirstOccurrenceOf ("my song", false, false).trim();
            return rest.isEmpty() || rest.containsOnly ("0123456789");
        }
        return n.startsWith ("spasix temp");
    }

    /** A song folder that holds a real SpasiX song (takes or a mix) - not one of your own folders. */
    inline bool isSongFolder (const juce::File& f)
    {
        return f.getNumberOfChildFiles (juce::File::findDirectories, "Take *") > 0
            || f.getChildFile ("mix.json").existsAsFile() || f.getChildFile ("mix.autosave.json").existsAsFile();
    }

    /** The files of one song in an export folder: they all start with "Song name - ". Newest first. */
    inline juce::Array<juce::File> filesOfSong (const juce::File& dir, const juce::String& song)
    {
        auto all = dir.findChildFiles (juce::File::findFiles, false);
        const auto prefix = juce::File::createLegalFileName (song) + " - ";
        all.removeIf ([prefix] (const juce::File& f) { return ! f.getFileName().startsWithIgnoreCase (prefix) || f.getFileName().startsWithChar ('.'); });
        std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        return all;
    }
}
