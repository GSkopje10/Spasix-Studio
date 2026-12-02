#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <vector>

/** Everything that went wrong while recording, with the exact time in the take - so a cut, a pop or a noise can be
    traced to its cause (the computer was busy, the disk fell behind, the driver skipped, the input overloaded).

    The audio thread only pushes small events into a lock-free queue; the message thread collects them, and when the
    take ends everything is written to "Recording log.txt" in the take's folder (and to SpasiX Studio/Logs), together
    with a scan of the recorded files for pops and holes. */
class RecordingLog
{
public:
    enum class Kind
    {
        BusyKept,     // the studio was busy for a moment - the input was kept and written a block later (nothing lost)
        InputLost,    // the studio was busy too long - this block of input could not be kept (a cut)
        DiskBehind,   // the disk was too slow - samples could not be written (a cut)
        SlowBlock,    // the computer took almost too long for one audio block (a cut / click is likely around here)
        DriverXRun,   // the audio driver itself reported a skip (USB / driver / buffer too small)
        InputClip     // an input reached full scale (gain too high: distortion)
    };

    struct Event { Kind kind; long long pos; int track; int amount; };

    // ------------------------------------------------------------------ audio thread (lock-free, never blocks)
    void push (Kind k, long long pos, int track = -1, int amount = 0) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 > 0) { buffer[(size_t) s1] = { k, pos, track, amount }; fifo.finishedWrite (1); }
        else overflow.fetch_add (1);
    }

    // ------------------------------------------------------------------ message thread
    void start (double sampleRate, const juce::String& deviceInfo, int xrunsAtStart)
    {
        drain();
        events.clear();
        overflow = 0;
        fs = sampleRate;
        device = deviceInfo;
        xrunBase = xrunsAtStart;
        started = juce::Time::getCurrentTime();
        active = true;
    }

    /** Collects what the audio thread reported; `xruns` = the driver's skip counter now, `pos` = where the take is. */
    void poll (int xruns, long long pos)
    {
        drain();
        if (active && xruns > xrunBase)
        {
            events.push_back ({ Kind::DriverXRun, pos, -1, xruns - xrunBase });
            xrunBase = xruns;
        }
    }

    bool isActive() const { return active; }

    /** The take is done: write the log (with a scan of the files) and return a one-line summary ("" when all was clean). */
    juce::String finish (const juce::File& takeFolder, const juce::Array<juce::File>& files, const juce::StringArray& names, long long recordStart)
    {
        drain();
        active = false;
        juce::String body;
        body << "SpasiX recording log - " << started.toString (true, true) << "\n"
             << "Device: " << device << "\n"
             << "Take folder: " << takeFolder.getFullPathName() << "\n\n";

        int cuts = 0, busy = 0, clips = 0, slow = 0;
        juce::String lines;
        for (const auto& e : events)
        {
            const double sec = (double) juce::jmax (0LL, e.pos - recordStart) / fs;
            const juce::String who = e.track >= 0 && e.track < names.size() ? " [" + names[e.track] + "]" : juce::String();
            switch (e.kind)
            {
                case Kind::BusyKept:   ++busy; lines << stamp (sec) << "  studio busy - input kept, nothing lost" << "\n"; break;
                case Kind::InputLost:  ++cuts; lines << stamp (sec) << "  CUT: the studio was busy too long - one audio block of input lost" << "\n"; break;
                case Kind::DiskBehind: ++cuts; lines << stamp (sec) << "  CUT: the disk fell behind - " << e.amount << " samples not written" << who << "\n"; break;
                case Kind::SlowBlock:  ++slow; lines << stamp (sec) << "  computer slow for one block (" << e.amount << "% of the time it had) - a click is possible" << "\n"; break;
                case Kind::DriverXRun: ++cuts; lines << stamp (sec) << "  CUT: the audio driver skipped (" << e.amount << "x) - USB, driver or a too small buffer" << "\n"; break;
                case Kind::InputClip:  ++clips; lines << stamp (sec) << "  input overloaded (clipping)" << who << " - turn that gain down a little" << "\n"; break;
            }
        }
        if (overflow.load() > 0) lines << "(" << overflow.load() << " more events were not logged - far too many problems at once)\n";

        // the recorded files themselves: sudden jumps (pops) and runs of exact silence (holes) - on all tracks at once = the computer
        juce::String scan;
        int pops = 0, holes = 0;
        scanFiles (files, names, scan, pops, holes);

        body << "SUMMARY: " << cuts << " cut(s), " << pops << " pop(s), " << holes << " hole(s), " << slow << " slow moment(s), "
             << clips << " clipping moment(s), " << busy << " busy moment(s) rescued\n\n";
        body << "DURING THE RECORDING\n" << (lines.isEmpty() ? juce::String ("  nothing went wrong\n") : lines) << "\n";
        body << "IN THE RECORDED FILES\n" << (scan.isEmpty() ? juce::String ("  no pops, no holes\n") : scan) << "\n";
        body << "WHAT THE WORDS MEAN\n"
                "  cut / hole: audio is missing there. A busy computer, a slow disk or the USB / driver. Try: a bigger buffer (256-512),\n"
                "  close other apps, plug the Scarlett straight into the laptop (no hub), power cable in, Windows 'Best performance'.\n"
                "  pop: a sudden jump in the sound at the same moment on every input = the computer / driver, not you.\n"
                "  clipping: the input was too loud - set the gain so the loudest part peaks around -10 dB.\n";

        takeFolder.getChildFile ("Recording log.txt").replaceWithText (body);
        // SpasiX Studio / Logs (song folder > Songs > SpasiX Studio) - never a folder among the songs
        auto logs = takeFolder.getParentDirectory().getParentDirectory().getParentDirectory().getChildFile ("Logs");
        if (logs.createDirectory()) logs.getChildFile ("recording-log.txt").appendText ("\n================================================\n" + body);

        if (cuts + pops + holes + clips == 0) return {};
        juce::StringArray parts;
        if (cuts + holes > 0) parts.add (juce::String (cuts + holes) + (cuts + holes == 1 ? " cut" : " cuts"));
        if (pops > 0)  parts.add (juce::String (pops) + (pops == 1 ? " pop" : " pops"));
        if (clips > 0) parts.add (juce::String (clips) + " clipping moment" + (clips == 1 ? "" : "s"));
        return "Recording check: " + parts.joinIntoString (", ") + " - the exact times are in 'Recording log.txt' (Pool > Show in folder).";
    }

    static juce::String stamp (double sec)
    {
        const int m = (int) (sec / 60.0);
        return juce::String (m) + ":" + juce::String (sec - m * 60.0, 3).paddedLeft ('0', 6);
    }

