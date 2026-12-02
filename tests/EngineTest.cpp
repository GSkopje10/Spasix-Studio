// Headless test of the audio engine: records, layers a part over a take, plays it back - no sound card needed.
#include <JuceHeader.h>
#include "AudioEngine.h"
#include "spasix/Sync.h"

#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(c) do { if (! (c)) { std::printf ("  FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

namespace
{
    constexpr double fs = 48000.0;
    constexpr int block = 512;

    /** Level of one frequency in a buffer (dB, Goertzel). */
    double toneDb (const float* x, int n, double hz)
    {
        const double w = 2.0 * juce::MathConstants<double>::pi * hz / fs, c = 2.0 * std::cos (w);
        double s1 = 0, s2 = 0;
        for (int i = 0; i < n; ++i) { const double s0 = x[i] + c * s1 - s2; s2 = s1; s1 = s0; }
        const double p = s1 * s1 + s2 * s2 - c * s1 * s2;
        return 10.0 * std::log10 (p / ((double) n * (double) n / 4.0) + 1e-20);
    }

    /** Runs the engine for `seconds`, feeding a sine on each input (0 Hz = silence); returns the left output. */
    std::vector<float> run (AudioEngine& e, double seconds, std::vector<double> hz)
    {
        const int inputs = (int) hz.size();
        std::vector<std::vector<float>> in ((size_t) inputs, std::vector<float> (block));
        std::vector<float> L (block), R (block), out;
        long long n = 0;
        const long long total = (long long) (seconds * fs);
        while (n < total)
        {
            for (int c = 0; c < inputs; ++c)
                for (int i = 0; i < block; ++i)
                    in[(size_t) c][(size_t) i] = hz[(size_t) c] > 0 ? 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz[(size_t) c] * (double) (n + i) / fs) : 0.0f;
            std::vector<const float*> ip; for (auto& v : in) ip.push_back (v.data());
            float* op[2] = { L.data(), R.data() };
            e.testProcess (ip.data(), inputs, op, 2, block);
            out.insert (out.end(), L.begin(), L.end());
            n += block;
            juce::Thread::sleep (0);
        }
        return out;
    }

    void pumpMessages() { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); }
}

