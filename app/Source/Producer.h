#pragma once

#include "AudioEngine.h"
#include "BusyOverlay.h"
#include "ExportPlace.h"
#include "spasix/SongPolish.h"
#include "spasix/ToneMatch.h"
#include "spasix/Tonal.h"
#include "spasix/Spectrum.h"
#include "spasix/Detect.h"
#include "spasix/Recipe.h"
#include "MixAssistant.h"
#include "Automation.h"
#include "Styles.h"
#include "Library.h"

/** The AI Producer: one click (or none - hands-free) from a dry take to a finished, exported song.
    1. trims the silence before you start and after you finish (non-destructive),
    2. cleans clicks, dropouts and hiss (the originals are kept),
    3. puts the right preset on every track - your VIP presets first - and fits it to THIS recording,
    4. sets the levels (vocal in front, instruments under it),
    5. masters the song,
    6. saves it all as a version, and exports the master + the dry version.
    Everything runs on a background thread; the engine is only changed on the message thread. */
class Producer
{
public:
    Producer (AudioEngine& e, BusyOverlay& o) : engine (e), overlay (o) {}

    bool isBusy() const { return busy; }

    /** The preset the AI would choose for this kind of track (your Style first). */
    static const spasix::Preset* bestPresetFor (spasix::SourceType source, double bpm) { return presetFor (source, bpm); }

    /** exportToo: also write the files (hands-free always does). done gets the report (message thread). */
    void run (bool exportToo, juce::File saveTo = {}, std::function<void (const juce::String&)> done = {})
    {
        const int ti = engine.getSelectedTake();
        if (busy || ti < 0 || ti >= engine.getTakes().size()) return;
        if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
        busy = true;
        overlay.start ("AI Producer is making your song", true);
        auto* self = this;
        const int number = engine.getTakes()[ti].number;
        juce::Thread::launch ([self, exportToo, done, number, saveTo]
        {
            const auto report = self->work (number, exportToo, saveTo);
            juce::MessageManager::callAsync ([self, report, done]
            {
                self->busy = false;
                const bool ok = ! report.startsWith ("Stopped");
                self->overlay.finish (ok, report, false);
                if (done) done (report);
            });
        });
    }

private:
    using S = spasix::SourceType;

    /** Runs f on the message thread and waits for it. */
    static void onMessageThread (std::function<void()> f)
    {
        auto ev = std::make_shared<juce::WaitableEvent>();
        juce::MessageManager::callAsync ([f, ev] { f(); ev->signal(); });
        ev->wait (60000);
    }

    int indexOf (int number)
    {
        auto find = [&]
        {
            int found = -1;
            onMessageThread ([&] { for (int i = 0; i < engine.getTakes().size(); ++i) if (engine.getTakes()[i].number == number) found = i; });
            return found;
        };
        // the take list is rebuilt on the message thread (after the clean-up, the line-up): look it up there, and if it
        // isn't listed (a rescan in between), scan the song folder once more - the take is on disk, it is never "gone"
        int i = find();
        if (i < 0)
        {
            log ("take " + juce::String (number) + " not in the list - rescanning the song folder");
            onMessageThread ([this] { engine.stop(); engine.scanTakesOnDisk(); });
            i = find();
        }
        if (i < 0) log ("take " + juce::String (number) + " still not found; takes on disk: "
                        + juce::String (engine.getSongFolder().findChildFiles (juce::File::findDirectories, false, "Take *").size()));
        return i;
    }

    /** Every step, with the time, in SpasiX Studio / Logs / ai-producer-log.txt (so anything odd can be traced). */
    void log (const juce::String& line)
    {
        auto f = Library::root().getChildFile ("Logs").getChildFile ("ai-producer-log.txt");
        f.getParentDirectory().createDirectory();
        f.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S") + "  " + engine.getSongName() + "  " + line + "\n");
    }