private:
    void drain()
    {
        int s1, n1, s2, n2;
        const int ready = fifo.getNumReady();
        fifo.prepareToRead (ready, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) events.push_back (buffer[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) events.push_back (buffer[(size_t) (s2 + i)]);
        fifo.finishedRead (n1 + n2);
    }

    void scanFiles (const juce::Array<juce::File>& files, const juce::StringArray& names, juce::String& out, int& pops, int& holes) const
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        const int hop = juce::jmax (1, (int) (fs * 0.002));   // 2 ms frames
        std::vector<std::vector<float>> jumpScore;             // per file: the biggest sample jump per frame, relative to the frame's level
        std::vector<std::vector<char>> zeroRun;
        for (int f = 0; f < files.size(); ++f)
        {
            std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (files[f]) };
            if (rd == nullptr) continue;
            const int n = (int) juce::jmin ((juce::int64) rd->lengthInSamples, (juce::int64) (fs * 60 * 60));
            juce::AudioBuffer<float> b (1, n);
            rd->read (&b, 0, n, 0, true, false);
            const float* x = b.getReadPointer (0);
            const int frames = n / hop;
            std::vector<float> js ((size_t) frames, 0.0f);
            std::vector<char> zr ((size_t) frames, 0);
            for (int k = 0; k < frames; ++k)
            {
                float jump = 0, lvl = 0; int zeros = 0;
                for (int i = k * hop + 1; i < (k + 1) * hop; ++i)
                {
                    jump = juce::jmax (jump, std::abs (x[i] - x[i - 1]));
                    lvl = juce::jmax (lvl, std::abs (x[i]));
                    zeros += x[i] == 0.0f ? 1 : 0;
                }
                // a pop: a jump far bigger than this moment's normal movement
                float around = 0;
                for (int i = juce::jmax (1, k * hop - 4 * hop); i < juce::jmin (n, k * hop + 5 * hop); i += 7) around += std::abs (x[i] - x[i - 1]);
                around /= (float) juce::jmax (1, (9 * hop) / 7);
                js[(size_t) k] = jump > 0.08f && jump > 12.0f * (around + 1e-4f) ? jump : 0.0f;
                zr[(size_t) k] = (char) (zeros >= hop - 2 && k > 0 ? 1 : 0);
            }
            jumpScore.push_back (std::move (js));
            zeroRun.push_back (std::move (zr));
            juce::ignoreUnused (names);
        }
        if (jumpScore.empty()) return;
        const size_t frames = jumpScore[0].size();
        long long lastPop = -1000, lastHole = -1000;
        for (size_t k = 0; k < frames; ++k)
        {
            int popTracks = 0, holeTracks = 0;
            bool centre = false;
            float biggest = 0.0f;
            for (size_t f = 0; f < jumpScore.size(); ++f)
            {
                // within 2 ms either side: the same glitch can land in a neighbouring frame on another input
                bool hit = false;
                for (size_t q = k > 0 ? k - 1 : 0; q <= k + 1 && q < jumpScore[f].size(); ++q) hit |= jumpScore[f][q] > 0;
                if (hit) ++popTracks;
                if (k < jumpScore[f].size() && jumpScore[f][k] > 0) { centre = true; biggest = juce::jmax (biggest, jumpScore[f][k]); }
                if (k < zeroRun[f].size() && zeroRun[f][k] && k > 0 && ! zeroRun[f][k - 1]) ++holeTracks;
            }
            const double sec = (double) (k * (size_t) hop) / fs;
            // every input jumps at the same instant = the computer / driver (a voice or a strum never does that on both);
            // on one input only, just the really big clicks (a touch on the cable / mic) - not the normal sharp sounds of music
            const bool allInputs = jumpScore.size() > 1 && popTracks == (int) jumpScore.size();
            if (centre && (allInputs || biggest > 0.4f) && (long long) k - lastPop > 100)
            {
                ++pops; lastPop = (long long) k;
                out << "  " << stamp (sec) << "  pop" << (allInputs ? " on every input at once (computer / driver)"
                                                                    : " - a loud click on one input (a touch on the cable or the mic)") << "\n";
            }
            // a hole in the middle of sound (not the start, not a fade to silence): the computer dropped audio
            if (holeTracks > 0 && (long long) k - lastHole > 100 && k > 50)
            {
                bool soundBefore = false;
                for (size_t f = 0; f < jumpScore.size(); ++f) if (k >= 2 && ! zeroRun[f][k - 2]) soundBefore = true;
                if (soundBefore)
                {
                    ++holes; lastHole = (long long) k;
                    out << "  " << stamp (sec) << "  hole: exact silence in the middle of the sound - audio missing (computer / driver)\n";
                }
            }
        }
    }

    juce::AbstractFifo fifo { 1024 };
    std::array<Event, 1024> buffer {};
    std::atomic<int> overflow { 0 };
    std::vector<Event> events;
    double fs = 48000.0;
    juce::String device;
    int xrunBase = 0;
    juce::Time started;
    bool active = false;
};
