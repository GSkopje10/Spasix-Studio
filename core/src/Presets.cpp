#include "spasix/ChannelStrip.h"


namespace spasix
{

namespace
{
    struct Builder
    {
        ChannelSettings s;

        Builder& hpf (float hz)                                  { s.hpfOn = true; s.hpfHz = hz; return *this; }
        Builder& eq (float low, float mud, float presence, float air) { s.lowDb = low; s.mudDb = mud; s.presenceDb = presence; s.airDb = air; return *this; }
        Builder& freqs (float lowHz, float mudHz, float presHz, float airHz) { s.lowHz = lowHz; s.mudHz = mudHz; s.presenceHz = presHz; s.airHz = airHz; return *this; }
        Builder& comp (float thr, float ratio, float att, float rel, float makeup) { s.compOn = true; s.comp = { thr, ratio, 6.0f, att, rel, makeup }; return *this; }
        Builder& peakCatcher()                                   { s.comp2On = true; return *this; }
        Builder& deEss (float hz, float thr, float maxDb)        { s.deEssOn = true; s.deEss = { hz, thr, maxDb }; return *this; }
        Builder& gate (float thr, float range)                   { s.gateOn = true; s.gate.thresholdDb = thr; s.gate.rangeDb = range; return *this; }
        Builder& warmth (float w)                                { s.warmth = w; return *this; }
        Builder& amp (AmpModel m, float drive, float tone)       { s.amp = m; s.ampDrive = drive; s.ampTone = tone; return *this; }
        Builder& body (float b)                                  { s.acousticBody = b; return *this; }
        Builder& delay (float send, float ms, float fb, bool ping = true) { s.delaySend = send; s.delay.timeMs = ms; s.delay.feedback = fb; s.delay.pingPong = ping; return *this; }
        Builder& reverb (float send, float size, float damp, float preMs) { s.reverbSend = send; s.reverb.roomSize = size; s.reverb.damping = damp; s.reverb.preDelayMs = preMs; return *this; }
        Builder& fader (float db)                                { s.faderDb = db; return *this; }
        Builder& extras (float exciter, float doubler)           { s.exciter = exciter; s.doubler = doubler; return *this; }
        Builder& insert (const ModuleSettings& m)                { s.inserts.push_back (m); return *this; }
        Builder& chain (const char* name)                        { s.chainName = name; return *this; }
    };

    ModuleSettings eqModule (std::initializer_list<EqBand> bands, const char* label)
    {
        ModuleSettings m;
        m.type = ModuleType::EQ;
        size_t i = 0;
        for (auto b : bands) if (i < m.bands.size()) { b.on = true; m.bands[i++] = b; }
        m.label = label;
        return m;
    }

    ModuleSettings compModule (float thr, float ratio, float att, float rel, float makeup, const char* label)
    {
        ModuleSettings m;
        m.type = ModuleType::Compressor;
        m.comp = { thr, ratio, 6.0f, att, rel, makeup };
        m.label = label;
        return m;
    }

    ModuleSettings deEssModule (float hz, float thr, float maxDb)
    {
        ModuleSettings m;
        m.type = ModuleType::DeEsser;
        m.deEss = { hz, thr, maxDb };
        m.label = "De-Esser";
        return m;
    }

    ModuleSettings colourModule (ModuleType t, float drive, float mix, float freqHz, const char* label)
    {
        ModuleSettings m;
        m.type = t;
        m.drive = drive;
        m.mix = mix;
        m.freqHz = freqHz;
        m.label = label;
        return m;
    }

    Preset make (const char* name, const char* desc, SourceType src, const Builder& b) { return { name, desc, src, b.s }; }