    static std::vector<float> readMono (const juce::File& f, double& fs)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (f) };
        if (rd == nullptr) return {};
        fs = rd->sampleRate;
        juce::AudioBuffer<float> b ((int) rd->numChannels, (int) rd->lengthInSamples);
        rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
        std::vector<float> x ((size_t) b.getNumSamples());
        for (int c = 0; c < b.getNumChannels(); ++c)
            for (int i = 0; i < b.getNumSamples(); ++i) x[(size_t) i] += b.getSample (c, i) / (float) b.getNumChannels();
        return x;
    }

    /** The preset for a track: your VIP ones first, picked by the song's feel; the instrument's own otherwise. */
    static const spasix::Preset* presetFor (S source, double bpm)
    {
        const bool slow = bpm > 0 && bpm < 85, fast = bpm >= 115;
        const char* name = nullptr;
        switch (source)
        {
            // your studio mic + pickup session: depth, words and air back (made from your own dry files)
            case S::Vocal:            name = "VIP Vocal - Studio Mic Soul Depth"; break;   // whatever the tempo (120 is only the default)
            case S::AcousticGuitarDI:
            case S::AcousticGuitarMic:   // your takes are often marked "mic" while the guitar is on its pickup: the VIP fit adapts either way
                                      name = "VIP Guitar - Pickup Natural Depth"; break;
            case S::OneMicCombined:   name = "VIP One Mic - Studio Mic Live Depth"; break;
            default: break;
        }
        {
            const auto fav = Theme::favouritePreset ((int) source);   // your favourite sound always wins
            if (fav.isNotEmpty())
                for (const auto& p : spasix::presetLibrary()) if (juce::String (p.name) == fav) return &p;
        }
        if (name != nullptr)
            for (const auto& p : spasix::presetLibrary()) if (p.name == name) return &p;
        return spasix::presetForStyle (source, slow ? spasix::SoundStyle::Ballad : fast ? spasix::SoundStyle::Pop : spasix::SoundStyle::Acoustic);
    }

    /** Studio-standard loudness of the playing / singing parts, per kind of track (dB RMS). */
    static float levelTarget (S s)
    {
        switch (s)
        {
            case S::Vocal: case S::OneMicCombined: case S::PhoneOrLaptopMic: return -18.0f;
            case S::BackingVocal: return -24.0f;
            case S::Drums:        return -20.0f;
            case S::Bass:         return -21.5f;
            case S::Keys:         return -23.0f;
            case S::Horns:        return -22.0f;
            default:              return -21.0f;   // guitars and anything else: just under the voice
        }
    }

    static float activeRmsDb (const std::vector<float>& x, double fs)
    {
        const int block = juce::jmax (1, (int) (fs * 0.05));
        std::vector<double> p;
        for (size_t s = 0; s + (size_t) block <= x.size(); s += (size_t) block)
        {
            double e = 0;
            for (int i = 0; i < block; ++i) e += (double) x[s + (size_t) i] * x[s + (size_t) i];
            p.push_back (e / block);
        }
        if (p.empty()) return -100.0f;
        const double peak = *std::max_element (p.begin(), p.end());
        double sum = 0; int n = 0;
        for (auto v : p) if (v > peak * 0.001) { sum += v; ++n; }
        return n > 0 && sum > 0 ? (float) (10.0 * std::log10 (sum / n)) : -100.0f;
    }

    juce::String work (int number, bool exportToo, juce::File saveTo)
    {
        juce::StringArray done;
        auto progress = [this] (float p, const juce::String& what) { log (what); overlay.setProgress (p, what); return overlay.keepGoing(); };
        int ti = indexOf (number);
        if (ti < 0) return "Stopped - the take is gone.";
        auto take = engine.getTakes()[ti];
        const bool recorded = ! take.trackFiles.isEmpty();

        if (recorded)
        {
            // ---- 1. trim the silence before the first note and after the last one
            if (! progress (0.02f, "Listening for where the song starts and ends...")) return "Stopped.";
            if (take.edits.empty())
            {
                // where the MUSIC starts and ends - a knock, a breath, the chair or putting the guitar down don't count
                double fs = 48000.0, len = 0;
                std::vector<float> mix;
                for (auto& f : take.trackFiles)
                {
                    const auto x = readMono (f, fs);
                    if (mix.size() < x.size()) mix.resize (x.size(), 0.0f);
                    for (size_t i = 0; i < x.size(); ++i) mix[i] += x[i];
                    len = juce::jmax (len, (double) x.size() / fs);
                }
                const auto b = spasix::musicBounds (mix, fs);
                if (b.first >= 0)
                {
                    const double cutStart = juce::jmax (0.0, b.first - 1.0);   // a second of room before the first note (not sudden)
                    double end = b.second;
                    if (cutStart > 0.3)
                    {
                        onMessageThread ([this, cutStart]
                        {
                            TimelineEdit e; e.type = TimelineEdit::Cut; e.start = 0; e.end = cutStart; engine.addEdit (e);
                            TimelineEdit f; f.type = TimelineEdit::FadeIn; f.start = 0; f.end = 0.6; engine.addEdit (f);   // the room fades in
                        });
                        done.add ("Starts at your first note (" + juce::String (cutStart, 1) + " s of noises / silence before it cut)");
                        end -= cutStart; len -= cutStart;
                    }
                    if (len - end > 0.3)
                    {
                        onMessageThread ([this, end, len]
                        {
                            TimelineEdit f; f.type = TimelineEdit::FadeOut; f.start = juce::jmax (0.0, end - 1.5); f.end = end; engine.addEdit (f);
                            TimelineEdit e; e.type = TimelineEdit::Cut; e.start = end; e.end = len; engine.addEdit (e);
                        });
                        done.add ("Ends when your last note has rung out (the noises after it cut, a soft fade)");
                    }
                }
            }

            // ---- 2. clean-up
            const bool removeBleed = Theme::settings() != nullptr && Theme::settings()->getBoolValue ("removeBleed", false);
            if (! progress (0.08f, removeBleed ? "Fixing cuts and clicks, taking the guitar out of the vocal mic (your originals are kept)..."
                                               : "Fixing cuts and clicks (the guitar stays in the vocal mic: natural depth - your originals are kept)...")) return "Stopped.";
            ti = indexOf (number);
            const auto cleaned = engine.repairTake (ti, 0.5f, [&] (float p, const juce::String& w) { return progress (0.08f + 0.22f * p, w); }, removeBleed);
            if (cleaned.startsWith ("Stopped")) return "Stopped.";
            onMessageThread ([this, number] { engine.reloadTake (number); });
            done.add ("Clean-up: " + cleaned.upToFirstOccurrenceOf ("\n", false, false));

            // ---- 2b. the same guitar on a mic and a pickup: lined up to the sample (the mic hears it a few ms later -
            //          played together the two thinned each other; lined up, the guitar is full)
            ti = indexOf (number);
            if (ti < 0) return "Stopped - the take is gone.";
            {
                const auto tk = engine.getTakes()[ti];
                int micT = -1, pkT = -1;
                for (int t = 0; t < tk.trackFiles.size() && t < tk.sources.size(); ++t)
                {
                    if (tk.sources[t] == (int) S::AcousticGuitarMic && micT < 0) micT = t;
                    if (tk.sources[t] == (int) S::AcousticGuitarDI && pkT < 0) pkT = t;
                }
                if (micT >= 0 && pkT >= 0 && ! tk.trackFiles[pkT].getSiblingFile ("Before sync").getChildFile (tk.trackFiles[pkT].getFileName()).existsAsFile())
                {
                    double fs = 48000.0;
                    const auto mx = readMono (tk.trackFiles[micT], fs), px = readMono (tk.trackFiles[pkT], fs);
                    const int lag = spasix::micPickupLag (mx, px, fs);
                    if (std::abs (lag) >= (int) (fs * 0.0005))   // half a millisecond or more: worth it
                    {
                        // the later one stays, the earlier one waits for it: usually the mic is later (the air), but a
                        // pickup preamp can be later too - whichever it is
                        const int later = lag > 0 ? pkT : micT, by = std::abs (lag);
                        bool ok = false;
                        onMessageThread ([this, ti, later, by, &ok] { engine.stop(); ok = engine.delayTrack (ti, later, by); });
                        if (ok)
                        {
                            onMessageThread ([this, number] { engine.reloadTake (number); });
                            done.add ("Guitar mic and pickup lined up: the " + juce::String (lag > 0 ? "mic" : "pickup") + " came in "
                                      + juce::String (std::abs (lag) * 1000.0 / fs, 1) + " ms later (fuller guitar)");
                        }
                    }
                }
            }

            // ---- 3 + 4. presets fitted to each recording, and levels
            ti = indexOf (number);
            if (ti < 0) return "Stopped - the take is gone.";
            take = engine.getTakes()[ti];
            const int tracks = juce::jmin ((int) AudioEngine::maxTracks, take.trackFiles.size());
            // a full arrangement: the lead vocal gets the front and the centre, everything else makes room for it
            bool hasLead = false;
            for (int t = 0; t < tracks; ++t) hasLead |= t < take.sources.size() && take.sources[t] == (int) S::Vocal;
            int guitarsSeen = 0, backingSeen = 0, keysSeen = 0;
            bool hasGtrMic = false, hasGtrPickup = false;
            for (int t = 0; t < tracks; ++t)
            {
                const auto src = t < take.sources.size() ? (S) take.sources[t] : S::Generic;
                hasGtrMic |= src == S::AcousticGuitarMic; hasGtrPickup |= src == S::AcousticGuitarDI;
            }
            const bool guitarPair = hasGtrMic && hasGtrPickup;
            for (int t = 0; t < tracks; ++t)
            {
                auto source = t < take.sources.size() ? (S) take.sources[t] : S::Generic;
                const auto name = t < take.trackNames.size() ? take.trackNames[t] : juce::String ("Track ") + juce::String (t + 1);
                if (! progress (0.32f + 0.38f * (float) t / (float) juce::jmax (1, tracks), "Finding the best sound for " + name + "...")) return "Stopped.";
                double fs = 48000.0;
                const auto x = readMono (take.trackFiles[t], fs);
                if (x.empty()) continue;
                juce::String heard;
                if (source == S::Generic)
                {
                    // you didn't say what it is: SpasiX listens and decides
                    const auto g = spasix::guessInstrument (x.data(), (int) x.size(), fs);
                    if (g.active && g.confidence > 0.5f) { source = g.source; heard = " (heard as " + juce::String (spasix::toString (g.source)) + ")"; }
                }
                // where it sits left / right (only when there are more than voice + guitar, and you haven't placed it)
                float pan = 0.0f;
                if (tracks > 2)
                {
                    if (spasix::isGuitar (source))       pan = (guitarsSeen++ % 2 == 0) ? -0.30f : 0.30f;
                    else if (source == S::BackingVocal) pan = (backingSeen++ % 2 == 0) ? 0.40f : -0.40f;
                    else if (source == S::Keys)         pan = (keysSeen++ % 2 == 0) ? 0.25f : -0.25f;
                    else if (source == S::Horns)        pan = 0.20f;
                }
                const bool makeRoom = hasLead && tracks > 2 && source != S::Vocal && source != S::OneMicCombined;
                // a laptop take: your Style's vocal preset, with a laptop clean-up in front of it
                const bool laptop = source == S::PhoneOrLaptopMic && Styles::current() >= 0;
                const auto* preset = presetFor (laptop ? S::Vocal : source, take.bpm);
                // 'guitar first': one guitar on the studio mic AND the pickup - the mic line gets a real mic'd-acoustic sound
                // (wood and air), the pickup line its own; the two are placed left / right below = one wide acoustic guitar
                if (source == S::AcousticGuitarMic && guitarPair)
                {
                    const spasix::Preset* vip = nullptr, * plain = nullptr;
                    for (const auto& p : spasix::presetLibrary())
                    {
                        if (juce::String (p.name) == "VIP Guitar - Real Acoustic") vip = &p;
                        if (juce::String (p.name) == "Real Acoustic Guitar") plain = &p;
                    }
                    // you preferred the depth of the plain one on 'Rebuild Me' (the VIP one sounded too crisp and light): it stays
                    preset = plain != nullptr ? plain : vip != nullptr ? vip : preset;
                }
                auto s = preset != nullptr ? preset->settings : spasix::ChannelSettings();
                // the vocal mic between phrases: it only hears the guitar there - it rests 6 dB down (fast open, slow close)
                if (source == S::Vocal)
                    for (int g = 0; g < tracks; ++g)
                        if (g != t && g < take.sources.size() && spasix::isGuitar ((S) take.sources[g]))
                        {
                            double gfs = fs;
                            const auto gx = readMono (take.trackFiles[g], gfs);
                            const float thr = spasix::micRestThresholdDb (x, gx, fs);
                            if (thr > -150.0f)
                            {
                                spasix::ModuleSettings rest;
                                rest.type = spasix::ModuleType::Gate;
                                rest.label = "Mic rest (AI)";
                                rest.gate.thresholdDb = thr + 3.0f;   // the gate listens to peaks, the threshold was measured as RMS
                                rest.gate.rangeDb = 6.0f; rest.gate.attackMs = 5.0f; rest.gate.holdMs = 600.0f; rest.gate.releaseMs = 1200.0f;
                                rest.gate.hysteresisDb = 3.0f;
                                s.inserts.insert (s.inserts.begin(), rest);
                                done.add ("Mic rest on " + name + ": between phrases the mic only hears the guitar - it rests 6 dB down there");
                            }
                            break;
                        }
                // the 'Depth' presets were tuned by ear on your own sessions (EQ, de-esser, hall): the old per-track fit pulled
                // their presence and air down by up to 9 dB and halved the hall - they keep their sound, and the tone match
                // of the whole mix (4c) adapts them to a new guitar, mic or room instead
                const bool tuned = preset != nullptr && juce::String (preset->name).contains ("Depth");
                const auto fit = tuned ? juce::String() : juce::String (spasix::fitToneToRecording (s, x, fs, laptop ? S::OneMicCombined : source));
                if (! tuned)
                {
                    // natural space: a starting point, not a cathedral
                    s.reverbSend = juce::jmin (s.reverbSend, 0.30f);
                    for (auto& m : s.inserts) if (m.type == spasix::ModuleType::Reverb) m.mix = juce::jmin (m.mix, 0.14f);
                }
                const float rms = activeRmsDb (x, fs);
                const float fader = rms > -90.0f ? juce::jlimit (-12.0f, 12.0f, std::round ((levelTarget (source) - rms) * 2.0f) / 2.0f) : 0.0f;
                const auto presetName = preset != nullptr ? juce::String (preset->name) : juce::String ("Clean");
                onMessageThread ([this, t, s, fader, presetName, pan, makeRoom, laptop]
                {
                    const auto cur = engine.getTrackSettings (t);
                    auto r = spasix::toRack (s);
                    r.faderDb = fader; r.pan = std::abs (cur.pan) > 0.01f ? cur.pan : std::abs (pan) > 0.01f ? pan : r.pan; r.mute = cur.mute;   // yours, the band layout, or the preset's own
                    if (laptop)
                    {
                        // built-in mics: rumble, a boxy middle and a harsh fizz - cleaned before the voice preset
                        spasix::ModuleSettings eq;
                        eq.type = spasix::ModuleType::EQ;
                        eq.bands[0].on = true; eq.bands[0].kind = spasix::EqBand::LowCut;  eq.bands[0].freq = 110.0f;
                        eq.bands[1].on = true; eq.bands[1].kind = spasix::EqBand::Peak;    eq.bands[1].freq = 420.0f; eq.bands[1].gainDb = -3.5f; eq.bands[1].q = 1.0f;
                        eq.bands[2].on = true; eq.bands[2].kind = spasix::EqBand::Peak;    eq.bands[2].freq = 7500.0f; eq.bands[2].gainDb = -2.0f; eq.bands[2].q = 1.2f;
                        eq.label = "Laptop clean-up";
                        r.inserts.insert (r.inserts.begin(), eq);
                    }
                    if (makeRoom)
                    {
                        // a gentle dip where the voice's words live, so the instruments support the vocal instead of covering it
                        spasix::ModuleSettings eq;
                        eq.type = spasix::ModuleType::EQ;
                        eq.bands[0].on = true; eq.bands[0].kind = spasix::EqBand::Peak; eq.bands[0].freq = 2800.0f; eq.bands[0].gainDb = -2.5f; eq.bands[0].q = 0.9f;
                        eq.label = "Room for the vocal";
                        r.inserts.push_back (eq);
                    }
                    r.chainName = presetName.toStdString();
                    engine.setTrackSettings (t, r);
                });
                done.add (name + heard + ": " + presetName + (fit.isNotEmpty() ? " (fitted: " + fit + ")" : juce::String())
                          + (makeRoom ? ", room made for the vocal" : juce::String())
                          + (std::abs (pan) > 0.01f ? juce::String (pan < 0 ? ", placed left" : ", placed right") : juce::String())
                          + ", level " + (fader >= 0 ? "+" : "") + juce::String (fader, 1) + " dB");
            }
        }

        // ---- 4a. the vocal ride: an engineer's hand on the lead vocal fader (unless you drew your own)
        {
            juce::StringArray rode;
            onMessageThread ([this, number, &rode]
            {
                const int i = indexOf (number);
                if (i < 0 || i != engine.getSelectedTake()) return;
                const auto& tk = engine.getTakes().getReference (i);
                for (int t = 0; t < tk.sources.size() && t < tk.trackFiles.size(); ++t)
                    if ((spasix::SourceType) tk.sources[t] == spasix::SourceType::Vocal && ! engine.hasAutomation (t, AutoParam::Volume))
                    {
                        const auto msg = Automation::rideVocal (engine, t, 5.0f);   // live sessions: you move closer / further - up to 5 dB
                        lastRideTrack = t;
                        if (msg.startsWith ("Vocal ride")) rode.add (t < tk.trackNames.size() ? tk.trackNames[t] : juce::String ("vocal"));
                    }
            });
            if (! rode.isEmpty()) done.add ("Vocal ride on " + rode.joinIntoString (", ") + ": quiet phrases up, loud ones down (up to 5 dB) - see Mix > Automation");
        }

        // ---- 4b. a band (3 parts or more): groups and one shared room - unless you set your own already
        ti = indexOf (number);
        if (ti >= 0 && engine.getTakes()[ti].trackFiles.size() >= 3)
        {
            bool yours = engine.getRoomSettings().on;
            for (int g = 0; g < spasix::numGroups; ++g)
            {
                const auto gs = engine.getGroupSettings (g);
                yours |= gs.glue > 0.0f || gs.mute || gs.solo || std::abs (gs.faderDb) > 0.01f;
            }
            if (! yours)
            {
                if (! progress (0.70f, "Grouping your band: vocals, guitars, drums... and one shared room")) return "Stopped.";
                juce::String what;
                onMessageThread ([this, number, &what] { const int i = indexOf (number); if (i >= 0) what = engine.organiseSession (i); });
                if (what.isNotEmpty()) done.add ("Grouped like a console: " + what.upToFirstOccurrenceOf ("\n", false, false) + " - glue on each group, one shared room for the band");
            }
            // the mix engineer's fixes: parts that fight, rumble, mud, harshness, placement (levels were set above)
            if (! progress (0.71f, "Mix check: parts fighting for the same frequencies, rumble, placement...")) return "Stopped.";
            const auto fixes = MixAssistant::analyse (engine, indexOf (number));
            int applied = 0;
            onMessageThread ([this, &fixes, &applied]
            {
                for (auto& f : fixes)
                    if (f.apply && f.kind != MixAssistant::Kind::Level && f.kind != MixAssistant::Kind::Group) { f.apply (engine); ++applied; }
            });
            if (applied > 0) done.add ("Mix check: " + juce::String (applied) + (applied == 1 ? " fix" : " fixes") + " (EQ room between parts, rumble, placement) - see 'AI mix EQ' on the tracks");
        }

        // ---- 4c. tone match: the whole mix measured against released songs - adapts to any guitar, mic, voice or room
        if (! progress (0.715f, "Tone match: your mix against released songs...")) return "Stopped.";
        {
            const auto note = toneMatch (indexOf (number));
            if (note.isNotEmpty()) done.add (note);
        }

        // ---- 4d. the balance of a record: your voice a set distance above the music (measured on the finished parts)
        if (! progress (0.718f, "Balance: your voice on top of the music...")) return "Stopped.";
        {
            const auto note = balanceVoice (indexOf (number), 4.5f);
            if (note.isNotEmpty()) done.add (note);
        }

        // ---- 4e. the song leveler: quiet sections up, loud ones down over seconds (up to 6 dB) - written as volume
        //          automation on the tracks, so you see it and can change it (Mix > Automation)
        if (! progress (0.719f, "Song leveler: even levels from start to end...")) return "Stopped.";
        {
            const int li = indexOf (number);
            const auto mix = engine.renderMix (li);
            if (mix.getNumSamples() > (int) (engine.getSampleRate() * 8.0))
            {
                std::vector<float> mono ((size_t) mix.getNumSamples());
                for (int i = 0; i < mix.getNumSamples(); ++i) mono[(size_t) i] = 0.5f * (mix.getSample (0, i) + mix.getSample (mix.getNumChannels() > 1 ? 1 : 0, i));
                const auto curve = spasix::songLevelerCurve (mono, engine.getSampleRate(), 6.0f, 0.7f);
                float lo = 0, hi = 0; for (auto& c : curve) { lo = juce::jmin (lo, c.second); hi = juce::jmax (hi, c.second); }
                if (! curve.empty() && (hi - lo) > 1.0f)
                {
                    const auto tk = engine.getTakes()[li];
                    const int n = juce::jmin ((int) AudioEngine::maxTracks, tk.trackFiles.size());
                    int applied = 0;
                    onMessageThread ([this, n, curve, &applied]
                    {
                        for (int t = 0; t < n; ++t)
                        {
                            const auto before = engine.getAutomation (t, AutoParam::Volume);
                            const bool vocalRide = ! before.empty() && before.size() > 4 && t == lastRideTrack;
                            if (! before.empty() && ! vocalRide) continue;   // your own automation (or the leveler from before) stays
                            std::vector<AutoPoint> pts;
                            for (auto& [time, gain] : curve)
                                pts.push_back ({ time, juce::jlimit (-40.0f, 12.0f, automationAt (before, time, 0.0f) + gain) });
                            engine.setAutomation (t, AutoParam::Volume, pts);
                            ++applied;
                        }
                        engine.setAutomationOn (true);
                    });
                    if (applied > 0)
                        done.add ("Song leveler: quiet parts up to " + juce::String (hi, 1) + " dB, loud parts down to " + juce::String (lo, 1)
                                  + " dB - even from start to end (Mix > Automation)");
                }
            }
        }

        // ---- 5. master
        if (! progress (0.72f, "Mastering: loudness, tone, glue, width...")) return "Stopped.";
        ti = indexOf (number);
        {
            const auto mix = engine.renderMix (ti);
            if (mix.getNumSamples() > 0)
            {
                std::vector<std::string> why;
                const auto target = engine.getMasterSettings().target;
                auto m = spasix::suggestMaster (mix.getReadPointer (0), mix.getReadPointer (mix.getNumChannels() > 1 ? 1 : 0), mix.getNumSamples(),
                                                engine.getSampleRate(), target, why);
                m.customLufs = engine.getMasterSettings().customLufs;
                // your song style decides the flavour of the finish; the AI's measurements stay underneath
                const int style = Styles::current();
                if (style >= 0) Styles::applyTemplate (m, Styles::styles[style].master);
                if (style >= 0 && Styles::styles[style].master == Styles::studioSoulMaster)
                    m.bandWidth = { 0.75f, 1.0f, 1.2f };   // tight, centred lows; open, wide highs
                onMessageThread ([this, m] { engine.setMasterSettings (m); engine.setMasterPreview (true); });
                done.add (Styles::current() >= 0 ? "Mastered in your style: " + juce::String (Styles::styles[Styles::current()].name)
                                                 + " (" + Styles::masterTemplates[Styles::styles[Styles::current()].master].name + ")"
                                                 : "Mastered for " + juce::String (spasix::toString (target)));
            }
        }

        // ---- 6. keep it as a version
        onMessageThread ([this, number]
        {
            const int i = indexOf (number);
            if (i >= 0) engine.saveVersion (i, "AI Producer: " + engine.describeCurrentSound(), true);
        });

        // ---- 7. export
        if (exportToo)
        {
            if (! progress (0.80f, "Exporting the finished song and the dry version...")) return "Stopped.";
            ti = indexOf (number);
            AudioEngine::ExportOptions o;
            o.what = AudioEngine::ExportOptions::What::Master;
            o.wav = true; o.mp3 = true;
            auto res = engine.exportTake (ti, o, [&] (float p, const juce::String& w) { return progress (0.80f + 0.12f * p, w); });
            if (! res.ok) return res.message.isNotEmpty() ? res.message : juce::String ("Stopped.");
            juce::ignoreUnused (recorded);   // the AI exports the finished song only (Exports > Mastered); your dry recordings stay in the song
            const auto dest = saveTo.isDirectory() ? saveTo : ExportPlace::mode() == ExportPlace::Folder ? ExportPlace::folder() : juce::File();
            const auto copied = ExportPlace::copyTo (res.files, dest);
            juce::String files;
            for (auto& f : res.files) files << "   " << f.getFileName() << "\n";
            done.add ("Exported (" + juce::String (res.master.lufsAfter, 1) + " LUFS):\n" + files.trimEnd());
            if (copied.isNotEmpty()) done.add (copied);
        }
        progress (1.0f, "Done.");

        juce::String report = "YOUR SONG IS PRODUCED\n\n";
        for (auto& d : done) report << "- " << d << "\n";
        report << "\nPress Play to hear it. Everything is undoable: your dry recordings never change, and the Pool keeps every version.";
        return report;
    }

