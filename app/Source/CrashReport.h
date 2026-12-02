#pragma once

#include <JuceHeader.h>
#include <cstring>
#include <atomic>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dbghelp.h>
 #pragma comment (lib, "dbghelp.lib")
#endif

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

   #if JUCE_WINDOWS
    /** Where the message thread is right now (it is frozen): its call stack, with function names. */
    inline juce::String messageThreadStack (unsigned long threadId)
    {
        juce::String out;
        HANDLE th = OpenThread (THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, threadId);
        if (th == nullptr) return "(couldn't open the frozen thread)";
        if (SuspendThread (th) == (DWORD) -1) { CloseHandle (th); return "(couldn't pause the frozen thread)"; }
        CONTEXT ctx {}; ctx.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext (th, &ctx))
        {
            HANDLE proc = GetCurrentProcess();
            SymInitialize (proc, nullptr, TRUE);
            STACKFRAME64 f {};
            f.AddrPC.Offset = ctx.Rip;    f.AddrPC.Mode = AddrModeFlat;
            f.AddrFrame.Offset = ctx.Rbp; f.AddrFrame.Mode = AddrModeFlat;
            f.AddrStack.Offset = ctx.Rsp; f.AddrStack.Mode = AddrModeFlat;
            for (int i = 0; i < 40; ++i)
            {
                if (! StackWalk64 (IMAGE_FILE_MACHINE_AMD64, proc, th, &f, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr)) break;
                if (f.AddrPC.Offset == 0) break;
                char buf[sizeof (SYMBOL_INFO) + 256] {};
                auto* sym = (SYMBOL_INFO*) buf; sym->SizeOfStruct = sizeof (SYMBOL_INFO); sym->MaxNameLen = 255;
                DWORD64 disp = 0;
                out << i << ": " << (SymFromAddr (proc, f.AddrPC.Offset, &disp, sym) ? juce::String (sym->Name) + " + 0x" + juce::String::toHexString ((juce::int64) disp)
                                                                                 : "0x" + juce::String::toHexString ((juce::int64) f.AddrPC.Offset)) << "\n";
            }
        }
        ResumeThread (th);
        CloseHandle (th);
        return out;
    }
   #endif

    /** A freeze (the window "Not responding"): a watchdog notices the screen stopped updating for 8 s and writes a
        report - where SpasiX was stuck and the last steps - so it can be fixed like a crash. */
    struct FreezeWatch : private juce::Thread, private juce::Timer
    {
        FreezeWatch() : juce::Thread ("SpasiX freeze watch")
        {
           #if JUCE_WINDOWS
            mainId = GetCurrentThreadId();
           #endif
            beat = juce::Time::getMillisecondCounterHiRes();
            startTimer (500);
            startThread();
        }
        ~FreezeWatch() override { stopTimer(); stopThread (2000); }
        void timerCallback() override { beat = juce::Time::getMillisecondCounterHiRes(); reported = false; }
        void run() override
        {
            while (! threadShouldExit())
            {
                wait (1000);
                const double stuck = juce::Time::getMillisecondCounterHiRes() - beat.load();
                if (stuck < 8000.0 || reported) continue;
                reported = true;
                juce::String r;
                r << "SPASIX STUDIO FREEZE REPORT (the window stopped responding for " << juce::String (stuck / 1000.0, 0) << " s)\n"
                  << "Time: " << juce::Time::getCurrentTime().toString (true, true) << "\n" << context() << "\n\n";
               #if JUCE_WINDOWS
                r << "WHERE IT WAS STUCK (call stack):\n" << messageThreadStack (mainId) << "\n";
               #endif
                r << "THE LAST STEPS:\n" << steps().text() << "\n";
                const auto log = folder().getParentDirectory().getChildFile ("Logs").getChildFile ("ai-producer-log.txt");
                if (log.existsAsFile()) { juce::StringArray l; l.addLines (log.loadFileAsString()); l.removeRange (0, juce::jmax (0, l.size() - 15)); r << "\nAI PRODUCER (last lines):\n" << l.joinIntoString ("\n") << "\n"; }
                folder().createDirectory();
                folder().getChildFile ("SpasiX freeze " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + ".txt").replaceWithText (r);
            }
        }
        std::atomic<double> beat { 0.0 };
        std::atomic<bool> reported { false };
        unsigned long mainId = 0;
    };

    inline void install()
    {
        static FreezeWatch freezeWatch;
        juce::SystemStats::setApplicationCrashHandler (onCrash);
        static ClickWatcher watcher;
        juce::Desktop::getInstance().addGlobalMouseListener (&watcher);
        step ("SpasiX started");
    }

    /** A recording that was still being written when SpasiX crashed has a broken WAV header (it says "0 seconds").
        The sound itself is all there: fix the header so the take plays again. Returns how many files were rescued. */
    inline int rescueRecordings (const juce::File& songsRoot)
    {
        int fixed = 0;
        for (auto& f : songsRoot.findChildFiles (juce::File::findFiles, true, "*.wav"))
        {
            const auto size = f.getSize();
            if (size < 64 || size > 0xFFFFFFF0LL) continue;
            juce::MemoryBlock head;
            {
                juce::FileInputStream in (f);
                if (! in.openedOk()) continue;
                in.readIntoMemoryBlock (head, juce::jmin<juce::int64> (size, 4096));
            }
            auto* d = static_cast<const char*> (head.getData());
            auto u32 = [&] (size_t o) { return (juce::uint32) (juce::uint8) d[o] | ((juce::uint32) (juce::uint8) d[o + 1] << 8) | ((juce::uint32) (juce::uint8) d[o + 2] << 16) | ((juce::uint32) (juce::uint8) d[o + 3] << 24); };
            if (head.getSize() < 44 || std::memcmp (d, "RIFF", 4) != 0 || std::memcmp (d + 8, "WAVE", 4) != 0) continue;
            size_t pos = 12, dataAt = 0; juce::uint32 blockAlign = 0;
            while (pos + 8 <= head.getSize())
            {
                const juce::uint32 len = u32 (pos + 4);
                if (std::memcmp (d + pos, "fmt ", 4) == 0 && pos + 22 <= head.getSize()) blockAlign = (juce::uint32) (juce::uint8) d[pos + 20] | ((juce::uint32) (juce::uint8) d[pos + 21] << 8);
                if (std::memcmp (d + pos, "data", 4) == 0) { dataAt = pos; break; }
                pos += 8 + len + (len & 1);
            }
            if (dataAt == 0 || blockAlign == 0) continue;
            juce::uint32 want = (juce::uint32) (size - (juce::int64) dataAt - 8);
            want -= want % blockAlign;
            if (u32 (4) == (juce::uint32) (size - 8) || u32 (dataAt + 4) >= want) continue;   // closed properly: never touch it
            juce::FileOutputStream out (f);
            if (! out.openedOk()) continue;
            out.setPosition (4);           out.writeInt ((int) (size - 8));
            out.setPosition ((juce::int64) dataAt + 4); out.writeInt ((int) want);
            out.flush();
            ++fixed;
        }
        return fixed;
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
