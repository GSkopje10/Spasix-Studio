#include "spasix/ChannelStrip.h"

#include <cmath>
#include <optional>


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

    ModuleSettings compModule (float thr, float ratio, float att, float rel, float makeup, const char* label, float mix = 1.0f)
    {
        ModuleSettings m;
        m.type = ModuleType::Compressor;
        m.comp = { thr, ratio, 6.0f, att, rel, makeup };
        m.mix = mix;   // < 1: parallel (New York) compression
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

    ModuleSettings dynModule (float hz, float q, float thr, float maxCut, const char* label)
    {
        ModuleSettings m;
        m.type = ModuleType::DynamicEQ;
        m.freqHz = hz; m.resonance = q;
        m.deEss.thresholdDb = thr; m.deEss.maxReductionDb = maxCut;
        m.label = label;
        return m;
    }

    Preset make (const char* name, const char* desc, SourceType src, const Builder& b) { return { name, desc, src, b.s, {} }; }
    Preset mine (const char* name, const char* desc, SourceType src, const Builder& b) { return { name, desc, src, b.s, "Your sound" }; }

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

        // ================= "Your sound": ten chains built around this singer's voice and guitar =================
        // Measured on the one-mic unplugged recordings: a box resonance near 315 Hz, cardboard near 600 Hz, a nasal
        // bump near 1.3 kHz and a hole at 4-6 kHz; a warm baritone-tenor (F#3-G#4) over a strummed acoustic.
        // Natural first: no shimmer (doubler / exciter), the depth comes from chest EQ and dark, pre-delayed reverbs.
        auto eqs = [] (std::initializer_list<EqBand> b, const char* label) { return eqModule (b, label); };
        using K = EqBand;

        // ---- one mic: voice + guitar together
        v.push_back (mine ("Acoustic Deep Session", "Your voice and guitar on one mic: chest and body up, room tone out, a deep dark plate. Real and full.", S::OneMicCombined,
            Builder().hpf (60).chain ("Acoustic Deep Session")
                .insert (eqs ({ { true, K::Peak, 315, -4.5f, 2.5f }, { true, K::Peak, 600, -2.5f, 2.0f }, { true, K::Peak, 1300, -3.5f, 1.6f }, { true, K::LowCut, 55, 0, 0.7f } }, "Clean-up EQ"))
                .insert (deEssModule (6800, -32, 5))
                .insert (compModule (-24, 2.2f, 25, 180, 2.5f, "Leveler"))
                .insert (eqs ({ { true, K::LowShelf, 140, 2.5f, 0.7f }, { true, K::Peak, 5200, 2.5f, 1.8f }, { true, K::HighShelf, 11000, 1.5f, 0.7f } }, "Depth EQ"))
                .insert (colourModule (ModuleType::Saturation, 0.18f, 0.45f, 0, "Tape"))
                .reverb (0.30f, 0.78f, 0.62f, 55)));
        v.push_back (mine ("Studio Unplugged Gold", "Polished like a studio live session: even, clear words, warm guitar, a lush hall behind.", S::OneMicCombined,
            Builder().hpf (65).chain ("Studio Unplugged Gold")
                .insert (eqs ({ { true, K::Peak, 315, -5.0f, 2.5f }, { true, K::Peak, 1300, -4.0f, 1.6f }, { true, K::Peak, 600, -2.0f, 2.0f }, { true, K::LowCut, 60, 0, 0.7f } }, "Clean-up EQ"))
                .insert (deEssModule (6800, -31, 6))
                .insert (compModule (-23, 2.8f, 15, 150, 3.5f, "Leveler"))
                .insert (compModule (-12, 6.0f, 1.5f, 60, 0, "Peak catcher"))
                .insert (eqs ({ { true, K::LowShelf, 150, 1.5f, 0.7f }, { true, K::Peak, 3200, 1.5f, 1.4f }, { true, K::Peak, 5200, 2.5f, 1.8f }, { true, K::HighShelf, 10500, 2.5f, 0.7f } }, "Tone EQ"))
                .insert (colourModule (ModuleType::Saturation, 0.2f, 0.4f, 0, "Tape"))
                .delay (0.04f, 375, 0.2f).reverb (0.32f, 0.86f, 0.6f, 60)));
        v.push_back (mine ("Warm Live Room", "Like a small venue: warm, a little compressed, a real room around voice and strings.", S::OneMicCombined,
            Builder().hpf (65).chain ("Warm Live Room")
                .insert (eqs ({ { true, K::Peak, 315, -3.5f, 2.2f }, { true, K::Peak, 1300, -3.0f, 1.6f }, { true, K::LowShelf, 130, 2.0f, 0.7f }, { true, K::HighShelf, 9000, -0.5f, 0.7f } }, "Warm EQ"))
                .insert (compModule (-22, 3.0f, 12, 140, 3.5f, "Room compressor"))
                .insert (colourModule (ModuleType::Saturation, 0.3f, 0.55f, 0, "Tape"))
                .reverb (0.28f, 0.55f, 0.55f, 25)));
        v.push_back (mine ("Intimate Late Night", "Close and quiet: soft top, deep chest, a long dark tail far behind you.", S::OneMicCombined,
            Builder().hpf (60).chain ("Intimate Late Night")
                .insert (eqs ({ { true, K::Peak, 315, -3.0f, 2.5f }, { true, K::Peak, 1300, -3.0f, 1.6f }, { true, K::LowShelf, 140, 3.0f, 0.7f }, { true, K::HighShelf, 10000, -1.0f, 0.7f } }, "Intimate EQ"))
                .insert (deEssModule (6500, -33, 6))
                .insert (compModule (-25, 2.5f, 20, 200, 3.0f, "Leveler"))
                .insert (colourModule (ModuleType::Saturation, 0.2f, 0.4f, 0, "Tape"))
                .reverb (0.34f, 0.92f, 0.7f, 80)));

        // ---- your vocal on its own mic (SM7B / any dynamic)
        v.push_back (mine ("Soul Ballad Vocal", "Your voice alone: warm, rich mids, clear words, a deep plate - for soulful ballads.", S::Vocal,
            Builder().hpf (75).chain ("Soul Ballad Vocal")
                .insert (eqs ({ { true, K::Peak, 315, -3.0f, 2.5f }, { true, K::Peak, 1300, -2.5f, 1.6f }, { true, K::LowCut, 70, 0, 0.7f } }, "Clean-up EQ"))
                .insert (deEssModule (6800, -30, 7))
                .insert (compModule (-22, 3.0f, 10, 130, 4.0f, "Leveler"))
                .insert (compModule (-12, 6.0f, 1.5f, 60, 0, "Peak catcher"))
                .insert (eqs ({ { true, K::LowShelf, 150, 1.5f, 0.7f }, { true, K::Peak, 2800, 1.5f, 1.2f }, { true, K::Peak, 5200, 2.0f, 1.8f }, { true, K::HighShelf, 11000, 1.5f, 0.7f } }, "Tone EQ"))
                .insert (colourModule (ModuleType::Saturation, 0.3f, 0.5f, 0, "Tape"))
                .delay (0.06f, 375, 0.22f).reverb (0.30f, 0.80f, 0.6f, 55)));
        v.push_back (mine ("SM7B Radio Deep", "Broadcast-close SM7B sound: dense, steady and deep, with clarity added back on top.", S::Vocal,
            Builder().hpf (80).chain ("SM7B Radio Deep")
                .insert (eqs ({ { true, K::Peak, 300, -3.0f, 2.0f }, { true, K::Peak, 1300, -2.0f, 1.6f }, { true, K::LowCut, 75, 0, 0.7f } }, "Clean-up EQ"))
                .insert (deEssModule (6500, -30, 7))
                .insert (compModule (-24, 4.0f, 6, 100, 5.0f, "Leveler"))
                .insert (compModule (-12, 6.0f, 1.5f, 60, 0, "Peak catcher"))
                .insert (eqs ({ { true, K::LowShelf, 120, 2.0f, 0.7f }, { true, K::Peak, 3500, 3.0f, 1.0f }, { true, K::HighShelf, 10000, 4.0f, 0.7f } }, "SM7B lift"))   // the SM7B is dark
                .insert (colourModule (ModuleType::Saturation, 0.25f, 0.45f, 0, "Tape"))
                .reverb (0.22f, 0.65f, 0.6f, 45)));
        v.push_back (mine ("Velvet Lead Vocal", "Smooth and soft-edged lead, gentle compression, a velvet hall and a quiet echo.", S::Vocal,
            Builder().hpf (75).chain ("Velvet Lead Vocal")
                .insert (eqs ({ { true, K::Peak, 315, -2.5f, 2.2f }, { true, K::Peak, 1300, -2.0f, 1.6f }, { true, K::LowShelf, 140, 1.5f, 0.7f }, { true, K::HighShelf, 12000, 1.0f, 0.7f } }, "Velvet EQ"))
                .insert (deEssModule (7000, -32, 7))
                .insert (compModule (-21, 2.5f, 15, 160, 3.0f, "Leveler"))
                .insert (colourModule (ModuleType::Saturation, 0.2f, 0.4f, 0, "Tape"))
                .delay (0.06f, 430, 0.25f).reverb (0.34f, 0.90f, 0.66f, 70)));

        // ---- high notes: tame the edge only when you belt, keep body, let long notes bloom in the reverb
        v.push_back (mine ("High Notes Depth", "For songs that go high: belts lose their sharp edge (only when they happen), keep their body, and long notes bloom in a deep reverb. Balanced, not overpowering.", S::OneMicCombined,
            Builder().hpf (60).chain ("High Notes Depth")
                .insert (eqs ({ { true, K::Peak, 315, -4.0f, 2.5f }, { true, K::Peak, 1300, -3.0f, 1.6f }, { true, K::Peak, 250, 1.5f, 0.9f }, { true, K::LowCut, 55, 0, 0.7f } }, "Body EQ"))
                .insert (deEssModule (3200, -29, 5))            // harsh-note tamer: only moves on the loudest ~20% (belts and high notes)
                .insert (deEssModule (7000, -32, 6))
                .insert (compModule (-22, 2.5f, 20, 180, 3.0f, "Leveler"))
                .insert (compModule (-10, 4.0f, 3.0f, 80, 0, "Belt catcher"))
                .insert (eqs ({ { true, K::LowShelf, 150, 1.5f, 0.7f }, { true, K::Peak, 5200, 1.5f, 1.8f }, { true, K::HighShelf, 12000, 1.5f, 0.7f } }, "Sheen EQ"))
                .insert (colourModule (ModuleType::Saturation, 0.15f, 0.35f, 0, "Tape"))
                .delay (0.05f, 375, 0.25f).reverb (0.34f, 0.88f, 0.68f, 75)));
        v.push_back (mine ("High Notes Depth (vocal mic)", "The same for your vocal on its own mic: smooth belts, full body, deep blooming reverb.", S::Vocal,
            Builder().hpf (75).chain ("High Notes Depth (vocal mic)")
                .insert (eqs ({ { true, K::Peak, 315, -2.5f, 2.5f }, { true, K::Peak, 250, 1.5f, 0.9f }, { true, K::LowCut, 70, 0, 0.7f } }, "Body EQ"))
                .insert (deEssModule (3200, -28, 4))
                .insert (deEssModule (6800, -30, 7))
                .insert (compModule (-21, 3.0f, 15, 150, 3.5f, "Leveler"))
                .insert (compModule (-10, 4.0f, 3.0f, 80, 0, "Belt catcher"))
                .insert (eqs ({ { true, K::LowShelf, 150, 1.0f, 0.7f }, { true, K::Peak, 5200, 1.5f, 1.8f }, { true, K::HighShelf, 12000, 1.5f, 0.7f } }, "Sheen EQ"))
                .insert (colourModule (ModuleType::Saturation, 0.2f, 0.4f, 0, "Tape"))
                .delay (0.06f, 375, 0.25f).reverb (0.34f, 0.88f, 0.68f, 75)));

        // ---- your guitar on its own line
        v.push_back (mine ("Real Acoustic Guitar", "Mic'd acoustic that sounds like the real instrument: body, no boom, clear strings.", S::AcousticGuitarMic,
            Builder().hpf (70).chain ("Real Acoustic Guitar")
                .insert (eqs ({ { true, K::Peak, 200, -3.0f, 1.8f }, { true, K::Peak, 900, -1.5f, 1.4f }, { true, K::LowShelf, 110, 1.0f, 0.7f }, { true, K::HighShelf, 10000, 2.0f, 0.7f } }, "Guitar EQ"))
                .insert (compModule (-20, 2.5f, 20, 150, 2.5f, "Strum leveler"))
                .reverb (0.14f, 0.6f, 0.55f, 25).fader (-2)));
        v.push_back (mine ("Fingerstyle Deep", "Detailed, intimate fingerpicking with a deep low end and a soft room.", S::AcousticGuitarMic,
            Builder().hpf (60).chain ("Fingerstyle Deep")
                .insert (eqs ({ { true, K::Peak, 220, -2.5f, 1.8f }, { true, K::LowShelf, 100, 2.5f, 0.7f }, { true, K::Peak, 4000, 1.5f, 1.2f }, { true, K::HighShelf, 12000, 2.5f, 0.7f } }, "Guitar EQ"))
                .insert (compModule (-22, 2.0f, 25, 180, 2.0f, "Leveler"))
                .reverb (0.18f, 0.7f, 0.6f, 35)));
        v.push_back (mine ("Pickup To Real Acoustic", "Your guitar's pickup (DI) made to sound like a mic'd acoustic: no quack, no brittle fizz, real body.", S::AcousticGuitarDI,
            Builder().hpf (70).body (0.75f).chain ("Pickup To Real Acoustic")
                .insert (eqs ({ { true, K::Peak, 1000, -2.5f, 1.2f }, { true, K::Peak, 2500, -1.5f, 2.0f }, { true, K::LowShelf, 120, 1.5f, 0.7f }, { true, K::HighCut, 10000, 0, 0.7f } }, "Anti-quack EQ"))
                .insert (eqs ({ { true, K::HighShelf, 6500, -2.5f, 0.7f } }, "Piezo fizz tamer"))
                .insert (compModule (-20, 3.0f, 15, 140, 2.5f, "Leveler"))
                .reverb (0.16f, 0.6f, 0.55f, 25).fader (-2)));
        v.push_back (mine ("Warm Acoustic Body", "Round, warm guitar with a full body and soft top - for ballads behind the voice.", S::AcousticGuitarMic,
            Builder().hpf (65).chain ("Warm Acoustic Body")
                .insert (eqs ({ { true, K::LowShelf, 120, 2.0f, 0.7f }, { true, K::Peak, 250, -2.0f, 1.6f }, { true, K::Peak, 3000, -1.0f, 1.0f }, { true, K::HighShelf, 10000, 1.0f, 0.7f } }, "Warm EQ"))
                .insert (compModule (-20, 2.0f, 25, 200, 2.0f, "Leveler"))
                .warmth (0.25f).reverb (0.16f, 0.65f, 0.6f, 30).fader (-2)));
        v.push_back (mine ("Bright Strum", "Crisp, sparkling strumming that cuts through - pop and upbeat songs.", S::AcousticGuitarMic,
            Builder().hpf (90).chain ("Bright Strum")
                .insert (eqs ({ { true, K::Peak, 220, -3.0f, 1.6f }, { true, K::Peak, 5000, 2.0f, 1.0f }, { true, K::HighShelf, 12000, 3.0f, 0.7f } }, "Bright EQ"))
                .insert (compModule (-22, 3.0f, 10, 120, 3.0f, "Strum compressor"))
                .reverb (0.12f, 0.5f, 0.5f, 20).fader (-3)));
        v.push_back (mine ("Deep Ballad Guitar (pickup)", "Pickup guitar made deep and wide for slow songs: warm lows, no quack, long soft hall.", S::AcousticGuitarDI,
            Builder().hpf (60).body (0.85f).chain ("Deep Ballad Guitar")
                .insert (eqs ({ { true, K::Peak, 1000, -3.0f, 1.2f }, { true, K::LowShelf, 110, 2.5f, 0.7f }, { true, K::Peak, 2600, -1.5f, 2.0f }, { true, K::HighCut, 9500, 0, 0.7f } }, "Deep EQ"))
                .insert (eqs ({ { true, K::HighShelf, 6000, -3.0f, 0.7f } }, "Piezo fizz tamer"))
                .insert (compModule (-20, 2.5f, 20, 180, 2.5f, "Leveler"))
                .warmth (0.2f).reverb (0.2f, 0.85f, 0.65f, 40).fader (-2)));
        v.push_back (mine ("Fingerpick Intimate (pickup)", "Pickup guitar for fingerpicking: detailed, close and natural with a small room.", S::AcousticGuitarDI,
            Builder().hpf (70).body (0.7f).chain ("Fingerpick Intimate")
                .insert (eqs ({ { true, K::Peak, 1100, -2.0f, 1.2f }, { true, K::Peak, 4500, 1.5f, 1.2f }, { true, K::LowShelf, 130, 1.5f, 0.7f }, { true, K::HighCut, 11000, 0, 0.7f } }, "Detail EQ"))
                .insert (eqs ({ { true, K::HighShelf, 7000, -2.0f, 0.7f } }, "Piezo fizz tamer"))
                .insert (compModule (-22, 2.0f, 25, 160, 2.0f, "Leveler"))
                .reverb (0.13f, 0.45f, 0.5f, 15).fader (-2)));

        // ---------------- Phone / laptop sketch ----------------
        v.push_back (make ("Sketch Cleanup", "Removes rumble, room noise and boxiness from built-in mics.", S::PhoneOrLaptopMic,
                           Builder().hpf (120).gate (-45, 12).freqs (150, 400, 3000, 10000).eq (0, -3.0f, 3.0f, 2.0f).deEss (6500, -30, 6)
                                    .comp (-24, 4.0f, 10, 120, 5).reverb (0.12f, 0.5f, 0.5f, 20)));
        v.push_back (make ("Voice Memo Polish", "Gentler cleanup that keeps the vibe of the take.", S::PhoneOrLaptopMic,
                           Builder().hpf (100).gate (-50, 8).eq (0, -2.0f, 2.0f, 1.5f).comp (-22, 3.0f, 12, 140, 4)
                                    .warmth (0.2f).reverb (0.15f, 0.55f, 0.5f, 20)));

        // ---------------- Backing vocals ----------------
        v.push_back (make ("Soft Harmony", "Harmonies that sit behind the lead: thinner low end, airy, a little further back.", S::BackingVocal,
                           Builder().hpf (150).freqs (160, 350, 3500, 11000).eq (-2.0f, -2.5f, 0.5f, 3.0f).deEss (6500, -34, 8)
                                    .comp (-24, 4.0f, 6, 90, 4).reverb (0.30f, 0.75f, 0.55f, 30).fader (-6)));
        v.push_back (make ("Stacked Harmony", "Tight, bright doubles and stacks for big choruses.", S::BackingVocal,
                           Builder().hpf (180).freqs (160, 380, 3200, 10000).eq (-3.0f, -3.0f, 1.5f, 3.5f).deEss (6500, -34, 9)
                                    .comp (-26, 5.0f, 4, 80, 5).extras (0.0f, 0.35f).reverb (0.22f, 0.6f, 0.5f, 20).fader (-7)));

        // ---------------- Electric guitar through an amp, mic in front ----------------
        v.push_back (make ("Amp Clean Mic", "A mic'd clean amp: clear, round, a touch of room.", S::ElectricGuitarMic,
                           Builder().hpf (80).freqs (120, 400, 2500, 9000).eq (0, -2.0f, 1.5f, 0.5f).comp (-20, 2.5f, 15, 150, 2)
                                    .reverb (0.12f, 0.5f, 0.5f, 15).fader (-3)));
        v.push_back (make ("Amp Crunch Mic", "A driven amp that sits under the vocal: tight lows, focused mids.", S::ElectricGuitarMic,
                           Builder().hpf (100).freqs (120, 450, 2200, 8000).eq (-1.0f, -2.5f, 1.0f, -1.0f).comp (-18, 2.0f, 10, 120, 1)
                                    .reverb (0.08f, 0.4f, 0.5f, 10).fader (-4)));

        // ---------------- Bass ----------------
        v.push_back (make ("Bass Warm Round", "Round, warm and steady: holds the song up without getting in the vocal's way.", S::Bass,
                           Builder().hpf (35).freqs (90, 250, 900, 4000).eq (2.0f, -3.0f, 1.0f, -3.0f).comp (-22, 4.0f, 20, 120, 4)
                                    .warmth (0.25f).fader (-3)));
        v.push_back (make ("Bass Grit", "Bass with bite: growl in the mids so it's heard on phones too.", S::Bass,
                           Builder().hpf (40).freqs (80, 250, 1100, 4000).eq (1.5f, -2.0f, 3.0f, 0.0f).comp (-24, 5.0f, 10, 100, 5)
                                    .warmth (0.5f).fader (-4)));

        // ---------------- Drums / percussion ----------------
        v.push_back (make ("Drums Natural Room", "A real kit in a nice room: kick and snare clear, cymbals smooth.", S::Drums,
                           Builder().hpf (35).freqs (70, 400, 4000, 11000).eq (1.5f, -2.5f, 1.0f, 1.5f).comp (-18, 3.0f, 20, 150, 3)
                                    .reverb (0.12f, 0.45f, 0.5f, 5).fader (-4)));
        v.push_back (make ("Drums Punchy", "Tight, punchy kit for pop and rock: fat kick, cracking snare.", S::Drums,
                           Builder().hpf (40).freqs (60, 450, 3500, 10000).eq (3.0f, -4.0f, 2.0f, 2.0f).comp (-22, 4.0f, 8, 80, 5)
                                    .warmth (0.2f).reverb (0.08f, 0.35f, 0.5f, 5).fader (-4)));

        // ---------------- Keys / piano / synth ----------------
        v.push_back (make ("Keys Warm Piano", "A warm piano that leaves room for the voice.", S::Keys,
                           Builder().hpf (50).freqs (120, 350, 2500, 10000).eq (0.5f, -2.5f, 0.5f, 1.0f).comp (-20, 2.0f, 20, 180, 2)
                                    .reverb (0.20f, 0.65f, 0.55f, 25).fader (-4)));
        v.push_back (make ("Keys Bright Pop", "Bright, present keys and synths for upbeat songs.", S::Keys,
                           Builder().hpf (70).freqs (120, 400, 3000, 11000).eq (-0.5f, -3.0f, 2.0f, 2.5f).comp (-20, 3.0f, 10, 120, 3)
                                    .delay (0.06f, 375, 0.2f).reverb (0.15f, 0.55f, 0.5f, 20).fader (-5)));

        // ---------------- Sax / horns ----------------
        v.push_back (make ("Sax Smoky Ballad", "A warm, breathy sax in a dark hall - for slow songs.", S::Horns,
                           Builder().hpf (90).freqs (180, 500, 2500, 9000).eq (1.0f, -2.0f, 0.5f, -1.0f).deEss (5500, -30, 5)
                                    .comp (-20, 3.0f, 15, 150, 3).warmth (0.2f).reverb (0.28f, 0.8f, 0.6f, 40).fader (-4)));
        v.push_back (make ("Horns Bright", "Punchy, bright horns that cut through the band.", S::Horns,
                           Builder().hpf (110).freqs (200, 500, 3000, 10000).eq (-0.5f, -2.0f, 2.0f, 1.5f).deEss (5500, -30, 5)
                                    .comp (-22, 4.0f, 8, 100, 4).reverb (0.15f, 0.5f, 0.5f, 20).fader (-5)));

        // ---------------- Anything else ----------------
        v.push_back (make ("Clean Track", "Neutral starting point for any instrument.", S::Generic,
                           Builder().hpf (40).comp (-18, 2.0f, 15, 150, 1)));

        // ================= VIP: built from this singer's own dry recordings (5 takes, 24 minutes, Split Rig) =================
        // Voice: G3-A4, mostly D4-F#4. Low-mids carry the voice (250-800 Hz); narrow mic / room peaks near 315, 680,
        // 760 and 850 Hz; the presence range (2.5-6 kHz) sits ~20 dB down (a dark mic). On the high notes the chest
        // (150-400 Hz) drops ~10 dB and the 1-2.5 kHz "honk" comes up ~10 dB - the thin sound on top notes.
        // So: fixed notches for the mic peaks, a DYNAMIC cut at 1.3 kHz that only works on the high notes, body kept
        // under them, presence and air opened gently, esses watched, a warm dark plate behind.
        auto vipVocal = [&] (const char* name, const char* desc, float chest, float presence, float air, float levelThr,
                             float plateSend, float plateSize, float preDelay, float tape)
        {
            return mine (name, desc, S::Vocal,
                Builder().hpf (75).chain (name)
                    .insert (eqModule ({ { true, K::Peak, 315.0f, -2.5f, 2.5f },     // box
                                         { true, K::Peak, 680.0f, -2.5f, 4.0f },     // mic / room peaks
                                         { true, K::Peak, 765.0f, -3.5f, 4.0f },
                                         { true, K::Peak, 850.0f, -2.5f, 4.0f } }, "Mic clean-up EQ"))
                    .insert (compModule (levelThr, 3.0f, 10.0f, 140.0f, 5.0f, "Leveler"))
                    .insert (dynModule (1300.0f, 1.3f, -30.0f, 5.0f, "High-note honk (dynamic)"))
                    .insert (dynModule (2050.0f, 2.5f, -36.0f, 3.0f, "Edge (dynamic)"))
                    .insert (eqModule ({ { true, K::LowShelf,  180.0f,  chest,    0.7f },     // depth under the high notes
                                         { true, K::Peak,      3600.0f, presence, 1.0f },     // words
                                         { true, K::Peak,      5200.0f, presence * 0.8f, 1.4f },
                                         { true, K::HighShelf, 10000.0f, air,     0.7f } }, "Tone EQ"))
                    .insert (deEssModule (6300.0f, -44.0f, 10.0f))
                    .insert (compModule (-10.0f, 6.0f, 1.5f, 60.0f, 0.0f, "Peak catcher"))
                    .insert (colourModule (ModuleType::Saturation, tape, 0.45f, 0.0f, "Tape warmth"))
                    .reverb (plateSend, plateSize, 0.62f, preDelay));
        };
        v.push_back (vipVocal ("VIP Vocal - Natural Depth", "Made from YOUR dry recordings: your real tone, the mic's boxy peaks gone, depth kept under your high notes, clear words and a warm dark plate. Start here.",
                               2.0f, 2.5f, 2.5f, -29.0f, 0.24f, 0.75f, 55.0f, 0.18f));
        v.push_back (vipVocal ("VIP Vocal - Warm Ballad", "Your voice for slow songs: more chest and warmth, softer top, a bigger deep plate behind you.",
                               3.0f, 1.5f, 1.5f, -31.0f, 0.32f, 0.85f, 70.0f, 0.28f));
        v.push_back (vipVocal ("VIP Vocal - Clear Pop", "Your voice upfront like a record: steadier level, more presence and air, a shorter brighter room.",
                               1.5f, 3.5f, 3.5f, -34.0f, 0.18f, 0.6f, 35.0f, 0.15f));
        v.push_back (vipVocal ("VIP Vocal - Intimate", "Close and honest, almost dry - for quiet verses and spoken parts.",
                               2.5f, 2.0f, 2.0f, -30.0f, 0.10f, 0.45f, 20.0f, 0.12f));

        // VIP Modern: your favourite Warm Ballad sound (deep plate, depth on the high notes) with today's studio touches -
        // gentle pitch correction that steps aside for runs and slides, and an echo that blooms behind the long notes.
        {
            // a COPY of the base: the list grows below, so a pointer into it could go stale
            std::optional<Preset> base;
            for (auto& p : v) if (p.name == "VIP Vocal - Warm Ballad") base = p;
            auto modern = [&] (const char* name, const char* desc, float tuneAmount, float tuneSpeed, float echoMix, float echoMs, float echoFb,
                               float plate, float size, float pre)
            {
                Preset p = *base;
                p.name = name; p.description = desc; p.settings.chainName = name;
                ModuleSettings tune; tune.type = ModuleType::PitchCorrect; tune.label = "Gentle tuning";
                tune.tuneAmount = tuneAmount; tune.tuneSpeed = tuneSpeed;
                p.settings.inserts.insert (p.settings.inserts.begin() + 1, tune);   // after the clean-up EQ, before the leveler
                ModuleSettings echo; echo.type = ModuleType::Delay; echo.label = "Echo (behind the long notes)";
                echo.delayMs = echoMs; echo.feedback = echoFb; echo.lowCutHz = 350.0f; echo.highCutHz = 4500.0f; echo.pingPong = true; echo.mix = echoMix;
                p.settings.inserts.push_back (echo);
                p.settings.reverbSend = plate; p.settings.reverb.roomSize = size; p.settings.reverb.preDelayMs = pre;
                return p;
            };
            if (base)
            {
                v.push_back (modern ("VIP Modern - Warm Ballad + Echo", "Your favourite Warm Ballad sound, polished like a modern record: gentle tuning on held notes (runs untouched), a soft echo behind the high notes, deep plate.",
                                     0.45f, 0.7f, 0.12f, 420.0f, 0.32f, 0.34f, 0.86f, 70.0f));
                v.push_back (modern ("VIP Modern - Soul Shine", "Modern soul: a little more tuning and a wider ping-pong echo that answers your lines, bright and deep.",
                                     0.6f, 0.5f, 0.16f, 375.0f, 0.38f, 0.3f, 0.8f, 60.0f));
                v.push_back (modern ("VIP Modern - Big Room Ballad", "Your voice in a big hall for the emotional peaks: slow natural tuning, long dark echo, deep reverb.",
                                     0.4f, 0.8f, 0.1f, 560.0f, 0.42f, 0.4f, 0.92f, 85.0f));
            }
        }

        // VIP Tenor - Soul Power: a soul tenor with runs and improvisations, strong to B4, sometimes fighting for the
        // low notes. A parallel "low-note lift" (heavy compression mixed in under the dry voice) brings the quiet low
        // phrases forward without flattening the loud ones; chest shelf for weight; the high-note honk is only cut when
        // it comes; a fast leveler keeps runs even; a later-starting plate keeps fast notes clear.
        {
            auto lift = compModule (-42.0f, 6.0f, 3.0f, 140.0f, 9.0f, "Low-note lift (parallel)");
            lift.mix = 0.38f;
            v.push_back (mine ("VIP Tenor - Soul Power", "Made for your soul tenor: lifts the low notes, lets the high notes ring with power, keeps runs and improvisations clear. Warm plate behind you.", S::Vocal,
                Builder().hpf (70).chain ("VIP Tenor - Soul Power")
                    .insert (eqModule ({ { true, K::Peak, 315.0f, -2.0f, 2.5f },
                                         { true, K::Peak, 680.0f, -2.5f, 4.0f },
                                         { true, K::Peak, 765.0f, -3.5f, 4.0f },
                                         { true, K::Peak, 850.0f, -2.5f, 4.0f } }, "Mic clean-up EQ"))
                    .insert (lift)
                    .insert (compModule (-30.0f, 3.0f, 6.0f, 110.0f, 4.0f, "Leveler (fast, for runs)"))
                    .insert (dynModule (1300.0f, 1.3f, -30.0f, 5.0f, "High-note honk (dynamic)"))
                    .insert (dynModule (2050.0f, 2.5f, -36.0f, 3.0f, "Edge (dynamic)"))
                    .insert (eqModule ({ { true, K::LowShelf,  200.0f,  2.5f, 0.7f },     // chest / weight for the low notes
                                         { true, K::Peak,      3400.0f, 3.0f, 1.0f },     // power and words
                                         { true, K::Peak,      5200.0f, 2.0f, 1.4f },
                                         { true, K::HighShelf, 10000.0f, 3.0f, 0.7f } }, "Tone EQ"))
                    .insert (deEssModule (6300.0f, -44.0f, 10.0f))
                    .insert (compModule (-10.0f, 6.0f, 1.5f, 60.0f, 0.0f, "Peak catcher"))
                    .insert (colourModule (ModuleType::Saturation, 0.25f, 0.5f, 0.0f, "Tape warmth"))
                    .reverb (0.24f, 0.78f, 0.62f, 75.0f)));
        }

        // Guitar on the pickup: almost all its energy sits at 80-250 Hz, with a body boom at 100-112 Hz (+10-15 dB),
        // a peak near 380 Hz and "quack" at 750-850 Hz; above 2.5 kHz it is 25-45 dB down - why it sounds deep one
        // moment and like a pickup the next. So: tame the boom only when it rings (dynamic), notch the peaks,
        // open the strings' sparkle, no echo / chorus / grit: a real acoustic.
        auto vipGuitar = [&] (const char* name, const char* desc, float boomCut, float sparkle, float air, float room)
        {
            return mine (name, desc, S::AcousticGuitarDI,
                Builder().hpf (75).chain (name)
                    .insert (eqModule ({ { true, K::Peak, 110.0f, -5.0f, 3.0f },      // body boom (the big one)
                                         { true, K::Peak, 380.0f, -6.0f, 4.0f },      // pickup peak
                                         { true, K::Peak, 800.0f, -4.0f, 2.5f },      // quack
                                         { true, K::LowShelf, 160.0f, -2.5f, 0.7f } }, "Pickup clean-up EQ"))
                    .insert (dynModule (108.0f, 2.0f, -40.0f, boomCut, "Body boom (dynamic)"))
                    .insert (compModule (-32.0f, 2.5f, 15.0f, 150.0f, 4.0f, "Strum leveler"))
                    .insert (eqModule ({ { true, K::Peak,      2600.0f, sparkle,        0.8f },
                                         { true, K::Peak,      5000.0f, sparkle * 0.9f, 1.0f },
                                         { true, K::HighShelf, 9000.0f, air,            0.7f } }, "Acoustic sparkle EQ"))
                    .reverb (room, 0.5f, 0.5f, 15.0f).fader (-2.0f));
        };
        v.push_back (vipGuitar ("VIP Guitar - Real Acoustic", "Made from YOUR guitar's pickup: the boom and quack gone, the strings' sparkle back - sounds like a real acoustic. Start here.",
                                5.0f, 5.0f, 5.0f, 0.14f));
        v.push_back (vipGuitar ("VIP Guitar - Warm Ballad", "Your guitar for slow songs: rounder and warmer, gentle top, sits softly under the voice.",
                                4.0f, 3.5f, 3.5f, 0.18f));
        v.push_back (vipGuitar ("VIP Guitar - Bright Strum", "Your guitar for upbeat songs: tighter low end, brighter strums that cut through.",
                                6.0f, 6.0f, 6.0f, 0.12f));

        // Natural pass. Echo, chorus / doubler and exciter on an acoustic guitar make it sound electric
        // and smear the strums ("weird effects at random moments"); saturation adds pickup grit.
        // Your personal vocals and the one-mic sound stay natural too: depth comes from EQ and reverb only.
        for (auto& p : v)
        {
            const bool guitar = p.source == S::AcousticGuitarDI || p.source == S::AcousticGuitarMic;
            const bool personal = ! p.family.empty() || p.name.rfind ("Signature", 0) == 0 || p.name.rfind ("Natural", 0) == 0;
            if (p.name.rfind ("VIP Modern", 0) == 0) continue;   // their echo is the point of them
            if (! guitar && ! (personal && (p.source == S::Vocal || p.source == S::OneMicCombined))) continue;
            auto& st = p.settings;
            st.delaySend = 0.0f;
            st.doubler = 0.0f;
            st.exciter = 0.0f;
            if (guitar) { st.warmth = 0.0f; st.reverbSend = std::min (st.reverbSend, 0.2f); }
            std::vector<ModuleSettings> keep;
            for (auto& m : st.inserts)
            {
                if (m.type == ModuleType::Delay || m.type == ModuleType::Chorus || m.type == ModuleType::Doubler || m.type == ModuleType::Exciter) continue;
                if (guitar && m.type == ModuleType::Saturation) continue;
                keep.push_back (m);
            }
            st.inserts = keep;
        }

        // ================= Your studio mic + pickup (23 Nov 2026 session, song 1): depth and air back =================
        // Measured on the dry files: the studio mic is boxy at 250-400 Hz with an 800 Hz honk and a very dark top
        // (3-4 kHz 16 dB down, air 22-31 dB down); the pickup piles up 100-400 Hz by 20-26 dB. These chains bring the
        // words and the shine back, keep the voice steady and put it in a deep hall with a soft echo - added AFTER the
        // natural pass on purpose: their echo, air and width are what gives your voice its depth.
        {
            auto rv = [] (float size, float damp, float pre, float mix, float dist, float bass)
            {
                ModuleSettings m; m.type = ModuleType::Reverb; m.label = "Soul hall";
                m.reverb.roomSize = size; m.reverb.damping = damp; m.reverb.preDelayMs = pre; m.reverb.lowCutHz = 260; m.reverb.highCutHz = 8500;
                m.reverb.distance = dist; m.reverb.bassDecay = bass; m.reverb.movement = 0.55f;
                m.mix = mix; m.outputDb = -20.0f * std::log10 (1.0f - mix);
                return m;
            };
            auto plate = []
            {
                // a short bright plate right behind the voice: the 'record' sheen in front of the big hall
                ModuleSettings m; m.type = ModuleType::Reverb; m.label = "Vocal plate";
                m.reverb.roomSize = 0.50f; m.reverb.damping = 0.40f; m.reverb.preDelayMs = 15; m.reverb.lowCutHz = 350; m.reverb.highCutHz = 10000;
                m.reverb.distance = 0.3f; m.reverb.bassDecay = 0.6f; m.reverb.movement = 0.4f;
                m.mix = 0.07f; m.outputDb = -20.0f * std::log10 (1.0f - m.mix);
                return m;
            };
            auto airMod = [] (float drive, float hz) { ModuleSettings m; m.type = ModuleType::Exciter; m.drive = drive; m.freqHz = hz; m.label = "Air"; return m; };
            auto eqs = [] (std::initializer_list<EqBand> b, const char* label) { return eqModule (b, label); };
            using K = EqBand;

            Builder voc; voc.chain ("VIP Vocal - Studio Mic Soul Depth");
            voc.s.hpfOn = false; voc.s.compOn = false;
            // v2 (Take 2): the chest back - your mixes measured 19 dB under released songs in the lows and 4 dB in the warmth
            voc.insert (eqs ({ { true, K::LowCut, 70, 0, 0.707f, 2 }, { true, K::LowShelf, 200, 2.5f, 0.7f, 1 }, { true, K::Peak, 400, -2.0f, 1.0f, 1 }, { true, K::Peak, 820, -4.5f, 1.6f, 1 },
                               { true, K::Peak, 3200, 7.5f, 0.8f, 1 }, { true, K::Peak, 5500, 3.0f, 1.0f, 1 }, { true, K::HighShelf, 9500, 9.5f, 0.7f, 1 } }, "Voice tone"))
               .insert (airMod (0.4f, 3500.0f))
               .insert (compModule (-24, 3.0f, 10, 120, 4.0f, "Leveler"))
               .insert (deEssModule (6500, -32, 7))
               .insert (compModule (-10, 6.0f, 2, 60, 0.0f, "Peak catcher"))
               .insert (compModule (-32, 4.0f, 5, 80, 6.0f, "Density (parallel)", 0.35f))   // the thick, close, 'record' voice
               .insert (colourModule (ModuleType::Saturation, 0.2f, 0.6f, 0, "Tape"))
               .insert (plate())
               // v3: no echo, a shorter, closer hall - the voice stays in front, the space only behind it (you found the echo too much)
               .insert (rv (0.74f, 0.60f, 40.0f, 0.17f, 0.40f, 0.70f));
            v.push_back (mine ("VIP Vocal - Studio Mic Soul Depth",
                               "Made from your studio-mic session: the box and the 800 Hz honk out, your words and the shine of your voice back, "
                               "steady level, a close plate and a soft hall behind it - no echo. For the studio mic on your voice (with the pickup on the guitar).", S::Vocal, voc));

            // ================= Modern commercial (Take 1 + Take 2, 30 Nov 2026): today's records on your voice =================
            // up front and dense, gently tuned on held notes, bright with air, a close plate and a short room - no echo
            Builder mod; mod.chain ("VIP Vocal - Modern Commercial");
            mod.s.hpfOn = false; mod.s.compOn = false;
            {
                ModuleSettings tune; tune.type = ModuleType::PitchCorrect; tune.label = "Gentle tuning";
                tune.tuneAmount = 0.5f; tune.tuneSpeed = 0.55f;   // held notes land in tune, runs and slides stay yours
                auto room = rv (0.62f, 0.62f, 30.0f, 0.12f, 0.35f, 0.65f); room.label = "Short room";
                ModuleSettings plateM = plate(); plateM.mix = 0.10f; plateM.outputDb = -20.0f * std::log10 (1.0f - plateM.mix);
                mod.insert (eqs ({ { true, K::LowCut, 70, 0, 0.707f, 2 }, { true, K::LowShelf, 200, 2.0f, 0.7f, 1 }, { true, K::Peak, 400, -2.5f, 1.0f, 1 }, { true, K::Peak, 820, -4.5f, 1.6f, 1 },
                                   { true, K::Peak, 3200, 8.0f, 0.8f, 1 }, { true, K::Peak, 5500, 3.0f, 1.0f, 1 }, { true, K::HighShelf, 10000, 10.5f, 0.7f, 1 } }, "Voice tone"))
                   .insert (tune)
                   .insert (airMod (0.45f, 3500.0f))
                   .insert (compModule (-24, 3.0f, 8, 110, 4.0f, "Leveler"))
                   .insert (deEssModule (6500, -33, 8))
                   .insert (compModule (-10, 6.0f, 1.5f, 50, 0.0f, "Peak catcher"))
                   .insert (compModule (-34, 5.0f, 3, 70, 7.0f, "Density (parallel)", 0.45f))
                   .insert (colourModule (ModuleType::Saturation, 0.25f, 0.6f, 0, "Tape"))
                   .insert (plateM)
                   .insert (room);
            }
            v.push_back (mine ("VIP Vocal - Modern Commercial",
                               "Today's records on your voice: up front and dense, gently tuned on held notes (runs stay yours), bright with air, "
                               "a close plate and a short room - no echo. Made from your Take 1 + Take 2 sessions.", S::Vocal, mod));

            Builder gtr; gtr.chain ("VIP Guitar - Pickup Natural Depth");
            // v2 (Take 2): body and width - the low end of the guitar stays (only the piezo box goes), a wide stereo double
            gtr.s.hpfOn = false; gtr.s.compOn = false; gtr.s.acousticBody = 0.5f; gtr.s.doubler = 0.5f; gtr.s.pan = -0.12f;
            gtr.insert (eqs ({ { true, K::LowCut, 60, 0, 0.707f, 2 }, { true, K::LowShelf, 120, 2.5f, 0.7f, 1 }, { true, K::Peak, 290, -3.5f, 1.0f, 1 },
                               { true, K::Peak, 3800, 7.0f, 0.8f, 1 }, { true, K::HighShelf, 8000, 9.0f, 0.7f, 1 } }, "Pickup tone"))
               .insert (airMod (0.3f, 4000.0f))
               .insert (compModule (-28, 2.0f, 25, 180, 2.0f, "Gentle leveler"))
               .insert (rv (0.74f, 0.60f, 25.0f, 0.13f, 0.50f, 0.70f));
            v.push_back (mine ("VIP Guitar - Pickup Natural Depth",
                               "Made from your pickup: the piezo boom (100-400 Hz) out, the strings' sparkle in, a little width and the same hall as your voice.",
                               S::AcousticGuitarDI, gtr));

            Builder one; one.chain ("VIP One Mic - Studio Mic Live Depth");
            one.s.hpfOn = false; one.s.compOn = false; one.s.doubler = 0.2f;   // v2: a little stereo width around the one mic
            // one mic = voice and guitar share every effect: no echo (it repeats the chord endings), light slow compression
            // (a fast one ducks the guitar every time you sing), more body, a lighter air
            one.insert (eqs ({ { true, K::LowCut, 55, 0, 0.707f, 2 }, { true, K::LowShelf, 140, 6.5f, 0.7f, 1 }, { true, K::Peak, 260, 1.0f, 0.9f, 1 }, { true, K::Peak, 410, -1.5f, 1.2f, 1 },
                               { true, K::Peak, 820, -4.0f, 1.6f, 1 }, { true, K::Peak, 3000, 7.0f, 0.8f, 1 }, { true, K::Peak, 5500, 3.0f, 1.0f, 1 },
                               { true, K::HighShelf, 9000, 9.0f, 0.7f, 1 } }, "One-mic tone"))
               .insert (airMod (0.2f, 3500.0f))
               .insert (compModule (-12, 1.6f, 45, 450, 1.0f, "Gentle leveler"))
               .insert (deEssModule (6800, -32, 6))
               .insert (compModule (-4, 3.0f, 8, 200, 0.0f, "Peak catcher"))
               .insert (compModule (-30, 3.0f, 10, 150, 4.0f, "Density (parallel)", 0.25f))   // v2: sustain and thickness, no pumping
               .insert (colourModule (ModuleType::Saturation, 0.18f, 0.6f, 0, "Tape"))
               .insert (plate())
               .insert (rv (0.74f, 0.60f, 40.0f, 0.17f, 0.40f, 0.70f));
            v.push_back (mine ("VIP One Mic - Studio Mic Live Depth",
                               "Made from your studio-mic session: voice and guitar on one mic - the guitar keeps its body, the honk goes, words and air back, a deep hall and a soft echo.",
                               S::OneMicCombined, one));
        }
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
        case S::BackingVocal:
            name = style == St::Rock ? "Stacked Harmony" : "Soft Harmony";
            break;
        case S::ElectricGuitarMic:
            name = style == St::Rock ? "Amp Crunch Mic" : "Amp Clean Mic";
            break;
        case S::Bass:
            name = style == St::Rock ? "Bass Grit" : "Bass Warm Round";
            break;
        case S::Drums:
            name = style == St::Rock || style == St::Pop ? "Drums Punchy" : "Drums Natural Room";
            break;
        case S::Keys:
            name = style == St::Ballad || style == St::Acoustic ? "Keys Warm Piano" : "Keys Bright Pop";
            break;
        case S::Horns:
            name = style == St::Ballad ? "Sax Smoky Ballad" : "Horns Bright";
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

ChannelSettings toRack (const ChannelSettings& in)
{
    ChannelSettings s = in;
    std::vector<ModuleSettings> rack;
    if (in.inserts.empty())
    {
        ModuleSettings eq;
        eq.type = ModuleType::EQ;
        eq.label = "EQ";
        eq.bands[0] = { std::abs (in.lowDb) > 0.01f, EqBand::LowShelf, in.lowHz, in.lowDb, 0.7f };
        eq.bands[1] = { std::abs (in.mudDb) > 0.01f, EqBand::Peak, in.mudHz, in.mudDb, 1.2f };
        eq.bands[2] = { std::abs (in.presenceDb) > 0.01f, EqBand::Peak, in.presenceHz, in.presenceDb, 0.9f };
        eq.bands[3] = { std::abs (in.airDb) > 0.01f, EqBand::HighShelf, in.airHz, in.airDb, 0.7f };
        // a flat EQ does nothing: leave it out so a clean track shows no effects
        if (eq.bands[0].on || eq.bands[1].on || eq.bands[2].on || eq.bands[3].on) rack.push_back (eq);
        if (in.deEssOn) { ModuleSettings m; m.type = ModuleType::DeEsser; m.label = "De-esser"; m.deEss = in.deEss; rack.push_back (m); }
        if (in.compOn)  { ModuleSettings m; m.type = ModuleType::Compressor; m.label = "Compressor"; m.comp = in.comp; rack.push_back (m); }
        if (in.comp2On) { ModuleSettings m; m.type = ModuleType::Compressor; m.label = "Peak catcher"; m.comp = in.comp2; rack.push_back (m); }
        if (in.warmth > 0.0f) { ModuleSettings m; m.type = ModuleType::Saturation; m.label = "Tape"; m.drive = in.warmth; rack.push_back (m); }
    }
    else rack = in.inserts;
    if (in.exciter > 0.0f) { ModuleSettings m; m.type = ModuleType::Exciter; m.label = "Air exciter"; m.drive = in.exciter * 0.5f; m.freqHz = 3200.0f; rack.push_back (m); }
    if (in.doubler > 0.0f) { ModuleSettings m; m.type = ModuleType::Doubler; m.label = "Doubler"; m.mix = in.doubler * 0.6f; rack.push_back (m); }

    // the sends become visible modules: a send adds the effect on top, an insert crossfades -
    // these mix amounts give the same wet / dry balance
    if (in.delaySend > 0.0f)
    {
        ModuleSettings m; m.type = ModuleType::Delay; m.label = "Echo";
        m.delayMs = in.delay.timeMs; m.feedback = in.delay.feedback; m.pingPong = in.delay.pingPong;
        m.lowCutHz = in.delay.lowCutHz; m.highCutHz = in.delay.highCutHz;
        m.mix = in.delaySend / (1.0f + in.delaySend);
        m.outputDb = -20.0f * std::log10 (1.0f - m.mix);   // keeps the dry voice exactly as loud as before
        rack.push_back (m);
    }
    if (in.reverbSend > 0.0f)
    {
        ModuleSettings m; m.type = ModuleType::Reverb; m.label = "Reverb";
        m.reverb = in.reverb;
        m.mix = in.reverbSend / (2.0f + in.reverbSend);
        m.outputDb = -20.0f * std::log10 (1.0f - m.mix);
        rack.push_back (m);
    }
    s.inserts = rack;
    s.exciter = 0.0f;
    s.doubler = 0.0f;
    s.compOn = s.comp2On = s.deEssOn = false;
    s.warmth = 0.0f;
    s.reverbSend = 0.0f;
    s.delaySend = 0.0f;
    return s;
}

std::vector<ModuleSettings> toStereoRack (const ChannelSettings& in)
{
    auto rack = toRack (in).inserts;
    if (in.hpfOn)
    {
        ModuleSettings m;
        m.type = ModuleType::EQ; m.label = "Low cut";
        m.bands[0] = { true, EqBand::LowCut, in.hpfHz, 0.0f, 0.7f };
        rack.insert (rack.begin(), m);
    }
    return rack;
}

} // namespace spasix
