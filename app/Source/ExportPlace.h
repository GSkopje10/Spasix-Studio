#pragma once

#include <JuceHeader.h>
#include "LastExport.h"
#include "StudioTheme.h"

/** Where exported files go. Every export is always kept in the song's Exports folder (so the Pool can play it and
    knows it was exported); on top of that the user can have a copy saved to a folder of their choice:
      Pool only  - nothing else,
      Ask        - a folder picker opens before every export,
      Folder     - always the same folder, set once. */
namespace ExportPlace
{
    enum Mode { PoolOnly = 0, Ask = 1, Folder = 2 };

    inline Mode mode()
    {
        auto* p = Theme::settings();
        // default: straight into Documents > SpasiX Studio > Exports (no question) - a second copy elsewhere is optional
        return p == nullptr ? PoolOnly : (Mode) juce::jlimit (0, 2, p->getIntValue ("exportMode3", (int) PoolOnly));
    }
    inline juce::File folder()
    {
        auto* p = Theme::settings();
        const auto path = p != nullptr ? p->getValue ("exportFolder") : juce::String();
        return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
    }
    inline void setMode (Mode m)               { if (auto* p = Theme::settings()) { p->setValue ("exportMode3", (int) m); p->saveIfNeeded(); } }
    inline void setFolder (const juce::File& f) { if (auto* p = Theme::settings()) { p->setValue ("exportFolder", f.getFullPathName()); p->saveIfNeeded(); } }

    inline juce::String describe()
    {
        switch (mode())
        {
            case Ask:    return "SpasiX asks you where to save, every time you export.";
            case Folder: return folder().isDirectory() ? "Saved to: " + folder().getFullPathName() : juce::String ("Pick a folder (the one you chose is gone).");
            default:     return "Saved in Documents > SpasiX Studio > Exports (Dry Original recordings / Mastered).";
        }
    }

    /** Lets the user pick a folder; then (folder) - an invalid File when cancelled. */
    inline void pickFolder (std::unique_ptr<juce::FileChooser>& holder, const juce::String& title, std::function<void (juce::File)> then)
    {
        auto start = folder().isDirectory() ? folder() : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        holder = std::make_unique<juce::FileChooser> (title, start);
        holder->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                             [then] (const juce::FileChooser& fc)
                             {
                                 const auto f = fc.getResult();
                                 then (f.isDirectory() ? f : juce::File());
                             });
    }

    /** Call before an export starts (message thread). then (destination, go):
        destination = extra folder for a copy (invalid = Pool only); go = false when the user cancelled the picker. */
    inline void chooseDestination (std::unique_ptr<juce::FileChooser>& holder, std::function<void (juce::File, bool)> then)
    {
        const auto m = mode();
        if (m == PoolOnly) { then ({}, true); return; }
        if (m == Folder && folder().isDirectory()) { then (folder(), true); return; }
        pickFolder (holder, "Where do you want to save it? (masters go in a 'Mastered' folder, dry files in 'Dry')", [then, m] (juce::File f)
        {
            if (! f.isDirectory()) { then ({}, false); return; }
            if (m == Folder || m == Ask) setFolder (f);   // remembered: next time the picker opens there
            then (f, true);
        });
    }

    /** Copies the exported files into dest (any thread). Returns one line for the result text, or "" for Pool only. */
    inline juce::String copyTo (const juce::Array<juce::File>& files, const juce::File& dest)
    {
        if (! dest.isDirectory() || files.isEmpty()) return {};
        int ok = 0;
        juce::String failed;
        for (auto& f : files)
        {
            if (! f.existsAsFile()) continue;
            // keep the kind folder (Mastered / Dry / ...) so the files stay sorted where you save them too
            const auto kind = f.getParentDirectory().getFileName();
            const auto folder = kind == "Exports" ? dest : dest.getChildFile (kind);
            folder.createDirectory();
            const auto target = folder.getChildFile (f.getFileName());
            if (target == f) { ++ok; continue; }
            if (f.copyFileTo (target)) ++ok; else failed << f.getFileName() << " ";
        }
        if (ok > 0)   // "Open folder" opens where the files went: the Mastered / Dry folder inside it when they all went to one
        {
            const auto kind = files.getFirst().getParentDirectory().getFileName();
            const auto sub = kind == "Exports" ? dest : dest.getChildFile (kind);
            LastExport::set (sub.isDirectory() ? sub : dest);
        }
        juce::String s = "Saved to " + dest.getFullPathName() + "  (masters in 'Mastered', dry files in 'Dry' - a copy stays in the Pool)";
        if (failed.isNotEmpty()) s << "\nCould not copy: " << failed << "- is the folder read-only or the file open?";
        return ok > 0 || failed.isNotEmpty() ? s : juce::String();
    }
}