int main()
{
    if (const char* scan = std::getenv ("SPASIX_SCAN"))   // dev tool: scan real recordings with the recording log
    {
        juce::ScopedJuceInitialiser_GUI init;
        juce::StringArray paths; paths.addTokens (scan, "|", "");
        juce::Array<juce::File> files; juce::StringArray names;
        for (auto& p : paths) { files.add (juce::File (p)); names.add (juce::File (p).getFileNameWithoutExtension()); }
        auto out = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix-scan/Song/Take");
        out.createDirectory();
        RecordingLog log; log.start (48000.0, "scan", 0);
        std::printf ("%s\n", log.finish (out, files, names, 0).toRawUTF8());
        std::printf ("%s\n", out.getChildFile ("Recording log.txt").loadFileAsString().toRawUTF8());
        return 0;
    }

    juce::ScopedJuceInitialiser_GUI juce;
    const juce::String song = "SpasiX Engine Test";
    {
        AudioEngine e;
        e.setSongName (song);
        e.getSongFolder().deleteRecursively();
        e.setSongName (song);
        e.testPrepare (fs, block, 3);

        spasix::SessionSetup s = spasix::SessionSetup::defaultsFor (spasix::RecordingMode::SplitRig);
        s.tracks.resize (2);
        s.tracks[0].name = "Lead Vocal"; s.tracks[0].inputChannel = 0; s.tracks[0].source = spasix::SourceType::Vocal;
        s.tracks[1].name = "Guitar";     s.tracks[1].inputChannel = 1; s.tracks[1].source = spasix::SourceType::AcousticGuitarDI;
        s.bpm = 0;
        e.setSession (s);
        e.setMonitoring (false);

        std::printf ("[1] record a take: vocal 440 Hz, guitar 220 Hz\n");
        CHECK (e.startRecording());
        run (e, 2.0, { 440.0, 220.0, 0.0 });
        e.stop();
        pumpMessages();
        CHECK (e.getTakes().size() == 1);
        CHECK (e.getTakes()[0].trackFiles.size() == 2);
        CHECK (e.getLoadedTrackCount() == 2);

        std::printf ("[2] add a bass part (110 Hz on input 3) to that take while it plays\n");
        auto bassSession = e.getSession();
        spasix::TrackSetup bass; bass.name = "Bass"; bass.inputChannel = 2; bass.source = spasix::SourceType::Bass;
        bassSession.tracks = { bass };
        e.setSession (bassSession, true);
        e.setLayerMode (true);
        CHECK (e.startRecording());
        CHECK (e.isLayering());
        auto heard = run (e, 2.0, { 0.0, 0.0, 110.0 });
        e.stop();
        pumpMessages();
        const int n = (int) heard.size();
        const double v = toneDb (heard.data() + n / 4, n / 2, 440.0), g = toneDb (heard.data() + n / 4, n / 2, 220.0);
        std::printf ("    while layering you hear the take: vocal %.1f dB, guitar %.1f dB\n", v, g);
        CHECK (v > -40.0 && g > -40.0);
        CHECK (e.getTakes().size() == 1);
        const auto& t = e.getTakes()[0];
        CHECK (t.trackFiles.size() == 3);
        CHECK (t.trackFiles.size() == 3 && t.trackFiles[2].getFileName() == "Bass.wav");
        CHECK (t.sources.size() == 3 && t.sources[2] == (int) spasix::SourceType::Bass);
        CHECK (e.getLoadedTrackCount() == 3);

        std::printf ("[3] play the take: all three parts come out\n");
        e.setLayerMode (false);
        e.startPlayback();
        auto play = run (e, 1.5, { 0.0, 0.0, 0.0 });
        e.stop();
        const int m = (int) play.size();
        const double pv = toneDb (play.data() + m / 4, m / 2, 440.0), pg = toneDb (play.data() + m / 4, m / 2, 220.0), pb = toneDb (play.data() + m / 4, m / 2, 110.0);
        std::printf ("    playback: vocal %.1f dB, guitar %.1f dB, bass %.1f dB\n", pv, pg, pb);
        CHECK (pv > -40.0 && pg > -40.0 && pb > -40.0);

        std::printf ("[4] a second layer gets its own file name\n");
        e.setLayerMode (true);
        CHECK (e.startRecording());
        run (e, 1.0, { 0.0, 0.0, 165.0 });
        e.stop();
        pumpMessages();
        CHECK (e.getTakes()[0].trackFiles.size() == 4);
        CHECK (e.getTakes()[0].trackFiles.size() == 4 && e.getTakes()[0].trackFiles[3].getFileName() == "Bass 2.wav");

        std::printf ("[5] the order survives a rescan from disk\n");
        e.scanTakesOnDisk();
        CHECK (e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 4);
        if (e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 4)
        {
            CHECK (e.getTakes()[0].trackFiles[0].getFileName() == "Lead Vocal.wav");
            CHECK (e.getTakes()[0].trackFiles[2].getFileName() == "Bass.wav");
        }
        std::printf ("[6] punch in: a part started at the playhead (1.0 s) stays in sync\n");
        {
            auto ks = e.getSession();
            spasix::TrackSetup keys; keys.name = "Keys"; keys.inputChannel = 2; keys.source = spasix::SourceType::Keys;
            ks.tracks = { keys };
            e.setSession (ks, true);
            e.selectTake (0);   // the rescan above cleared the selection
            e.setLayerMode (true);
            e.setPunchFromPlayhead (true);
            e.setPositionSec (1.0);
            CHECK (e.startRecording());
            run (e, 0.6, { 0.0, 0.0, 330.0 });
            e.stop();
            pumpMessages();
            const auto& tk = e.getTakes()[0];
            CHECK (tk.trackFiles.size() == 5);
            if (tk.trackFiles.size() == 5)
            {
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (tk.trackFiles[4]) };
                CHECK (rd != nullptr);
                if (rd != nullptr)
                {
                    juce::AudioBuffer<float> b (1, (int) rd->lengthInSamples);
                    rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, false);
                    const float before = b.getMagnitude (0, 0, (int) (0.95 * fs));
                    const float after = b.getMagnitude (0, (int) (1.05 * fs), (int) (0.3 * fs));
                    std::printf ("    file %.2f s long; before 1 s: %.4f, after: %.3f\n", (double) rd->lengthInSamples / fs, before, after);
                    CHECK (before < 0.001f && after > 0.2f);
                }
            }
            e.setPunchFromPlayhead (false);
        }

        std::printf ("[7] a 2-bar count-in at 120 bpm lasts 4 seconds before recording starts\n");
        {
            auto cs = e.getSession();
            cs.bpm = 120.0; cs.beatsPerBar = 4;
            e.setSession (cs, true);
            e.setLayerMode (false);
            e.setCountIn (true);
            e.setCountInBars (2);
            CHECK (e.startRecording());
            run (e, 3.9, { 0.0, 0.0, 0.0 });
            CHECK (e.getState() == AudioEngine::State::CountIn);
            run (e, 0.3, { 0.0, 0.0, 0.0 });
            CHECK (e.getState() == AudioEngine::State::Recording);
            e.stop();
            pumpMessages();
        }
        std::printf ("[8] a SpasiX instrument (piano, played on the keyboard) records as a track\n");
        {
            auto is = e.getSession();
            spasix::TrackSetup piano; piano.name = "Grand Piano"; piano.inputChannel = AudioEngine::instrumentInput; piano.source = spasix::SourceType::Keys;
            is.tracks = { piano };
            is.bpm = 0;
            e.setSession (is, true);
            e.setLayerMode (true);
            e.selectTake (0);
            e.setCountIn (false);
            e.setInstrumentActive (true);
            e.setInstrumentPatch (spasix::InstrumentPatch::GrandPiano);
            CHECK (e.startRecording());
            run (e, 0.2, { 0.0, 0.0, 0.0 });
            e.getKeyboardState().noteOn (1, 60, 0.9f);
            auto heard = run (e, 0.6, { 0.0, 0.0, 0.0 });
            e.getKeyboardState().noteOff (1, 60, 0.0f);
            e.stop();
            pumpMessages();
            float pk = 0; for (auto x : heard) pk = std::max (pk, std::abs (x));
            const auto& tk = e.getTakes()[0];
            CHECK (tk.trackFiles.size() == 6);
            if (tk.trackFiles.size() == 6)
            {
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (tk.trackFiles[5]) };
                if (rd != nullptr)
                {
                    juce::AudioBuffer<float> b (1, (int) rd->lengthInSamples);
                    rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, false);
                    const double c4 = toneDb (b.getReadPointer (0) + (int) (0.3 * fs), (int) (0.3 * fs), 261.63);
                    std::printf ("    heard while playing: peak %.2f; recorded track %s, middle C at %.1f dB\n", pk, tk.trackFiles[5].getFileName().toRawUTF8(), c4);
                    CHECK (c4 > -40.0);
                }
                CHECK (tk.sources[5] == (int) spasix::SourceType::Keys);
            }
            CHECK (pk > 0.05f);
            e.setInstrumentActive (false);
        }
        std::printf ("[9] 'Detect my instruments' listens to every input (sound on input 1 only)\n");
        {
            e.startInputScan (3.0);
            run (e, 3.2, { 440.0, 0.0, 0.0 });
            for (int i = 0; i < 40 && ! e.isInputScanReady(); ++i) pumpMessages();
            const auto res = e.getInputScan();
            CHECK (e.isInputScanReady());
            CHECK (res.size() == 3);
            if (res.size() == 3)
            {
                for (auto& [ch, g] : res) std::printf ("    input %d: %s %s\n", ch + 1, g.active ? "sound -" : "nothing", g.active ? spasix::toString (g.source) : "");
                CHECK (res[0].second.active && ! res[1].second.active && ! res[2].second.active);
            }
        }
        std::printf ("[10] live timing: plucks 30 ms late, then 40 ms early, at 120 bpm with the click\n");
        for (double lateMs : { 30.0, -40.0 })
        {
            auto ts = e.getSession();
            spasix::TrackSetup g; g.name = "Guitar"; g.inputChannel = 0; g.source = spasix::SourceType::AcousticGuitarDI;
            ts.tracks = { g }; ts.bpm = 120.0; ts.beatsPerBar = 4;
            e.setSession (ts, true);
            e.setLayerMode (false);
            e.setCountIn (false);
            e.setClick (true);
            CHECK (e.startRecording());
            const double beat = 0.5;
            std::vector<float> in (block), L (block), R (block);
            for (long long n = 0; n < (long long) (fs * 6.0); n += block)
            {
                for (int i = 0; i < block; ++i)
                {
                    const double t = (double) (n + i) / fs - lateMs * 0.001;
                    const double into = std::fmod (t + 10.0 * beat, beat);
                    in[(size_t) i] = into < 0.15 ? (float) (0.5 * std::exp (-into * 30.0) * std::sin (2 * 3.14159 * 196.0 * into)) : 0.0f;
                }
                const float* ip[1] = { in.data() };
                float* op[2] = { L.data(), R.data() };
                e.testProcess (ip, 1, op, 2, block);
            }
            const float ms = e.getTimingOffsetMs();
            std::printf ("    played %+.0f ms -> SpasiX shows %+.1f ms after %d notes\n", lateMs, ms, e.getTimingHits());
            CHECK (e.getTimingHits() >= 8);
            CHECK (std::abs (ms - (float) lateMs) < 8.0f);
            e.stop();
            pumpMessages();
            e.setClick (false);
        }
        std::printf ("[11] move a part of one track: the bass from 0.5-1.0 s moved 0.8 s later\n");
        {
            juce::AudioBuffer<float> b (1, (int) (fs * 2.0));
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, i >= (int) (fs * 0.5) && i < (int) (fs * 1.0) ? 0.5f : 0.0f);
            TimelineEdit m; m.type = TimelineEdit::Move; m.start = 0.5; m.end = 1.0; m.track = 2; m.shift = 0.8;
            auto other = b;
            AudioEngine::applyEdits (b, fs, { m }, 2);
            AudioEngine::applyEdits (other, fs, { m }, 0);   // another track: untouched
            const float oldPlace = b.getMagnitude (0, (int) (fs * 0.55), (int) (fs * 0.4)), newPlace = b.getMagnitude (0, (int) (fs * 1.35), (int) (fs * 0.4));
            std::printf ("    old place %.2f, new place %.2f, other track %.2f\n", oldPlace, newPlace, other.getMagnitude (0, (int) (fs * 0.55), (int) (fs * 0.4)));
            CHECK (oldPlace < 0.01f && newPlace > 0.45f && other.getMagnitude (0, (int) (fs * 0.55), (int) (fs * 0.4)) > 0.45f);
        }
        std::printf ("[12] clean-up of a vocal + guitar take (cuts, guitar out of the vocal mic) keeps every file\n");
        {
            const auto msg = e.repairTake (0, 0.5f, [] (float, const juce::String&) { return true; });
            std::printf ("    %s\n", msg.replace ("\n", "\n    ").toRawUTF8());
            CHECK (msg.contains ("originals are kept"));
            for (auto& f : e.getTakes()[0].trackFiles) CHECK (f.existsAsFile() && f.getSize() > 1000);
            CHECK (e.hasOriginalsBackup (0));
        }
        std::printf ("[13] delete a part of a track, then play: the song plays on, nothing gets stuck\n");
        {
            e.selectTake (0);
            pumpMessages();
            TimelineEdit del; del.type = TimelineEdit::Silence; del.start = 0.5; del.end = 1.2; del.track = 0;
            e.addEdit (del);
            pumpMessages();
            e.setPositionSec (0.0);
            e.startPlayback();
            const auto out = run (e, 1.5, { 0.0, 0.0, 0.0 });
            pumpMessages();
            const double pos = e.getPositionSec();
            std::printf ("    state %d, position after 1.5 s of audio: %.2f s\n", (int) e.getState(), pos);
            CHECK (pos > 1.0);
            e.stop();
            pumpMessages();
            CHECK (e.getState() == AudioEngine::State::Stopped);
            e.undoEdit();
        }
        std::printf ("[14] a VST3 plugin (test gain, set to silence) on a track: plugin sound changes the export, SpasiX sound doesn't\n");
        {
            const auto vst = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".vst3").getChildFile ("Test Gain.vst3");
            if (! vst.exists()) std::printf ("    (skipped - no test plugin installed)\n");
            else
            {
                juce::OwnedArray<juce::PluginDescription> found;
                for (int f = 0; f < e.getPluginFormats().getNumFormats(); ++f)
                    e.getPluginFormats().getFormat (f)->findAllTypesForFile (found, vst.getFullPathName());
                CHECK (found.size() == 1);
                if (found.size() == 1)
                {
                    e.selectTake (0);
                    pumpMessages();
                    auto peakOf = [&] { auto m = e.renderMix (0, {}, nullptr, false, 0, true); return m.getMagnitude (0, m.getNumSamples()); };   // the vocal alone
                    const float before = peakOf();
                    CHECK (e.addPlugin (0, *found[0]).isEmpty());
                    auto* p = e.getPlugin (0, 0);
                    CHECK (p != nullptr);
                    if (p != nullptr && ! p->getParameters().isEmpty()) p->getParameters()[0]->setValueNotifyingHost (0.0f);   // gain 0 = silence
                    if (p != nullptr) std::printf ("    plugin: %s, %d params, in %d out %d, param0 %.2f\n", p->getName().toRawUTF8(), p->getParameters().size(),
                                                   p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), p->getParameters().isEmpty() ? -1.0f : p->getParameters()[0]->getValue());
                    if (p != nullptr)
                    {
                        // straight through the plugin: 0.5 in, what comes out?
                        p->prepareToPlay (fs, 512);
                        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
                        for (int k = 0; k < 4; ++k) { for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) b.setSample (c, i, 0.5f); p->processBlock (b, m); }
                        std::printf ("    direct: 0.5 in -> %.3f out (param0 %.2f)\n", b.getMagnitude (0, 0, 512), p->getParameters()[0]->getValue());
                    }
                    e.setPluginSound (false);
                    const float spasixSound = peakOf();
                    e.setPluginSound (true);
                    const float pluginSound = peakOf();
                    std::printf ("    peak before %.3f, SpasiX sound %.3f, plugin sound (vocal through the plugin at 0) %.3f\n", before, spasixSound, pluginSound);
                    CHECK (std::abs (spasixSound - before) < 0.01f);
                    CHECK (pluginSound < before * 0.95f);
                    // the plugin and its setting are saved with the song and come back
                    e.saveMix();
                    e.removePlugin (0, 0);
                    CHECK (e.getNumPlugins (0) == 0);
                    {
                        const auto mj = juce::JSON::parse (e.getSongFolder().getChildFile ("mix.json"));
                        std::printf ("    saved plugins: %s\n", juce::JSON::toString (mj["plugins"], true).substring (0, 300).toRawUTF8());
                    }
                    e.loadMix();
                    CHECK (e.getNumPlugins (0) == 1);
                    if (auto* p2 = e.getPlugin (0, 0)) CHECK (p2->getParameters()[0]->getValue() < 0.01f);
                    CHECK (e.isPluginSound());
                    e.removePlugin (0, 0);
                    e.setPluginSound (false);
                }
            }
        }
        e.getSongFolder().deleteRecursively();
    }
    {
        std::printf ("[15] a whole band: import 6 parts, organise into groups, one shared room\n");
        AudioEngine e;
        e.setSongName ("SpasiX Group Test");
        e.getSongFolder().deleteRecursively();
        e.setSongName ("SpasiX Group Test");
        e.testPrepare (fs, block, 2);
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix band parts");
        dir.deleteRecursively(); dir.createDirectory();
        const std::vector<std::pair<juce::String, double>> parts { { "Drums", 60 }, { "Bass", 55 }, { "Keys", 262 }, { "Lead Vocal", 330 }, { "Backing Vocal", 415 }, { "Guitar", 196 } };
        juce::Array<juce::File> files; juce::StringArray roles;
        for (auto& [name, hz] : parts)
        {
            auto f = dir.getChildFile (name + ".wav");
            juce::AudioBuffer<float> b (1, (int) (fs * 3));
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.25f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * hz * i / fs));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), fs, 1, 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            w.reset();
            files.add (f); roles.add (name);
        }
        CHECK (e.importAudioAsTake (files, roles).isEmpty());
        pumpMessages();
        const int take = e.getSelectedTake();
        CHECK (take >= 0);
        if (take >= 0)
        {
            const auto& t = e.getTakes().getReference (take);
            std::printf ("    tracks in studio order: %s\n", t.trackNames.joinIntoString (", ").toRawUTF8());
            CHECK (t.trackFiles.size() == 6);
            CHECK (t.trackNames[0] == "Lead Vocal" && t.trackNames[1] == "Backing Vocal" && t.trackNames[5] == "Drums");
            CHECK (e.groupOfTrack (take, 1) == (int) spasix::Group::BackingVocals);
            CHECK (e.groupOfTrack (take, 4) == (int) spasix::Group::Bass);
            const auto msg = e.organiseSession (take);
            std::printf ("    %s\n", msg.replace ("\n", "\n    ").toRawUTF8());
            CHECK (e.getRoomSettings().on);
            CHECK (e.getGroupSettings ((int) spasix::Group::Drums).glue > 0.3f);
            CHECK (e.getTrackSettings (4).roomSend == 0.0f);   // bass stays dry
            auto energy = [] (const juce::AudioBuffer<float>& b, int from, int to)
            {
                double s2 = 0; to = juce::jmin (to, b.getNumSamples());
                for (int i = from; i < to; ++i) s2 += (double) b.getSample (0, i) * b.getSample (0, i);
                return s2;
            };
            // the shared room rings on after the band stops
            const auto withRoom = e.renderMix (take, nullptr);
            auto r = e.getRoomSettings(); r.on = false; e.setRoomSettings (r);
            const auto noRoom = e.renderMix (take, nullptr);
            const int end = (int) (fs * 3);
            const double tailRoom = energy (withRoom, end + 2400, end + (int) fs), tailDry = energy (noRoom, end + 2400, end + (int) fs);
            std::printf ("    tail after the band stops: room %.4f, no room %.6f\n", tailRoom, tailDry);
            CHECK (tailRoom > tailDry * 10.0 + 1e-6);
            // muting the drums group takes the 60 Hz kit out; the vocal stays
            const int n = (int) fs;
            const double drumsOn = toneDb (noRoom.getReadPointer (0) + (int) fs, n, 60.0);
            auto gs = e.getGroupSettings ((int) spasix::Group::Drums); gs.mute = true; e.setGroupSettings ((int) spasix::Group::Drums, gs);
            const auto noDrums = e.renderMix (take, nullptr);
            const double drumsOff = toneDb (noDrums.getReadPointer (0) + (int) fs, n, 60.0);
            const double vocalOn = toneDb (noRoom.getReadPointer (0) + (int) fs, n, 330.0), vocalStill = toneDb (noDrums.getReadPointer (0) + (int) fs, n, 330.0);
            std::printf ("    drums 60 Hz: %.1f dB -> muted group %.1f dB; vocal 330 Hz %.1f -> %.1f dB\n", drumsOn, drumsOff, vocalOn, vocalStill);
            CHECK (drumsOff < drumsOn - 30.0);
            CHECK (std::abs (vocalOn - vocalStill) < 0.5);
            // a group fader moves the whole section by exactly that much (no glue)
            gs.mute = false; gs.glue = 0; gs.faderDb = -6.0f; e.setGroupSettings ((int) spasix::Group::Drums, gs);
            const auto drumsDown = e.renderMix (take, nullptr);
            const double drums6 = toneDb (drumsDown.getReadPointer (0) + (int) fs, n, 60.0);
            std::printf ("    drums group at -6 dB: %.1f dB (was %.1f)\n", drums6, drumsOn);
            CHECK (std::abs ((drumsOn - drums6) - 6.0) < 1.5);
            // the dry export never has groups or the room
            const auto raw = e.renderMix (take, nullptr, nullptr, true);
            CHECK (std::abs (toneDb (raw.getReadPointer (0) + (int) fs, n, 60.0) - toneDb (raw.getReadPointer (0) + (int) fs, n, 330.0)) < 3.0);
            // saved with the song, back after loading
            e.saveMix();
            e.setGroupSettings ((int) spasix::Group::Drums, {});
            e.loadMix();
            CHECK (std::abs (e.getGroupSettings ((int) spasix::Group::Drums).faderDb + 6.0f) < 0.01f);
            CHECK (! e.getRoomSettings().on);
            // live playback goes through the groups too
            e.startPlayback();
            const auto live = run (e, 1.0, { 0.0, 0.0 });
            e.stop();
            double liveE = 0; for (float v : live) liveE += (double) v * v;
            std::printf ("    live playback energy %.2f, vocals group peak %.3f\n", liveE, e.getGroupPeak ((int) spasix::Group::Vocals));
            CHECK (liveE > 1.0);

            std::printf ("[16] pro effects in the chain: 8-band EQ + multiband on the bass, the analyser sees it live\n");
            {
                auto cs = e.getTrackSettings (4);   // the bass
                cs = spasix::toRack (cs);
                spasix::ModuleSettings eq; eq.type = spasix::ModuleType::EQ;
                eq.bands[0] = { true, spasix::EqBand::LowCut, 30.0f, 0.0f, 0.707f, 4 };
                eq.bands[6] = { true, spasix::EqBand::Notch, 55.0f, 0.0f, 2.0f, 1 };   // takes the bass note out
                spasix::ModuleSettings mb; mb.type = spasix::ModuleType::Multiband;
                cs.inserts = { eq, mb };
                e.setTrackSettings (4, cs);
                const auto withNotch = e.renderMix (take, nullptr);
                bool finite = true; for (int i = 0; i < withNotch.getNumSamples(); i += 7) finite &= std::isfinite (withNotch.getSample (0, i));
                const double bassNow = toneDb (withNotch.getReadPointer (0) + (int) fs, (int) fs, 55.0);
                const double bassBefore = toneDb (drumsDown.getReadPointer (0) + (int) fs, (int) fs, 55.0);
                std::printf ("    bass 55 Hz: %.1f dB -> notched %.1f dB, output finite: %s\n", bassBefore, bassNow, finite ? "yes" : "NO");
                CHECK (finite);
                CHECK (bassNow < bassBefore - 20.0);
                e.setAnalyserTrack (4);
                e.startPlayback();
                run (e, 0.5, { 0.0, 0.0 });
                std::vector<float> pre, post;
                e.copyAnalyser (false, pre, 4096);
                e.copyAnalyser (true, post, 4096);
                e.stop();
                const auto sp = spasix::spectrumOf (pre.data(), (int) pre.size(), fs), sq = spasix::spectrumOf (post.data(), (int) post.size(), fs);
                std::printf ("    analyser at 55 Hz: before the effects %.1f dB, after %.1f dB\n", sp.at (55.0f), sq.at (55.0f));
                CHECK (sp.at (55.0f) > sq.at (55.0f) + 15.0f);
                const auto spec = e.trackSpectrum (take, 4);
                CHECK (spec.at (55.0f) > spec.at (2000.0f) + 30.0f);   // the bass file lives low
            }

            std::printf ("[17] automation: the vocal fades out at 1.0-1.5 s - in the export, live, saved with the take\n");
            {
                // back to a plain bass (no notch) so nothing else changes
                e.setTrackSettings (4, spasix::ChannelSettings());
                e.setAutomation (0, AutoParam::Volume, { { 1.0, 0.0f }, { 1.5, -40.0f } });
                const auto mix = e.renderMix (take, nullptr);
                const double early = toneDb (mix.getReadPointer (0) + (int) (0.2 * fs), (int) (0.6 * fs), 330.0);
                const double late = toneDb (mix.getReadPointer (0) + (int) (1.8 * fs), (int) (0.8 * fs), 330.0);
                const double guitarLate = toneDb (mix.getReadPointer (0) + (int) (1.8 * fs), (int) (0.8 * fs), 196.0);
                std::printf ("    vocal 330 Hz: %.1f dB before, %.1f dB after the fade; guitar stays %.1f dB\n", early, late, guitarLate);
                CHECK (late < early - 40.0);
                CHECK (guitarLate > -40.0);
                // switched off: the vocal is back
                e.setAutomationOn (false);
                const auto off = e.renderMix (take, nullptr);
                CHECK (toneDb (off.getReadPointer (0) + (int) (1.8 * fs), (int) (0.8 * fs), 330.0) > early - 2.0);
                e.setAutomationOn (true);
                // the dry export never moves
                const auto raw = e.renderMix (take, nullptr, nullptr, true);
                CHECK (toneDb (raw.getReadPointer (0) + (int) (1.8 * fs), (int) (0.8 * fs), 330.0) > -40.0);
                // saved with the take: a fresh look at the take folder has it
                CHECK (e.getTakes()[take].folder.getChildFile ("automation.json").existsAsFile());
                const int number = e.getTakes()[take].number;
                e.deselectTake();
                for (int i = 0; i < e.getTakes().size(); ++i) if (e.getTakes()[i].number == number) e.selectTake (i);
                CHECK (e.getAutomation (0, AutoParam::Volume).size() == 2);
                // live playback follows it too
                e.setPositionSec (0.0);
                e.startPlayback();
                const auto live = run (e, 2.5, { 0.0, 0.0 });
                e.stop();
                const double liveEarly = toneDb (live.data() + (int) (0.2 * fs), (int) (0.6 * fs), 330.0);
                const double liveLate = toneDb (live.data() + (int) (1.7 * fs), (int) (0.7 * fs), 330.0);
                std::printf ("    live: vocal %.1f dB before, %.1f dB after\n", liveEarly, liveLate);
                CHECK (liveLate < liveEarly - 30.0);
                // a cut of the whole song moves the points with the music; undo puts them back
                e.setAutomation (0, AutoParam::Volume, { { 2.0, -10.0f } });
                TimelineEdit cut; cut.type = TimelineEdit::Cut; cut.start = 0.5; cut.end = 1.0; cut.track = -1;
                e.addEdit (cut);
                auto moved = e.getAutomation (0, AutoParam::Volume);
                bool at15 = false; for (auto& p : moved) at15 |= std::abs (p.t - 1.5) < 1e-6 && std::abs (p.v + 10.0f) < 1e-4f;
                std::printf ("    after cutting 0.5-1.0 s the point at 2.0 s is at 1.5 s: %s\n", at15 ? "yes" : "NO");
                CHECK (at15);
                e.undoEdit();
                const auto back = e.getAutomation (0, AutoParam::Volume);
                CHECK (back.size() == 1 && std::abs (back[0].t - 2.0) < 1e-6);
                e.setAutomation (0, AutoParam::Volume, {});
            }
        }
        e.getSongFolder().deleteRecursively();
        dir.deleteRecursively();
    }
    // 18. recording log: cuts, pops and holes are found and written with their exact times
    {
        std::printf ("18. recording log\n");
        const double fs = 48000.0;
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix-reclog-test");
        dir.deleteRecursively(); dir.getChildFile ("Song").getChildFile ("Take 1").createDirectory();
        auto take = dir.getChildFile ("Song").getChildFile ("Take 1");
        juce::Array<juce::File> files;
        for (int t = 0; t < 2; ++t)
        {
            juce::AudioBuffer<float> b (1, (int) (fs * 12));
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.2f * (float) std::sin (2 * M_PI * (220 + 110 * t) * i / fs));
            const int pop = (int) (fs * 5.0);   // a computer pop: the same instant on both inputs
            b.setSample (0, pop, 0.95f); b.setSample (0, pop + 1, -0.9f);
            const int hole = (int) (fs * 8.0);  // 20 ms of exact silence in the middle of the sound
            b.clear (0, hole, (int) (fs * 0.02));
            auto f = take.getChildFile (t == 0 ? "Lead Vocal.wav" : "Guitar.wav");
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), fs, 1, 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            w.reset();
            files.add (f);
        }
        RecordingLog log;
        log.start (fs, "test device", 0);
        log.push (RecordingLog::Kind::InputLost, (long long) (fs * 3.25));
        log.push (RecordingLog::Kind::InputClip, (long long) (fs * 6.5), 0);
        log.poll (2, (long long) (fs * 9.0));   // the driver reports 2 skips
        const auto summary = log.finish (take, files, { "Lead Vocal", "Guitar" }, 0);
        const auto text = take.getChildFile ("Recording log.txt").loadFileAsString();
        std::printf ("    summary: %s\n", summary.toRawUTF8());
        CHECK (text.contains ("0:03.250  CUT: the studio was busy"));
        CHECK (text.contains ("0:05.000  pop on every input at once"));
        CHECK (text.contains ("0:08.000  hole"));
        CHECK (text.contains ("0:06.500  input overloaded (clipping) [Lead Vocal]"));
        CHECK (text.contains ("0:09.000  CUT: the audio driver skipped (2x)"));
        CHECK (summary.contains ("cut") && summary.contains ("pop"));
        // a clean recording: no message
        RecordingLog clean; clean.start (fs, "test", 0);
        juce::Array<juce::File> none;
        CHECK (clean.finish (take, none, {}, 0).isEmpty());
        dir.deleteRecursively();
    }
    // 19. automatic sync: a layered part recorded 30 ms late is lined up, its original kept
    {
        std::printf ("19. automatic sync of a late part\n");
        AudioEngine e;
        const double fs = 48000.0;
        auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix-sync-test");
        dir.deleteRecursively(); dir.createDirectory();
        juce::Random rnd (3);
        auto write = [&] (const juce::String& name, int lateSamples, double hz)
        {
            const int n = (int) (fs * 12);
            juce::AudioBuffer<float> b (1, n); b.clear();
            for (double t = fs * 0.5; t < n - fs; t += fs * 0.3125)   // 8ths at 96 bpm
            {
                const int h = (int) t + lateSamples;
                for (int i = 0; i < (int) (fs * 0.2) && h + i < n; ++i)
                    b.addSample (0, h + i, (float) (0.3 * std::exp (-i / (fs * 0.07)) * std::sin (2 * M_PI * hz * i / fs)));
            }
            auto f = dir.getChildFile (name);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), fs, 1, 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, n);
            return f;
        };
        const auto guitar = write ("Guitar.wav", 0, 196.0);
        const auto part = write ("Bass.wav", (int) (fs * 0.030), 82.0);
        const auto note = e.lineUp ({ part }, { guitar }, {}, 0.0, 0);
        std::printf ("    %s\n", note.toRawUTF8());
        CHECK (note.contains ("30 ms late") || note.contains ("29 ms late") || note.contains ("31 ms late"));
        CHECK (note.contains ("learning"));
        CHECK (dir.getChildFile ("Before sync").getChildFile ("Bass.wav").existsAsFile());
        // measured again: now in time
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        auto readAll = [&] (const juce::File& f) { std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f)); std::vector<float> x ((size_t) r->lengthInSamples); juce::AudioBuffer<float> b (1, (int) r->lengthInSamples); r->read (&b, 0, b.getNumSamples(), 0, true, false); std::copy (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples(), x.begin()); return x; };
        const auto a2 = readAll (part), g2 = readAll (guitar);
        const auto again = spasix::findLateness (a2.data(), (int) a2.size(), g2.data(), (int) g2.size(), fs);
        std::printf ("    after: %.1f ms\n", again.lagMs);
        CHECK (std::abs (again.lagMs) < 2.0);
        CHECK (std::abs (e.getLearnedSyncMs() - 15.0f) < 2.0f);   // half of it after one take
        dir.deleteRecursively();
    }
    // 20. nothing is lost: delete a track, Undo; delete the take, Undo
    {
        std::printf ("20. delete and undo\n");
        AudioEngine e;
        e.setSongName ("SpasiX Undo Test");
        auto song = e.getSongFolder();
        song.deleteRecursively();
        auto take = song.getChildFile ("Take 1");
        take.createDirectory();
        for (auto name : { "Lead Vocal", "Guitar" })
        {
            juce::AudioBuffer<float> b (1, 48000 * 2);
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, 0.1f * (float) std::sin (i * 0.05));
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (take.getChildFile (juce::String (name) + ".wav")), 48000.0, 1, 24, {}, 0));
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        e.scanTakesOnDisk();
        CHECK (e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 2);
        e.selectTake (0);
        e.deleteTrack (0, 1);
        CHECK (e.getTakes()[0].trackFiles.size() == 1);
        CHECK (e.trashFolder().getNumberOfChildFiles (juce::File::findFiles, "*.wav") == 1);   // kept, not deleted
        CHECK (e.undoLast());
        CHECK (e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 2);
        e.deleteTake (0);
        CHECK (e.getTakes().isEmpty());
        CHECK (e.undoLast());
        CHECK (e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 2);
        std::printf ("    track and take deleted and brought back: %s\n", e.getTakes().size() == 1 && e.getTakes()[0].trackFiles.size() == 2 ? "yes" : "no");
        // 21. the report for Claude: one zip with the report, the tracks (lossless) and the logs
        std::printf ("21. report for Claude\n");
        take.getChildFile ("Timing log.txt").replaceWithText ("test timing\n");
        e.setTrackNotes (0, 0, "fingerpicked, capo 3, warm and close");
        e.scanTakesOnDisk();
        CHECK (e.getTakes()[0].notes.size() >= 1 && e.getTakes()[0].notes[0] == "fingerpicked, capo 3, warm and close");   // saved with the take
        juce::String info;
        const auto zip = e.writeClaudePack (0, info);
        CHECK (zip.existsAsFile());
        juce::ZipFile z (zip);
        CHECK (z.getIndexOfFileName ("Report.txt") >= 0);
        CHECK (z.getIndexOfFileName ("Timing log.txt") >= 0);
        {
            std::unique_ptr<juce::InputStream> rs (z.createStreamForEntry (z.getIndexOfFileName ("Report.txt")));
            CHECK (rs != nullptr && rs->readEntireStreamAsString().contains ("capo 3"));   // the notes reach Claude
        }
        int flacs = 0;
        for (int k = 0; k < z.getNumEntries(); ++k) if (z.getEntry (k)->filename.endsWith (".flac")) ++flacs;
        CHECK (flacs == 2);
        std::printf ("    %s, %d entries, %d tracks\n", info.toRawUTF8(), z.getNumEntries(), flacs);
        zip.deleteFile();
        song.deleteRecursively();
    }
    std::printf (failures == 0 ? "ENGINE TEST PASSED\n" : "ENGINE TEST: %d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