public:
    static constexpr const char* toneMatchLabel = "AI tone match";

    /** Measures the mix (before the master) against released songs and puts the same gentle EQ at the end of every track,
        which is the same as one EQ on the mix (an engineer's mix-bus EQ). Re-running replaces it. Returns what it did. */
    juce::String toneMatch (int ti)
    {
        if (ti < 0) return {};
        const auto take = engine.getTakes()[ti];
        const int tracks = juce::jmin ((int) AudioEngine::maxTracks, take.trackFiles.size());
        // the old match comes out first, so it is measured from scratch
        onMessageThread ([this, tracks]
        {
            for (int t = 0; t < tracks; ++t)
            {
                auto r = engine.getTrackSettings (t);
                const auto n = r.inserts.size();
                r.inserts.erase (std::remove_if (r.inserts.begin(), r.inserts.end(),
                                                 [] (const spasix::ModuleSettings& m) { return m.label == toneMatchLabel; }), r.inserts.end());
                if (r.inserts.size() != n) engine.setTrackSettings (t, r);
            }
        });
        const auto mix = engine.renderMix (ti);
        if (mix.getNumSamples() < (int) (engine.getSampleRate() * 4.0)) return {};
        std::vector<float> mono ((size_t) mix.getNumSamples());
        const float* l = mix.getReadPointer (0);
        const float* r = mix.getReadPointer (mix.getNumChannels() > 1 ? 1 : 0);
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = 0.5f * (l[i] + r[i]);
        // a voice + guitar (or one mic) is measured as an acoustic song; anything with a band as a pop / soul production
        bool band = false;
        for (int t = 0; t < tracks; ++t)
        {
            const auto src = t < take.sources.size() ? (S) take.sources[t] : S::Generic;
            band |= src == S::Drums || src == S::Bass || src == S::Keys || src == S::Horns || src == S::ElectricGuitarDI || src == S::ElectricGuitarMic;
        }
        const auto rep = spasix::analyseTonal (spasix::averageSpectrum (mono.data(), (int) mono.size(), engine.getSampleRate()),
                                               band ? spasix::TonalStyle::SoulRnB : spasix::TonalStyle::Acoustic);
        auto lim = [] (float d) { return juce::jlimit (-8.0f, 8.0f, -d); };
        spasix::ModuleSettings m;
        m.type = spasix::ModuleType::EQ;
        m.label = toneMatchLabel;
        // the body comes back too (acoustic records have it, from the guitar and the chest: Take 2 measured 19 dB short);
        // presence and air are only trimmed a little - the shine of a record stays
        const float low = juce::jlimit (-6.0f, 6.0f, lim (rep.deviationDb[0]) * 0.5f);
        const float lowMid = juce::jlimit (-4.0f, 4.0f, lim (rep.deviationDb[1]) * 0.7f);
        const float pres = juce::jlimit (-2.5f, 4.0f, lim (rep.deviationDb[3]) * 0.9f), air = juce::jlimit (-2.5f, 4.0f, lim (rep.deviationDb[4]) * 0.9f);
        m.bands[0] = { true, spasix::EqBand::LowShelf, 120.0f, low, 0.7f, 1 };
        m.bands[1] = { true, spasix::EqBand::Peak, 250.0f, lowMid, 0.7f, 1 };
        m.bands[2] = { true, spasix::EqBand::Peak, 3500.0f, pres, 0.6f, 1 };
        m.bands[3] = { true, spasix::EqBand::HighShelf, 8000.0f, air, 0.7f, 1 };
        if (std::abs (low) < 0.5f && std::abs (lowMid) < 0.5f && std::abs (pres) < 0.5f && std::abs (air) < 0.5f)
            return "Tone match: your mix already sits like a released " + juce::String (band ? "production" : "acoustic song");
        onMessageThread ([this, tracks, m]
        {
            for (int t = 0; t < tracks; ++t)
            {
                auto rs = engine.getTrackSettings (t);
                rs.inserts.push_back (m);
                engine.setTrackSettings (t, rs);
            }
        });
        auto f = [] (float v) { return (v >= 0 ? "+" : "") + juce::String (v, 1) + " dB"; };
        return "Tone match against released " + juce::String (band ? "productions" : "acoustic songs") + ": lows " + f (low) + ", body " + f (lowMid)
             + ", presence " + f (pres) + ", air " + f (air) + " ('" + toneMatchLabel + "' on every track)";
    }

    /** How loud a part is while it plays: the average of its louder half (0.4 s blocks) - pauses and bleed don't count. */
    static float playLevelDb (const juce::AudioBuffer<float>& b, double fs)
    {
        const int w = juce::jmax (1, (int) (fs * 0.4)), n = b.getNumSamples(), chs = b.getNumChannels();
        std::vector<double> p;
        for (int s0 = 0; s0 + w <= n; s0 += w)
        {
            double e = 0;
            for (int c = 0; c < chs; ++c) { const float* x = b.getReadPointer (c); for (int i = 0; i < w; ++i) e += (double) x[s0 + i] * x[s0 + i]; }
            p.push_back (e / w);
        }
        if (p.empty()) return -100.0f;
        std::sort (p.begin(), p.end());
        double sum = 0; int k = 0;
        for (size_t i = p.size() / 2; i < p.size(); ++i) { sum += p[i]; ++k; }
        return (float) (10.0 * std::log10 (sum / juce::jmax (1, k) + 1e-12));
    }

    /** One lead vocal over the music: the music's faders move so the voice sits `aboveDb` over it, like on a record. */
    juce::String balanceVoice (int ti, float aboveDb)
    {
        if (ti < 0) return {};
        const auto take = engine.getTakes()[ti];
        const int tracks = juce::jmin ((int) AudioEngine::maxTracks, take.trackFiles.size());
        int lead = -1, leads = 0;
        juce::Array<int> music;
        for (int t = 0; t < tracks; ++t)
        {
            if (engine.getTrackSettings (t).mute) continue;
            const auto src = t < take.sources.size() ? (S) take.sources[t] : S::Generic;
            if (src == S::Vocal) { lead = t; ++leads; }
            else if (src != S::BackingVocal) music.add (t);
        }
        if (leads != 1 || music.isEmpty()) return {};
        const double fs = engine.getSampleRate();
        const auto voice = engine.renderMix (ti, {}, nullptr, false, lead, true);
        juce::AudioBuffer<float> rest;
        for (int t : music)
        {
            const auto b = engine.renderMix (ti, {}, nullptr, false, t, true);
            if (b.getNumSamples() == 0) continue;
            if (rest.getNumSamples() == 0) { rest.makeCopyOf (b); continue; }
            for (int c = 0; c < juce::jmin (rest.getNumChannels(), b.getNumChannels()); ++c)
                rest.addFrom (c, 0, b, c, 0, juce::jmin (rest.getNumSamples(), b.getNumSamples()));
        }
        if (voice.getNumSamples() == 0 || rest.getNumSamples() == 0) return {};
        const float above = playLevelDb (voice, fs) - playLevelDb (rest, fs);
        const float move = juce::jlimit (-8.0f, 8.0f, std::round ((above - aboveDb) * 2.0f) / 2.0f);
        if (std::abs (move) < 0.5f) return "Balance: your voice already sits " + juce::String (above, 1) + " dB over the music";
        onMessageThread ([this, music, move]
        {
            for (int t : music)
            {
                auto r = engine.getTrackSettings (t);
                r.faderDb = juce::jlimit (-24.0f, 12.0f, r.faderDb + move);
                engine.setTrackSettings (t, r);
            }
        });
        return "Balance: your voice " + juce::String (aboveDb, 1) + " dB over the music (it was " + juce::String (above, 1) + " dB) - music "
             + (move >= 0 ? "+" : "") + juce::String (move, 1) + " dB";
    }

private:
    AudioEngine& engine;
    int lastRideTrack = -1;   // the lead vocal the ride was just written on (the leveler adds to it)
    BusyOverlay& overlay;
    bool busy = false;
};