    std::vector<Preset> buildLibrary()
    {
        using S = SourceType;
        std::vector<Preset> v;

        // ---------------- Vocals ----------------
        v.push_back (make ("Radio Pop Lead", "Upfront, polished and bright. Tight compression, airy top, short tempo delay.", S::Vocal,
                           Builder().hpf (90).eq (0, -2.5f, 3.0f, 3.5f).deEss (6500, -30, 7).comp (-20, 3.5f, 8, 100, 4).peakCatcher()
                                    .warmth (0.2f).delay (0.12f, 375, 0.25f).reverb (0.18f, 0.55f, 0.45f, 30)));
        v.push_back (make ("Warm Plate Ballad", "Smooth and emotional. Gentle compression, warm saturation, lush plate-style tail.", S::Vocal,
                           Builder().hpf (80).eq (1.0f, -2.0f, 1.5f, 2.0f).deEss (6500, -30, 6).comp (-18, 2.5f, 15, 160, 3)
                                    .warmth (0.35f).delay (0.08f, 500, 0.3f).reverb (0.30f, 0.75f, 0.5f, 40)));
        v.push_back (make ("Intimate Dry", "Close, honest, in-your-ear. Very little space, full low-mids.", S::Vocal,
                           Builder().hpf (75).freqs (150, 320, 3200, 11000).eq (1.5f, -1.5f, 2.0f, 1.5f).deEss (6800, -32, 5)
                                    .comp (-22, 3.0f, 12, 120, 4).warmth (0.15f).reverb (0.07f, 0.3f, 0.6f, 10)));
        v.push_back (make ("Rock Grit", "Aggressive and forward. Heavy compression, drive and slap-back delay.", S::Vocal,
                           Builder().hpf (110).freqs (120, 350, 2800, 10000).eq (0, -3.0f, 4.0f, 2.0f).deEss (6000, -28, 7)
                                    .comp (-24, 5.0f, 4, 80, 6).peakCatcher().warmth (0.55f).delay (0.10f, 110, 0.1f, false)
                                    .reverb (0.10f, 0.4f, 0.5f, 15)));
        v.push_back (make ("Big Hall Anthem", "Huge and epic for big choruses. Long hall, wide delays.", S::Vocal,
                           Builder().hpf (95).eq (0, -2.0f, 2.5f, 3.0f).deEss (6500, -30, 7).comp (-20, 3.5f, 10, 120, 4).peakCatcher()
                                    .warmth (0.25f).delay (0.15f, 375, 0.35f).reverb (0.32f, 0.9f, 0.4f, 55)));
        // Same voice fingerprint as "Signature Unplugged Soul" (box ~315 Hz, honk ~1.3 kHz, needs clarity at 5 kHz),
        // for the vocal mic on its own line: no guitar to make room for, so gentler cuts and a more upfront leveler.
        v.push_back (make ("Signature Soul Vocal", "Your voice on its own mic: warm chest, no boxiness or honk, clear words, soft air and a warm plate.", S::Vocal,
                           Builder().hpf (75).chain ("Signature Soul Vocal")
                                    .insert (eqModule ({ { true, EqBand::Peak,   315.0f,  -3.0f, 2.5f },
                                                         { true, EqBand::Peak,   1300.0f, -2.5f, 1.6f },
                                                         { true, EqBand::LowCut, 75.0f,    0.0f, 0.7f } }, "Clean-up EQ"))
                                    .insert (deEssModule (6800.0f, -30.0f, 7.0f))
                                    .insert (compModule (-22.0f, 3.0f, 12.0f, 140.0f, 4.0f, "Leveler"))
                                    .insert (compModule (-12.0f, 6.0f, 1.5f, 60.0f, 0.0f, "Peak catcher"))
                                    .insert (eqModule ({ { true, EqBand::LowShelf,  150.0f,  1.5f, 0.7f },
                                                         { true, EqBand::Peak,      3200.0f, 1.0f, 1.5f },
                                                         { true, EqBand::Peak,      5200.0f, 2.5f, 2.0f },
                                                         { true, EqBand::HighShelf, 10000.0f, 2.5f, 0.7f } }, "Tone EQ"))
                                    .insert (colourModule (ModuleType::Saturation, 0.25f, 0.5f, 0.0f, "Tape colour"))
                                    .extras (0.1f, 0.0f)
                                    .delay (0.08f, 375, 0.25f).reverb (0.22f, 0.65f, 0.5f, 40)));
        // ---- natural vocal family: tone forward, no doubling / shimmer, deep but darker reverbs that sit behind the voice
        //      (long pre-delay keeps the words in front of the space)
        v.push_back (make ("Natural Depth", "Your honest tone with more chest and a deep, dark plate that sits behind you.", S::Vocal,
                           Builder().hpf (70).freqs (150, 320, 3000, 12000).eq (1.5f, -2.0f, 1.0f, 1.5f).deEss (6800, -31, 5)
                                    .comp (-20, 2.5f, 15, 150, 3).warmth (0.15f).reverb (0.30f, 0.80f, 0.62f, 60)));
        v.push_back (make ("Velvet Hall", "Warm and soft-edged, in a wide concert hall - for ballads.", S::Vocal,
                           Builder().hpf (75).freqs (140, 300, 2800, 11000).eq (1.0f, -1.5f, 0.5f, 1.0f).deEss (6500, -31, 6)
                                    .comp (-21, 2.5f, 18, 170, 3).warmth (0.25f).delay (0.05f, 430, 0.25f).reverb (0.36f, 0.90f, 0.66f, 70)));
        v.push_back (make ("Soul Warmth", "Rich mids and tape warmth: the voice leans forward, the plate glows behind it.", S::Vocal,
                           Builder().hpf (70).freqs (160, 350, 2600, 11000).eq (1.5f, -1.5f, 2.0f, 1.0f).deEss (6500, -30, 6)
                                    .comp (-21, 3.0f, 12, 140, 4).peakCatcher().warmth (0.35f).delay (0.06f, 375, 0.2f).reverb (0.28f, 0.72f, 0.58f, 45)));
        v.push_back (make ("Silk & Air", "Clear, open top without harshness, a smooth hall and gentle esses.", S::Vocal,
                           Builder().hpf (85).freqs (140, 320, 3500, 12500).eq (0.5f, -2.0f, 1.5f, 3.5f).deEss (7000, -33, 8)
                                    .comp (-20, 3.0f, 10, 120, 3).warmth (0.10f).reverb (0.30f, 0.82f, 0.55f, 55)));
        v.push_back (make ("Studio Lead Deep", "Polished and steady like a finished record, with depth instead of brightness.", S::Vocal,
                           Builder().hpf (80).freqs (150, 330, 3200, 11500).eq (1.0f, -2.5f, 2.0f, 2.0f).deEss (6600, -30, 7)
                                    .comp (-22, 3.5f, 8, 110, 4).peakCatcher().warmth (0.20f).delay (0.07f, 375, 0.25f).reverb (0.30f, 0.78f, 0.60f, 55)));

        v.push_back (make ("Lo-fi Bedroom", "Vintage, band-limited character with heavy warmth.", S::Vocal,
                           Builder().hpf (200).freqs (150, 450, 2000, 7000).eq (0, -1.0f, 3.0f, -6.0f).comp (-22, 4.0f, 10, 140, 5)
                                    .warmth (0.7f).reverb (0.15f, 0.5f, 0.7f, 20)));

        // ---------------- Electric guitar (DI) ----------------
        v.push_back (make ("Clean Sparkle", "Glassy clean amp with chime, light compression and space.", S::ElectricGuitarDI,
                           Builder().hpf (70).amp (AmpModel::Clean, 0.3f, 0.65f).eq (0, -1.5f, 1.0f, 1.5f).comp (-20, 3.0f, 15, 150, 2)
                                    .delay (0.10f, 375, 0.3f).reverb (0.15f, 0.6f, 0.45f, 20).fader (-2)));
        v.push_back (make ("Blues Crunch", "Warm breakup that responds to your picking.", S::ElectricGuitarDI,
                           Builder().hpf (80).amp (AmpModel::Crunch, 0.45f, 0.5f).eq (0.5f, -1.0f, 1.0f, 0).comp (-18, 2.0f, 20, 150, 1)
                                    .reverb (0.12f, 0.5f, 0.5f, 15).fader (-3)));
        v.push_back (make ("Rhythm Edge", "Tight, driven rhythm tone that sits under the vocal.", S::ElectricGuitarDI,
                           Builder().hpf (100).amp (AmpModel::Crunch, 0.7f, 0.55f).eq (0, -2.0f, -1.0f, 0).comp (-18, 2.5f, 10, 100, 1)
                                    .reverb (0.08f, 0.4f, 0.5f, 10).fader (-4)));
        v.push_back (make ("Lead Sustain", "Singing high-gain lead with long delays.", S::ElectricGuitarDI,
                           Builder().hpf (110).amp (AmpModel::Lead, 0.5f, 0.55f).eq (0, -1.5f, 1.5f, -1.0f).comp (-20, 3.0f, 10, 120, 1)
                                    .delay (0.2f, 500, 0.4f).reverb (0.2f, 0.7f, 0.5f, 30).fader (-4)));

        // ---------------- Acoustic guitar (pickup) ----------------
        v.push_back (make ("Natural Acoustic", "Turns piezo 'quack' into a natural, woody acoustic tone.", S::AcousticGuitarDI,
                           Builder().hpf (70).body (0.7f).eq (0, -1.5f, 0.5f, 1.5f).comp (-20, 3.0f, 15, 140, 2)
                                    .reverb (0.12f, 0.55f, 0.5f, 20).fader (-2)));
        v.push_back (make ("Strummed Wide", "Bright, even strumming that fills the space behind the vocal.", S::AcousticGuitarDI,
                           Builder().hpf (90).body (0.8f).eq (-0.5f, -2.5f, 1.0f, 2.0f).comp (-22, 4.0f, 8, 120, 3)
                                    .delay (0.06f, 250, 0.2f).reverb (0.2f, 0.6f, 0.45f, 25).fader (-3)));

        // ---------------- Acoustic guitar (mic) ----------------
        v.push_back (make ("Studio Acoustic", "Classic mic'd acoustic: clear, full, balanced.", S::AcousticGuitarMic,
                           Builder().hpf (70).freqs (120, 250, 3500, 11000).eq (0, -2.5f, 1.5f, 2.0f).comp (-20, 2.5f, 15, 150, 2)
                                    .reverb (0.12f, 0.55f, 0.5f, 20).fader (-2)));
        v.push_back (make ("Fingerstyle Intimate", "Detailed and close for fingerpicking.", S::AcousticGuitarMic,
                           Builder().hpf (60).freqs (140, 280, 4000, 12000).eq (1.0f, -2.0f, 1.0f, 2.5f).comp (-22, 2.0f, 20, 180, 2)
                                    .reverb (0.1f, 0.4f, 0.6f, 15)));

        // ---------------- One mic: vocal + guitar together ----------------
        v.push_back (make ("Unplugged Session", "Balanced live-in-the-room sound for voice and guitar on one mic.", S::OneMicCombined,
                           Builder().hpf (75).freqs (120, 280, 3000, 11000).eq (0, -2.5f, 2.0f, 2.0f).deEss (7000, -30, 5)
                                    .comp (-20, 2.5f, 20, 150, 3).warmth (0.2f).reverb (0.18f, 0.6f, 0.5f, 25)));
        v.push_back (make ("Coffeehouse Live", "Warm, roomy and relaxed, like a small venue.", S::OneMicCombined,
                           Builder().hpf (80).eq (0.5f, -2.0f, 1.5f, 1.0f).deEss (7000, -30, 5).comp (-20, 3.0f, 15, 160, 3)
                                    .warmth (0.3f).reverb (0.25f, 0.5f, 0.55f, 20)));
        // Tuned on a real one-mic unplugged cover (voice + acoustic guitar, untreated):
        // low-mid build-up around 320 Hz and a nasal bump near 1.3 kHz, a hole at 3-5 kHz,
        // F#3-G#4 voice with some sharp "s". Fix those first, then add depth, colour, air and space.
        v.push_back (make ("Signature Unplugged Soul", "Made from your own unplugged cover: keeps the depth and colour of your voice, clears the boxy room tone, opens the top and puts you in a warm plate.", S::OneMicCombined,
                           Builder().hpf (65).chain ("Signature Unplugged Soul")
                                    .insert (eqModule ({ { true, EqBand::Peak,   315.0f,  -5.0f, 2.5f },     // room / box resonance
                                                         { true, EqBand::Peak,   600.0f,  -3.0f, 2.0f },     // cardboard
                                                         { true, EqBand::Peak,   1300.0f, -4.0f, 1.6f },     // nasal honk
                                                         { true, EqBand::LowCut, 65.0f,    0.0f, 0.7f } }, "Clean-up EQ"))
                                    .insert (deEssModule (6800.0f, -32.0f, 6.0f))
                                    .insert (compModule (-24.0f, 2.5f, 18.0f, 160.0f, 3.0f, "Leveler"))
                                    .insert (compModule (-14.0f, 6.0f, 1.5f, 60.0f, 0.0f, "Peak catcher"))
                                    .insert (eqModule ({ { true, EqBand::LowShelf,  150.0f,  1.5f, 0.7f },     // depth / chest
                                                         { true, EqBand::Peak,      3200.0f, 1.5f, 1.5f },     // words
                                                         { true, EqBand::Peak,      5200.0f, 3.0f, 2.0f },     // clarity (the hole in the room)
                                                         { true, EqBand::HighShelf, 10000.0f, 2.5f, 0.7f } }, "Tone EQ"))   // air
                                    .insert (colourModule (ModuleType::Saturation, 0.2f, 0.5f, 0.0f, "Tape colour"))
                                    .extras (0.12f, 0.12f)
                                    .delay (0.06f, 375, 0.22f).reverb (0.2f, 0.62f, 0.5f, 35)));
        v.push_back (make ("Warm Room Natural", "One mic, voice and guitar: natural and warm in a deep, soft room.", S::OneMicCombined,
                           Builder().hpf (70).freqs (150, 310, 3000, 11000).eq (1.5f, -2.5f, 1.5f, 1.5f).deEss (7000, -31, 5)
                                    .comp (-21, 2.5f, 18, 160, 3).warmth (0.2f).reverb (0.30f, 0.78f, 0.6f, 50)));

        v.push_back (make ("Campfire Raw", "Natural and untreated - barely touched.", S::OneMicCombined,
                           Builder().hpf (70).eq (0, -1.0f, 1.0f, 1.0f).comp (-18, 2.0f, 25, 200, 2).reverb (0.08f, 0.4f, 0.5f, 10)));

        // ---- "Deep" signature variants (from listening notes): no doubler / exciter shimmer, more chest, a bigger darker reverb
        auto deepVariant = [&v] (const char* from, const char* name, const char* desc)
        {
            for (const auto& p : v)
                if (p.name == from)
                {
                    Preset d = p;
                    d.name = name;
                    d.description = desc;
                    d.settings.chainName = name;
                    d.settings.doubler = 0.0f;
                    d.settings.exciter = 0.04f;
                    d.settings.delaySend = 0.0f;
                    d.settings.reverbSend = 0.32f;
                    d.settings.reverb.roomSize = 0.80f;
                    d.settings.reverb.damping = 0.62f;
                    d.settings.reverb.preDelayMs = 55.0f;
                    for (auto& m : d.settings.inserts)
                        if (m.type == ModuleType::EQ)
                            for (auto& b : m.bands)
                            {
                                if (b.kind == EqBand::LowShelf) b.gainDb += 1.0f;              // more chest
                                if (b.kind == EqBand::Peak && b.freq < 400.0f) b.gainDb += 1.0f; // keep a little more body
                                if (b.kind == EqBand::HighShelf) b.gainDb -= 0.5f;             // natural, not hyped
                            }
                    return d;
                }
            return Preset {};
        };
        v.push_back (deepVariant ("Signature Unplugged Soul", "Signature Unplugged Deep", "Your signature one-mic sound, more natural: no shimmer, more chest, a deeper darker reverb."));
        v.push_back (deepVariant ("Signature Soul Vocal", "Signature Soul Deep", "Your signature vocal, more natural: no shimmer, more chest, a deeper darker reverb."));

        // ---------------- Phone / laptop sketch ----------------
        v.push_back (make ("Sketch Cleanup", "Removes rumble, room noise and boxiness from built-in mics.", S::PhoneOrLaptopMic,
                           Builder().hpf (120).gate (-45, 12).freqs (150, 400, 3000, 10000).eq (0, -3.0f, 3.0f, 2.0f).deEss (6500, -30, 6)
                                    .comp (-24, 4.0f, 10, 120, 5).reverb (0.12f, 0.5f, 0.5f, 20)));
        v.push_back (make ("Voice Memo Polish", "Gentler cleanup that keeps the vibe of the take.", S::PhoneOrLaptopMic,
                           Builder().hpf (100).gate (-50, 8).eq (0, -2.0f, 2.0f, 1.5f).comp (-22, 3.0f, 12, 140, 4)
                                    .warmth (0.2f).reverb (0.15f, 0.55f, 0.5f, 20)));

        // ---------------- Anything else ----------------
        v.push_back (make ("Clean Track", "Neutral starting point for any instrument.", S::Generic,
                           Builder().hpf (40).comp (-18, 2.0f, 15, 150, 1)));
        return v;
    }
}

const std::vector<Preset>& presetLibrary()
{
    static const std::vector<Preset> lib = buildLibrary();
    return lib;
}

std::vector<const Preset*> presetsFor (SourceType source)
{
    std::vector<const Preset*> out;
    for (const auto& p : presetLibrary())
        if (p.source == source) out.push_back (&p);
    if (out.empty())
        for (const auto& p : presetLibrary())
            if (p.source == SourceType::Generic) out.push_back (&p);
    return out;
}

const Preset* presetForStyle (SourceType source, SoundStyle style)
{
    using S = SourceType;
    using St = SoundStyle;
    const char* name = nullptr;
    switch (source)
    {
        case S::Vocal:
            name = style == St::Pop ? "Radio Pop Lead" : style == St::Ballad ? "Warm Plate Ballad" : style == St::Rock ? "Rock Grit"
                 : style == St::Acoustic ? "Intimate Dry" : "Lo-fi Bedroom";
            break;
        case S::ElectricGuitarDI:
            name = style == St::Rock ? "Rhythm Edge" : style == St::Ballad ? "Clean Sparkle" : style == St::LoFi ? "Blues Crunch"
                 : style == St::Pop ? "Clean Sparkle" : "Blues Crunch";
            break;
        case S::AcousticGuitarDI:
            name = style == St::Pop || style == St::Rock ? "Strummed Wide" : "Natural Acoustic";
            break;
        case S::AcousticGuitarMic:
            name = style == St::Acoustic || style == St::LoFi ? "Fingerstyle Intimate" : "Studio Acoustic";
            break;
        case S::OneMicCombined:
            name = style == St::Acoustic || style == St::LoFi ? "Campfire Raw" : style == St::Ballad ? "Coffeehouse Live" : "Unplugged Session";
            break;
        case S::PhoneOrLaptopMic:
            name = style == St::LoFi || style == St::Acoustic ? "Voice Memo Polish" : "Sketch Cleanup";
            break;
        case S::Generic:
            break;
    }
    const auto list = presetsFor (source);
    if (name != nullptr)
        for (auto* p : list) if (p->name == name) return p;
    return list.empty() ? nullptr : list.front();
}

ChannelSettings defaultSettingsFor (SourceType source)
{
    const auto list = presetsFor (source);
    return list.empty() ? ChannelSettings() : list.front()->settings;
}

} // namespace spasix
