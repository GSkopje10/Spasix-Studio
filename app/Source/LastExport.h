#pragma once

#include <JuceHeader.h>

/** Where the last export landed, so the "Done" card can offer "Open folder". Any thread. */
namespace LastExport
{
    struct State { juce::CriticalSection lock; juce::File folder; double atMs = 0; };
    inline State& state() { static State s; return s; }

    inline void set (const juce::File& folder)
    {
        if (! folder.isDirectory()) return;
        auto& s = state();
        const juce::ScopedLock sl (s.lock);
        s.folder = folder;
        s.atMs = juce::Time::getMillisecondCounterHiRes();
    }

    /** The folder, if an export finished after `sinceMs`. */
    inline juce::File since (double sinceMs)
    {
        auto& s = state();
        const juce::ScopedLock sl (s.lock);
        return s.atMs >= sinceMs ? s.folder : juce::File();
    }
}
