#pragma once

#include <JuceHeader.h>

/** If SpasiX ever crashes, it leaves a report behind instead of just disappearing:
      - where in the code it happened (the call stack, with function names from SpasiX's symbol file),
      - the last things you did (tabs, buttons) - the steps that led to it,
      - the version, the audio device and the time.
    On the next start SpasiX says so and shows where the report is, so it can be sent to Claude and fixed for good. */
namespace CrashReport
{
    inline juce::File folder()
    {
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SpasiX Studio").getChildFile ("Crash reports");
    }

    // ---- the last steps (a small ring, cheap enough to keep always on)
    struct Steps
    {
        juce::SpinLock lock;
        juce::StringArray lines;
        void add (const juce::String& s)
        {
            const juce::SpinLock::ScopedLockType sl (lock);
            lines.add (juce::Time::getCurrentTime().formatted ("%H:%M:%S  ") + s);
            if (lines.size() > 60) lines.remove (0);
        }
        juce::String text()
        {
            const juce::SpinLock::ScopedLockType sl (lock);
            return lines.joinIntoString ("\n");
        }
    };
    inline Steps& steps() { static Steps s; return s; }
    inline void step (const juce::String& what) { steps().add (what); }
    inline juce::String& context() { static juce::String c; return c; }   // version, device...

    /** Called by Windows / the system when SpasiX crashes: write everything we know, quickly. */
    inline void onCrash (void*)
    {
        const auto f = folder().getChildFile ("SpasiX crash " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".txt");
        folder().createDirectory();
        juce::String r;
        r << "SPASIX STUDIO CRASH REPORT\n"
          << "Time: " << juce::Time::getCurrentTime().toString (true, true) << "\n"
          << context() << "\n"
          << "Windows: " << juce::SystemStats::getOperatingSystemName() << ",  memory " << juce::SystemStats::getMemorySizeInMegabytes() << " MB\n\n"
          << "WHERE IT HAPPENED (call stack):\n" << juce::SystemStats::getStackBacktrace() << "\n"
          << "THE LAST STEPS:\n" << steps().text() << "\n";
        f.replaceWithText (r);
    }

    /** Remembers every button you press and every tab you open (for the report). */
    struct ClickWatcher : public juce::MouseListener
    {
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (auto* b = dynamic_cast<juce::Button*> (e.eventComponent))
                step ("clicked '" + (b->getButtonText().isNotEmpty() ? b->getButtonText() : b->getName()) + "'");
            else if (e.eventComponent != nullptr && e.eventComponent->getName().isNotEmpty())
                step ("clicked " + e.eventComponent->getName());
        }
    };

    inline void install()
    {
        juce::SystemStats::setApplicationCrashHandler (onCrash);
        static ClickWatcher watcher;
        juce::Desktop::getInstance().addGlobalMouseListener (&watcher);
        step ("SpasiX started");
    }

    /** The newest report SpasiX hasn't told you about yet (invalid when none). */
    inline juce::File unseenReport (juce::PropertiesFile& props)
    {
        auto files = folder().findChildFiles (juce::File::findFiles, false, "SpasiX crash *.txt");
        juce::File newest;
        for (auto& f : files) if (! newest.exists() || f.getLastModificationTime() > newest.getLastModificationTime()) newest = f;
        if (! newest.exists() || props.getValue ("crashSeen") == newest.getFileName()) return {};
        return newest;
    }
}
