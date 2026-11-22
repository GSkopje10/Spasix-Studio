#include "PresetLibrary.h"

#include "spasix/SongPolish.h"

namespace PresetLibrary
{
    static std::vector<Entry>& store()
    {
        static std::vector<Entry> entries;
        return entries;
    }

    static bool loaded = false;

    juce::File folder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("SpasiX Studio").getChildFile ("Presets").getChildFile ("Cubase");
    }

    void reload()
    {
        auto& entries = store();
        entries.clear();
        auto files = folder().findChildFiles (juce::File::findFiles, false, "*.trackpreset");
        files.sort();
        for (auto& f : files)
        {
            const auto chain = spasix::importCubaseTrackPreset (f.loadFileAsString().toStdString(),
                                                                f.getFileNameWithoutExtension().toStdString());
            if (! chain.error.empty()) continue;
            Entry e;
            e.name = f.getFileNameWithoutExtension();
            e.isEffect = chain.isEffect;
            e.group = chain.isEffect ? "Effects" : "Cubase";
            e.settings = chain.toChannelSettings();
            e.description = juce::String ((int) chain.modules.size()) + " effects";
            entries.push_back (e);
        }
        loaded = true;
    }

    const std::vector<Entry>& imported()
    {
        if (! loaded) reload();
        return store();
    }

    juce::String importFiles (const juce::Array<juce::File>& files)
    {
        folder().createDirectory();
        int ok = 0;
        juce::StringArray problems, approximated;
        for (auto& f : files)
        {
            if (f.hasFileExtension ("vstpreset"))
            {
                problems.add (f.getFileName() + ": a single plug-in preset - in Cubase, right-click the track > Save Track Preset, then import that.");
                continue;
            }
            const auto chain = spasix::importCubaseTrackPreset (f.loadFileAsString().toStdString(), f.getFileNameWithoutExtension().toStdString());
            if (! chain.error.empty()) { problems.add (f.getFileName() + ": " + juce::String (chain.error)); continue; }
            f.copyFileTo (folder().getChildFile (f.getFileName()));
            ++ok;
            for (auto& a : chain.approximated) approximated.addIfNotAlreadyThere (juce::String (a));
            for (auto& sk : chain.skipped) problems.addIfNotAlreadyThere ("Not recreated yet: " + juce::String (sk));
        }
        reload();
        juce::String msg;
        msg << ok << " preset" << (ok == 1 ? "" : "s") << " imported.";
        if (! approximated.isEmpty()) msg << "\n\nRecreated closely with SpasiX effects: " << approximated.joinIntoString (", ") << ".";
        if (! problems.isEmpty()) msg << "\n\n" << problems.joinIntoString ("\n");
        return msg;
    }

    juce::Array<juce::File> cubaseFolders()
    {
        juce::Array<juce::File> dirs;
        const auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);   // ...\AppData\Roaming
        const auto docs = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        for (auto d : { appData.getChildFile ("Steinberg").getChildFile ("Track Presets"),
                        appData.getChildFile ("Steinberg"),
                        docs.getChildFile ("Steinberg"),
                        docs.getChildFile ("Cubase Projects"),
                        juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads") })
            if (d.isDirectory()) dirs.addIfNotAlreadyThere (d);
        return dirs;
    }

    juce::Array<juce::File> findCubasePresets()
    {
        juce::Array<juce::File> found;
        for (auto& d : cubaseFolders())
            for (auto& f : d.findChildFiles (juce::File::findFiles, true, "*.trackpreset"))
                if (! f.isAChildOf (folder())) found.addIfNotAlreadyThere (f);
        return found;
    }

    bool acceptsImportedChains (spasix::SourceType s)
    {
        // Cubase track presets are vocal chains: offered for voices only, never on the guitar
        return s == spasix::SourceType::Vocal || s == spasix::SourceType::OneMicCombined || s == spasix::SourceType::PhoneOrLaptopMic;
    }

    std::vector<Entry> forSource (spasix::SourceType source)
    {
        std::vector<Entry> out;
        for (auto* p : spasix::presetsFor (source))
            out.push_back ({ juce::String (p->name), p->family.empty() ? "SpasiX" : juce::String (p->family), juce::String (p->description), p->settings, false });
        if (acceptsImportedChains (source))
            for (auto& e : imported()) out.push_back (e);
        return out;
    }

    const std::vector<Entry>& vipEffects()
    {
        using namespace spasix;
        static const std::vector<Entry> fx = []
        {
            auto kind = [] (ModuleType t) -> juce::String
            {
                switch (t)
                {
                    case ModuleType::Reverb: return "Reverb"; case ModuleType::Delay: return "Echo"; case ModuleType::Compressor: return "Compressor";
                    case ModuleType::PitchCorrect: return "Tuning"; case ModuleType::Saturation: return "Warmth"; case ModuleType::DynamicEQ: return "Dynamic EQ";
                    case ModuleType::Doubler: return "Doubler"; case ModuleType::Chorus: return "Chorus"; case ModuleType::Widener: return "Widener";
                    case ModuleType::Exciter: return "Air"; case ModuleType::DeEsser: return "De-esser"; case ModuleType::EQ: return "EQ";
                    default: return "Effect";
                }
            };
            std::vector<Entry> v;
            juce::StringArray seen;
            for (const auto& p : presetLibrary())
            {
                const juce::String name (p.name);
                if (! name.startsWith ("VIP ")) continue;
                const auto rack = toRack (p.settings).inserts;   // with the preset's own reverb and echo (they live on its sends)
                const auto shortName = name.fromFirstOccurrenceOf ("VIP ", false, false);
                for (const auto& m : rack)
                {
                    // only the effects that give the sound its character - not the technical clean-up stages
                    const auto lbl = juce::String (m.label).toLowerCase();
                    const bool character = m.type == ModuleType::Reverb || m.type == ModuleType::Delay || m.type == ModuleType::PitchCorrect
                                        || m.type == ModuleType::Saturation || m.type == ModuleType::Doubler || m.type == ModuleType::Chorus
                                        || m.type == ModuleType::Widener || m.type == ModuleType::Exciter
                                        || (m.type == ModuleType::Compressor && (lbl.contains ("parallel") || lbl.contains ("lift") || m.mix < 0.99f));
                    if (! character) continue;
                    const auto title = shortName + "  -  " + (m.label.empty() ? kind (m.type) : juce::String (m.label));
                    if (seen.contains (title)) continue;
                    seen.add (title);
                    ChannelSettings s;
                    s.inserts = { m };
                    v.push_back ({ title, "VIP effects - from your presets", "From " + name + ", exactly as tuned there.", s, true });
                }
            }
            return v;
        }();
        return fx;
    }

    const std::vector<Entry>& effects()
    {
        using namespace spasix;
        static const std::vector<Entry> fx = []
        {
            std::vector<Entry> v;
            auto add = [&v] (const char* name, const char* desc, ModuleSettings m)
            {
                m.label = name;
                ChannelSettings s;
                s.hpfOn = false;
                s.inserts = { m };
                v.push_back ({ name, "Effects", desc, s, true });
            };
            ModuleSettings m;
            m = {}; m.type = ModuleType::Reverb; m.reverb.roomSize = 0.72f; m.reverb.damping = 0.6f; m.reverb.preDelayMs = 50; m.mix = 0.14f;
            add ("Vocal Plate", "Smooth plate reverb with pre-delay - the classic vocal sound.", m);
            m = {}; m.type = ModuleType::Reverb; m.reverb.roomSize = 0.92f; m.reverb.damping = 0.65f; m.reverb.preDelayMs = 70; m.mix = 0.16f;
            add ("Deep Hall", "Big, dark concert hall for depth and ballads.", m);
            m = {}; m.type = ModuleType::Reverb; m.reverb.roomSize = 0.45f; m.reverb.damping = 0.5f; m.reverb.preDelayMs = 15; m.mix = 0.12f;
            add ("Studio Room", "Short natural room: real, close, alive.", m);
            m = {}; m.type = ModuleType::Delay; m.delayBeats = 1.0f; m.feedback = 0.28f; m.mix = 0.12f; m.lowCutHz = 300; m.highCutHz = 5000;
            add ("Quarter Delay", "Echo in time with the song, filtered so it stays behind the voice.", m);
            m = {}; m.type = ModuleType::Delay; m.delayMs = 110; m.feedback = 0.1f; m.mix = 0.12f; m.pingPong = false;
            add ("Slapback", "Short single echo - vintage, rock'n'roll.", m);
            m = {}; m.type = ModuleType::Compressor; m.comp = { -22.0f, 3.0f, 6.0f, 10.0f, 120.0f, 4.0f };
            add ("Vocal Compressor", "Keeps every word at the same level.", m);
            m = {}; m.type = ModuleType::Compressor; m.comp = { -16.0f, 1.8f, 6.0f, 30.0f, 200.0f, 1.5f };
            add ("Gentle Glue", "Slow, soft compression that holds a mix together.", m);
            m = {}; m.type = ModuleType::DeEsser; m.deEss = { 6800.0f, -31.0f, 7.0f };
            add ("De-esser", "Softens sharp S and T sounds.", m);
            m = {}; m.type = ModuleType::DeEsser; m.deEss = { 3200.0f, -29.0f, 5.0f };
            add ("Belt Tamer", "Only softens the edge of loud, high notes.", m);
            m = {}; m.type = ModuleType::Saturation; m.drive = 0.3f; m.mix = 0.5f;
            add ("Tape Warmth", "Analogue tape colour - warmer and denser.", m);
            m = {}; m.type = ModuleType::EQ;
            m.bands[0] = { true, EqBand::LowShelf, 140.0f, 2.0f, 0.7f }; m.bands[1] = { true, EqBand::Peak, 320.0f, -2.5f, 1.5f };
            add ("Depth EQ", "More chest and body, less boxiness.", m);
            m = {}; m.type = ModuleType::EQ;
            m.bands[0] = { true, EqBand::Peak, 3200.0f, 2.0f, 1.0f }; m.bands[1] = { true, EqBand::HighShelf, 11000.0f, 3.0f, 0.7f };
            add ("Presence & Air", "Clearer words and an open top.", m);
            m = {}; m.type = ModuleType::EQ; m.bands[0] = { true, EqBand::LowCut, 90.0f, 0.0f, 0.7f };
            add ("Low Cut", "Removes rumble and handling noise.", m);
            m = {}; m.type = ModuleType::Exciter; m.drive = 0.2f; m.freqHz = 3200.0f;
            add ("Air Exciter", "Adds sparkle to dull recordings.", m);
            m = {}; m.type = ModuleType::Doubler; m.mix = 0.3f;
            add ("Doubler", "Wide, double-tracked sound.", m);
            m = {}; m.type = ModuleType::Chorus; m.rateHz = 0.8f; m.depthMs = 3.0f; m.mix = 0.35f;
            add ("Chorus", "Shimmering width - great on guitar.", m);
            m = {}; m.type = ModuleType::Filter; m.filterKind = 2; m.freqHz = 1500.0f; m.resonance = 1.2f;
            add ("Telephone", "Old radio / phone effect for an intro.", m);
            // ---- modern sounds
            m = {}; m.type = ModuleType::PitchCorrect; m.tuneAmount = 0.5f; m.tuneSpeed = 0.7f;
            add ("Gentle Tuning", "Settles held notes that are a little off - runs, slides and vibrato stay yours.", m);
            m = {}; m.type = ModuleType::PitchCorrect; m.tuneAmount = 1.0f; m.tuneSpeed = 0.0f;
            add ("Hard Tune (robotic)", "The modern pop / hip-hop autotune effect: notes snap instantly.", m);
            m = {}; m.type = ModuleType::Delay; m.delayBeats = 0.75f; m.delayMs = 420; m.feedback = 0.35f; m.mix = 0.18f; m.lowCutHz = 400; m.highCutHz = 4000; m.pingPong = true;
            add ("Ping-Pong Echo", "Dotted echo bouncing left and right, filtered so it stays behind the voice.", m);
            m = {}; m.type = ModuleType::Delay; m.delayMs = 600; m.feedback = 0.5f; m.mix = 0.22f; m.lowCutHz = 500; m.highCutHz = 3500; m.pingPong = true;
            add ("Big Throw Echo", "Long echo tail for the end of a line - the modern ballad sound.", m);
            m = {}; m.type = ModuleType::Reverb; m.reverb.roomSize = 0.97f; m.reverb.damping = 0.4f; m.reverb.preDelayMs = 90; m.mix = 0.22f;
            add ("Cathedral Shine", "Huge, bright space for the big moments.", m);
            m = {}; m.type = ModuleType::Widener; m.width = 1.6f;
            add ("Stereo Widener", "Wider stereo picture (great on guitars, pads and backing vocals).", m);
            m = {}; m.type = ModuleType::Phaser; m.rateHz = 0.35f; m.feedback = 0.4f;
            add ("Phaser", "Slow swirling movement - 70s soul, guitars and keys.", m);
            m = {}; m.type = ModuleType::Flanger; m.rateHz = 0.25f; m.depthMs = 2.5f; m.baseDelayMs = 2.0f; m.feedback = 0.5f;
            add ("Flanger", "Jet-plane whoosh for guitars and transitions.", m);
            m = {}; m.type = ModuleType::Drive; m.drive = 0.35f; m.freqHz = 7000.0f; m.mix = 0.6f;
            add ("Drive", "Warm to gritty distortion - rock vocals, electric guitar, bass.", m);
            m = {}; m.type = ModuleType::Drive; m.drive = 0.15f; m.freqHz = 9000.0f; m.mix = 0.35f;
            add ("Vocal Grit", "A touch of edge and excitement on a lead vocal (parallel).", m);
            m = {}; m.type = ModuleType::Gate; m.gate.thresholdDb = -48.0f; m.gate.rangeDb = 15.0f;
            add ("Noise Gate", "Silences the hiss and room between your phrases.", m);
            m = {}; m.type = ModuleType::Limiter; m.ceilingDb = -1.0f;
            add ("Limiter", "Catches every peak - nothing goes over.", m);
            m = {}; m.type = ModuleType::Compressor; m.comp = { -35.0f, 8.0f, 6.0f, 2.0f, 100.0f, 10.0f }; m.mix = 0.35f;
            add ("Parallel Punch", "New York compression: dense and loud, keeps the natural dynamics.", m);
            m = {}; m.type = ModuleType::EQ; m.label = "SpasiX Pro EQ";
            m.bands[0] = { true, EqBand::LowCut, 70.0f, 0.0f, 0.707f, 2 };
            add ("SpasiX Pro EQ", "8-band EQ you can SEE: the live sound, the other tracks behind it and where they fight - drag the points, or let the AI make room.", m);
            m = {}; m.type = ModuleType::Multiband; m.label = "SpasiX Multiband";
            add ("Multiband Compressor", "Three compressors in one: tames a boomy low end, a harsh middle or sharp highs - each on its own, the rest untouched.", m);
            return v;
        }();
        return fx;
    }

    std::vector<Entry> browser (bool forSong, spasix::SourceType source)
    {
        using namespace spasix;
        const bool guitar = source == SourceType::AcousticGuitarMic || source == SourceType::AcousticGuitarDI;
        const bool voice  = source == SourceType::Vocal || source == SourceType::OneMicCombined;
        auto fits = [&] (SourceType s)
        {
            if (forSong) return s == SourceType::Vocal || s == SourceType::OneMicCombined || s == SourceType::AcousticGuitarMic || s == SourceType::AcousticGuitarDI;
            if (guitar) return s == SourceType::AcousticGuitarMic || s == SourceType::AcousticGuitarDI;
            if (voice)  return s == source;   // a vocal track gets vocal presets only; one mic gets one-mic presets only
            if (source == SourceType::PhoneOrLaptopMic || source == SourceType::Generic)   // a laptop take: voice (+ guitar) on one track
                return s == source || s == SourceType::Vocal || s == SourceType::OneMicCombined;
            return s == source;
        };
        auto familyOf = [] (SourceType s) -> juce::String
        {
            switch (s)
            {
                case SourceType::Vocal:             return "Vocal";
                case SourceType::OneMicCombined:    return "Voice + guitar (one mic)";
                case SourceType::AcousticGuitarMic: return "Acoustic guitar (mic)";
                case SourceType::AcousticGuitarDI:  return "Acoustic guitar (pickup / DI)";
                case SourceType::BackingVocal:      return "Backing vocals";
                case SourceType::ElectricGuitarDI:  return "Electric guitar (DI)";
                case SourceType::ElectricGuitarMic: return "Electric guitar (amp mic)";
                case SourceType::Bass:              return "Bass";
                case SourceType::Drums:             return "Drums / percussion";
                case SourceType::Keys:              return "Keys / piano / synth";
                case SourceType::Horns:             return "Sax / horns";
                case SourceType::PhoneOrLaptopMic:
                case SourceType::Generic:
                default:                            return "SpasiX";
            }
        };
        // the track's own kind first, then its neighbour (mic <-> pickup, vocal <-> one mic)
        auto rank = [&] (SourceType s) { return s == source ? 0 : 1; };

        std::vector<std::pair<int, Entry>> mineList, spasixList, signature, vip;
        std::vector<Entry> song, cubase;
        for (auto& p : presetLibrary())
        {
            if (! fits (p.source)) continue;
            const bool mine = ! p.family.empty();
            const bool sig = juce::String (p.name).startsWith ("Signature");
            Entry e { juce::String (p.name), sig ? juce::String ("Your signature") : mine ? juce::String (p.family) : familyOf (p.source), juce::String (p.description), p.settings, false };
            if (e.name.startsWith ("VIP ")) { e.group = "VIP - built from your own recordings"; vip.push_back ({ rank (p.source), e }); continue; }
            (sig ? signature : mine ? mineList : spasixList).push_back ({ rank (p.source), e });
        }
        auto sorted = [] (std::vector<std::pair<int, Entry>>& v)
        {
            std::stable_sort (v.begin(), v.end(), [] (auto& a, auto& b) { return a.first < b.first; });
            std::vector<Entry> o;
            for (auto& x : v) o.push_back (x.second);
            return o;
        };
        auto spasix = sorted (spasixList);
        juce::StringArray order;   // keep each family together, in the order it first appears
        for (auto& e : spasix) order.addIfNotAlreadyThere (e.group);
        std::stable_sort (spasix.begin(), spasix.end(), [&] (const Entry& x, const Entry& y) { return order.indexOf (x.group) < order.indexOf (y.group); });
        if (forSong)
            for (auto& sp : songPolishPresets())
            {
                ChannelSettings s;
                s.hpfOn = false;
                s.inserts = buildSongChain (sp.settings);
                song.push_back ({ juce::String (sp.name), "For the whole song", juce::String (sp.description), s, false });
            }
        if (forSong || acceptsImportedChains (source)) for (auto& e : imported()) cubase.push_back (e);

        std::vector<Entry> out;
        for (auto& e : sorted (vip)) out.push_back (e);   // the presets made from your dry takes come first
        if (! forSong) out.insert (out.end(), vipEffects().begin(), vipEffects().end());   // then their single effects
        for (auto& e : sorted (signature)) out.push_back (e);
        for (auto& e : sorted (mineList)) out.push_back (e);
        for (auto* v : { &song, &spasix, &cubase }) out.insert (out.end(), v->begin(), v->end());
        out.insert (out.end(), effects().begin(), effects().end());
        return out;
    }
}
