#include "spasix/Arranger.h"
#include "spasix/Biquad.h"

#include <cmath>
#include <random>

namespace spasix
{

namespace
{
    double midiHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

    struct Stereo
    {
        std::vector<float> l, r;
        explicit Stereo (int n) : l ((size_t) n, 0.0f), r ((size_t) n, 0.0f) {}
        void add (int start, const std::vector<float>& s, float gain, float pan)
        {
            const float gl = gain * std::sqrt (0.5f * (1.0f - pan)), gr = gain * std::sqrt (0.5f * (1.0f + pan));
            for (size_t i = 0; i < s.size(); ++i)
            {
                const long p = start + (long) i;
                if (p < 0) continue;
                if (p >= (long) l.size()) break;
                l[(size_t) p] += s[i] * gl;
                r[(size_t) p] += s[i] * gr;
            }
        }
        void normalise (float targetRmsDb)
        {
            double e = 0; size_t cnt = 0;
            for (size_t i = 0; i < l.size(); ++i) { const double v = 0.5 * (l[i] + r[i]); if (std::abs (v) > 1e-4) { e += v * v; ++cnt; } }
            if (cnt == 0) return;
            const float g = dbToGain (targetRmsDb - powerToDb (e / (double) cnt));
            for (auto& v : l) v *= g;
            for (auto& v : r) v *= g;
        }
    };

    // ------------------------------------------------------------ drum voices
    struct Kit
    {
        std::vector<float> kick, snare, clap, hatC, hatO, shaker, rim, crash, tom;

        explicit Kit (double fs, unsigned seed)
        {
            std::mt19937 rng (seed);
            std::normal_distribution<float> nd (0.0f, 1.0f);
            auto noise = [&] (std::vector<float>& v, double sec) { v.resize ((size_t) (sec * fs)); for (auto& x : v) x = nd (rng) * 0.35f; };
            auto env = [&] (std::vector<float>& v, double tau) { for (size_t i = 0; i < v.size(); ++i) v[i] *= (float) std::exp (-(double) i / fs / tau); };
            auto filt = [&] (std::vector<float>& v, BiquadCoeffs c) { Biquad b; b.setCoeffs (c); b.process (v.data(), (int) v.size()); };

            kick.resize ((size_t) (0.5 * fs));
            for (double ph = 0, i = 0; i < (double) kick.size(); ++i)
            {
                const double t = i / fs;
                ph += 2.0 * kPi * (45.0 + 110.0 * std::exp (-t / 0.03)) / fs;
                kick[(size_t) i] = (float) (std::tanh (1.6 * std::sin (ph)) * std::exp (-t / 0.25));
            }
            for (size_t i = 0; i < (size_t) (0.003 * fs); ++i) kick[i] += nd (rng) * 0.25f * (float) std::exp (-(double) i / (0.0008 * fs));

            noise (snare, 0.3); filt (snare, BiquadCoeffs::bandPass (fs, 1900, 0.7)); env (snare, 0.11);
            for (size_t i = 0; i < snare.size(); ++i) snare[i] += 0.6f * (float) (std::sin (2.0 * kPi * 190.0 * i / fs) * std::exp (-(double) i / fs / 0.05));

            noise (clap, 0.35); filt (clap, BiquadCoeffs::bandPass (fs, 1250, 1.0));
            for (size_t i = 0; i < clap.size(); ++i)
            {
                const double t = (double) i / fs;
                double e = std::exp (-t / 0.09);
                for (double b : { 0.0, 0.011, 0.022 }) if (t >= b && t < b + 0.01) e = std::max (e, std::exp (-(t - b) / 0.004));
                clap[i] *= (float) e * 1.6f;
            }

            noise (hatC, 0.08); filt (hatC, BiquadCoeffs::highPass (fs, 7500, 0.7)); filt (hatC, BiquadCoeffs::highPass (fs, 7500, 0.7)); env (hatC, 0.022);
            noise (hatO, 0.45); filt (hatO, BiquadCoeffs::highPass (fs, 6500, 0.7)); filt (hatO, BiquadCoeffs::highPass (fs, 6500, 0.7)); env (hatO, 0.17);
            noise (shaker, 0.12); filt (shaker, BiquadCoeffs::bandPass (fs, 5500, 1.2));
            for (size_t i = 0; i < shaker.size(); ++i) { const double t = (double) i / fs; shaker[i] *= (float) (std::min (1.0, t / 0.012) * std::exp (-t / 0.045)) * 1.5f; }
            noise (rim, 0.08); filt (rim, BiquadCoeffs::bandPass (fs, 2600, 2.0)); env (rim, 0.03);
            for (size_t i = 0; i < rim.size(); ++i) rim[i] += 0.5f * (float) (std::sin (2.0 * kPi * 420.0 * i / fs) * std::exp (-(double) i / fs / 0.02));
            noise (crash, 2.0); filt (crash, BiquadCoeffs::highPass (fs, 4000, 0.7)); env (crash, 0.9);
            tom.resize ((size_t) (0.4 * fs));
            for (double ph = 0, i = 0; i < (double) tom.size(); ++i)
            {
                const double t = i / fs;
                ph += 2.0 * kPi * (95.0 + 50.0 * std::exp (-t / 0.05)) / fs;
                tom[(size_t) i] = (float) (std::sin (ph) * std::exp (-t / 0.22));
            }
        }
    };

    // ------------------------------------------------------------ pitched voices
    std::vector<float> bassNote (double fs, double hz, double sec)
    {
        std::vector<float> v ((size_t) ((sec + 0.08) * fs));
        Biquad lp; lp.setCoeffs (BiquadCoeffs::lowPass (fs, 650, 0.8));
        double ph = 0;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            ph += hz / fs; ph -= std::floor (ph);
            const double saw = 2.0 * ph - 1.0;
            double e = std::min (1.0, t / 0.005) * (0.7 + 0.3 * std::exp (-t / 0.12));
            if (t > sec) e *= std::exp (-(t - sec) / 0.02);
            v[i] = lp.process ((float) ((std::sin (2.0 * kPi * ph) * 0.8 + saw * 0.35) * e));
        }
        return v;
    }

    std::vector<float> epNote (double fs, double hz, double sec, float vel)
    {
        std::vector<float> v ((size_t) ((sec + 0.4) * fs));
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            const double index = 1.6 * std::exp (-t / 0.35) + 0.25;
            const double mod = index * std::sin (2.0 * kPi * hz * t);
            double e = std::exp (-t / 1.4);
            if (t > sec) e *= std::exp (-(t - sec) / 0.12);
            v[i] = (float) ((std::sin (2.0 * kPi * hz * t + mod) + 0.06 * std::sin (2.0 * kPi * hz * 14.0 * t) * std::exp (-t / 0.03)) * e * vel);
        }
        return v;
    }

    std::vector<float> padNote (double fs, double hz, double sec, double detuneCents)
    {
        std::vector<float> v ((size_t) ((sec + 0.9) * fs));
        double ph[3] = { 0, 0.33, 0.66 };
        const double det[3] = { -detuneCents, 0.0, detuneCents * 0.7 };
        float lp = 0;
        const float a = (float) (1.0 - std::exp (-2.0 * kPi * 1300.0 / fs));
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            double s = 0;
            for (int k = 0; k < 3; ++k)
            {
                ph[k] += hz * std::pow (2.0, det[k] / 1200.0) / fs; ph[k] -= std::floor (ph[k]);
                s += 2.0 * ph[k] - 1.0;
            }
            lp += a * ((float) (s / 3.0) - lp);
            double e = std::min (1.0, t / 0.6);
            if (t > sec) e *= std::exp (-(t - sec) / 0.35);
            v[i] = lp * (float) e;
        }
        return v;
    }

    std::vector<int> voicing (const Chord& c, bool sevenths, int centre)
    {
        std::vector<int> iv { 0, c.minor ? 3 : 4, 7 };
        if (sevenths) iv.push_back (c.minor ? 10 : 11);
        std::vector<int> notes;
        for (int i : iv) notes.push_back (centre + (((c.root + i - centre) % 12) + 12) % 12);
        return notes;
    }

    std::vector<float> pianoNote (double fs, double hz, double sec, float vel)
    {
        // a few slightly stretched partials, a hammer click, two decay stages
        std::vector<float> v ((size_t) ((sec + 0.6) * fs));
        const double B = 0.0004;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            double s = 0;
            for (int k = 1; k <= 7; ++k)
            {
                const double fk = hz * k * std::sqrt (1.0 + B * k * k);
                if (fk > fs * 0.45) break;
                s += std::sin (2.0 * kPi * fk * t) / (k * (1.0 + 0.4 * k * (1.0 - vel))) * std::exp (-t * (0.6 + 0.35 * k));
            }
            double e = std::min (1.0, t / 0.002) * (0.65 * std::exp (-t / 0.25) + 0.35 * std::exp (-t / 2.2));
            if (t > sec) e *= std::exp (-(t - sec) / 0.15);
            v[i] = (float) (s * e * vel);
        }
        for (size_t i = 0; i < (size_t) (0.004 * fs) && i < v.size(); ++i) v[i] += (float) (0.08 * vel * std::sin (i * 1.7) * std::exp (-(double) i / (0.001 * fs)));
        return v;
    }

    std::vector<float> stringsNote (double fs, double hz, double sec)
    {
        std::vector<float> v ((size_t) ((sec + 1.2) * fs));
        double ph[4] = { 0, 0.21, 0.47, 0.73 };
        const double det[4] = { -7, -2, 3, 8 };
        float lp = 0, lp2 = 0;
        const float a = (float) (1.0 - std::exp (-2.0 * kPi * 2200.0 / fs));
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            const double vib = 1.0 + 0.0025 * std::sin (2.0 * kPi * 5.2 * t) * std::min (1.0, t / 0.8);
            double s = 0;
            for (int k = 0; k < 4; ++k)
            {
                ph[k] += hz * vib * std::pow (2.0, det[k] / 1200.0) / fs; ph[k] -= std::floor (ph[k]);
                s += 2.0 * ph[k] - 1.0;
            }
            lp += a * ((float) (s / 4.0) - lp);
            lp2 += a * (lp - lp2);
            double e = std::min (1.0, t / 0.45);
            if (t > sec) e *= std::exp (-(t - sec) / 0.5);
            v[i] = lp2 * (float) e;
        }
        return v;
    }

    std::vector<float> organNote (double fs, double hz, double sec)
    {
        // drawbars 16' 8' 4' 2 2/3' with a slow rotary wobble
        std::vector<float> v ((size_t) ((sec + 0.15) * fs));
        const double mult[4] = { 0.5, 1.0, 2.0, 3.0 }, amp[4] = { 0.5, 1.0, 0.45, 0.25 };
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            const double rot = 1.0 + 0.0015 * std::sin (2.0 * kPi * 0.8 * t);
            double s = 0;
            for (int k = 0; k < 4; ++k) s += amp[k] * std::sin (2.0 * kPi * hz * mult[k] * rot * t);
            double e = std::min (1.0, t / 0.03) * (0.85 + 0.15 * std::sin (2.0 * kPi * 0.8 * t));
            if (t > sec) e *= std::exp (-(t - sec) / 0.04);
            v[i] = (float) (s * e * 0.4);
        }
        return v;
    }

    std::vector<float> sub808 (double fs, double hz, double sec)
    {
        std::vector<float> v ((size_t) ((sec + 0.1) * fs));
        double ph = 0;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            ph += 2.0 * kPi * hz * (1.0 + 0.6 * std::exp (-t / 0.012)) / fs;
            double e = std::min (1.0, t / 0.003) * std::exp (-t / std::max (0.3, sec * 0.9));
            if (t > sec) e *= std::exp (-(t - sec) / 0.03);
            v[i] = (float) (std::tanh (1.8 * std::sin (ph)) * e);
        }
        return v;
    }

    std::vector<float> pluckNote (double fs, double hz, double sec)
    {
        std::vector<float> v ((size_t) ((sec + 0.3) * fs));
        double ph = 0; float lp = 0;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            ph += hz / fs; ph -= std::floor (ph);
            const double cutoff = 300.0 + 4000.0 * std::exp (-t / 0.08);
            const float a = (float) (1.0 - std::exp (-2.0 * kPi * cutoff / fs));
            lp += a * ((float) (2.0 * ph - 1.0) - lp);
            double e = std::min (1.0, t / 0.002) * std::exp (-t / 0.35);
            if (t > sec) e *= std::exp (-(t - sec) / 0.05);
            v[i] = lp * (float) e;
        }
        return v;
    }

    /** How full each section is (0..1): sparse intros / verses, full choruses. */
    float sectionLevel (SectionType t)
    {
        switch (t)
        {
            case SectionType::Intro:     return 0.3f;
            case SectionType::Verse:     return 0.55f;
            case SectionType::PreChorus: return 0.72f;
            case SectionType::Chorus:    return 1.0f;
            case SectionType::Bridge:    return 0.6f;
            case SectionType::Outro:     return 0.35f;
        }
        return 0.6f;
    }
}

std::vector<std::string> instrumentNames (ProductionStyle style)
{
    switch (style)
    {
        case ProductionStyle::Pop:     return { "AI Drums", "AI Bass", "AI Piano", "AI Synth Pad" };
        case ProductionStyle::Soul:    return { "AI Drums", "AI Bass", "AI Rhodes", "AI Organ" };
        case ProductionStyle::Classic: return { "AI Drums", "AI Bass", "AI Piano", "AI Strings" };
        case ProductionStyle::Modern:  return { "AI Beat", "AI 808", "AI Pluck", "AI Air Pad" };
    }
    return { "AI Drums", "AI Bass", "AI Keys", "AI Pad" };
}

std::vector<InstrumentStem> arrangeSong (const SongAnalysis& song, double fs, int n, const ArrangeOptions& o)
{
    std::vector<InstrumentStem> stems;
    if (song.bpm <= 0 || song.chords.empty() || n <= 0) return stems;

    std::mt19937 rng (o.seed);
    std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
    const int bpb = std::max (2, song.beatsPerBar);
    const int bars = song.numBars();
    const auto names = instrumentNames (o.style);
    const auto st = o.style;
    const bool trip = song.tripletFeel;
    const int sub = trip ? 3 : 4;   // subdivisions per beat

    // every note is placed on the tracked beats, so the band speeds up and slows down with the singer
    auto T = [&] (int bar, double beatPos) { return song.timeAtBeat ((double) bar * bpb + beatPos); };
    auto human = [&] (double t, double amount = 0.004) { return (int) std::lround ((t + uni (rng) * amount) * fs); };
    auto beatLen = [&] (int bar, double beatPos) { return T (bar, beatPos + 1.0) - T (bar, beatPos); };
    auto typeAt = [&] (int bar) { const Section* sc = song.sectionAt (bar); return sc != nullptr ? sc->type : SectionType::Verse; };
    auto levelAt = [&] (int bar)
    {
        float l = sectionLevel (typeAt (bar));
        if (song.sections.empty() && bar < (int) song.barEnergy.size()) l = 0.4f + 0.6f * song.barEnergy[(size_t) bar];
        return std::clamp (l + (o.energy - 0.6f) * 0.7f, 0.0f, 1.0f);
    };
    auto sectionStart = [&] (int bar) { const Section* sc = song.sectionAt (bar); return sc != nullptr && sc->firstBar == bar; };
    auto lastBarOfSection = [&] (int bar) { const Section* sc = song.sectionAt (bar); return sc != nullptr && bar == sc->firstBar + sc->numBars - 1; };

    // ------------------------------------------------------------ drums
    if (o.drums)
    {
        Kit kit (fs, o.seed);
        Stereo d (n);
        auto hit = [&] (const std::vector<float>& smp, int bar, double pos, float vel, float pan)
        {
            d.add (human (T (bar, pos)), smp, vel * (1.0f + 0.08f * uni (rng)), pan);
        };
        for (int b = 0; b < bars; ++b)
        {
            const float lv = levelAt (b);
            const SectionType ty = typeAt (b);
            const bool chorus = ty == SectionType::Chorus;
            const bool rising = b + 1 < bars && levelAt (b + 1) > lv + 0.1f;
            // when do drums play at all?
            bool play = true;
            if (ty == SectionType::Intro || ty == SectionType::Outro) play = st == ProductionStyle::Modern && lv > 0.25f;
            if (st == ProductionStyle::Classic) play = lv >= 0.7f;
            if (st == ProductionStyle::Soul && ty == SectionType::Verse) play = lv >= 0.45f;
            if (! play) { if (rising && st != ProductionStyle::Classic && lastBarOfSection (b)) for (int k = 0; k < sub; ++k) hit (kit.snare, b, bpb - 1 + (double) k / sub, 0.3f + 0.1f * k, -0.1f); continue; }

            if (sectionStart (b) && lv >= 0.7f) hit (kit.crash, b, 0, 0.45f, 0.3f);
            for (int q = 0; q < bpb; ++q)
            {
                const bool backbeat = q % 2 == 1;
                switch (st)
                {
                    case ProductionStyle::Pop:
                        if (! backbeat) hit (kit.kick, b, q, 1.0f, 0);
                        if (chorus && q == 2) hit (kit.kick, b, q - 0.5, 0.6f, 0);
                        if (backbeat) { hit (lv >= 0.7f ? kit.snare : kit.rim, b, q, 0.8f, 0.05f); if (chorus) hit (kit.clap, b, q, 0.5f, -0.1f); }
                        for (int k = 0; k < (lv >= 0.7f ? 2 : 1); ++k) hit (kit.hatC, b, q + k * 0.5, k == 0 ? 0.5f : 0.35f, 0.35f);
                        break;
                    case ProductionStyle::Soul:
                        if (q == 0 || (q == 2 && lv >= 0.7f)) hit (kit.kick, b, q, 0.85f, 0);
                        if (q == bpb - 1 && trip) hit (kit.kick, b, q + 2.0 / 3.0, 0.45f, 0);
                        if (backbeat) hit (lv >= 0.75f ? kit.snare : kit.rim, b, q, 0.65f, 0.05f);
                        for (int k = 0; k < sub; k += (trip ? 1 : 2)) hit (kit.hatC, b, q + (double) k / sub, k == 0 ? 0.4f : 0.25f, 0.35f);
                        break;
                    case ProductionStyle::Classic:
                        if (q == 0) hit (kit.kick, b, q, 0.7f, 0);
                        if (q == 2) hit (chorus ? kit.snare : kit.rim, b, q, 0.55f, 0.05f);
                        hit (kit.hatC, b, q, 0.25f, 0.3f);
                        break;
                    case ProductionStyle::Modern:
                        // half-time: kick on 1, clap on 3, rolling hats
                        if (q == 0) hit (kit.kick, b, q, 1.0f, 0);
                        if (q == 2 && lv >= 0.5f) { hit (kit.clap, b, q, 0.9f, 0); hit (kit.snare, b, q, 0.4f, 0.05f); }
                        if (lv >= 0.3f)
                            for (int k = 0; k < sub; ++k)
                            {
                                const bool roll = chorus && q == bpb - 1 && (b % 2 == 1);
                                hit (kit.hatC, b, q + (double) k / sub, k == 0 ? 0.45f : 0.3f, 0.3f);
                                if (roll) hit (kit.hatC, b, q + (k + 0.5) / sub, 0.25f, 0.3f);
                            }
                        break;
                }
            }
            if (rising && lastBarOfSection (b) && st != ProductionStyle::Modern)
                for (int k = 0; k < sub; ++k) hit (k < sub / 2 ? kit.snare : kit.tom, b, bpb - 1 + (double) k / sub, 0.45f + 0.1f * k, -0.2f);
        }
        d.normalise (st == ProductionStyle::Classic ? -27.0f : st == ProductionStyle::Soul ? -24.0f : -21.0f);
        stems.push_back ({ names[0], std::move (d.l), std::move (d.r), 0.0f });
    }

    // ------------------------------------------------------------ bass
    if (o.bass)
    {
        Stereo bs (n);
        for (int b = 0; b < bars; ++b)
        {
            const float lv = levelAt (b);
            if (lv < 0.35f && st != ProductionStyle::Classic) continue;
            const auto& c = song.chords[(size_t) b];
            const auto& next = song.chords[(size_t) std::min (b + 1, bars - 1)];
            const int root = 28 + ((c.root - 4) % 12 + 12) % 12;   // E1 .. D#2
            auto note = [&] (double pos, double beats, int midi, float vel)
            {
                const double len = beatLen (b, pos) * beats * 0.92;
                const auto v = st == ProductionStyle::Modern ? sub808 (fs, midiHz (midi), len) : bassNote (fs, midiHz (midi), len);
                bs.add (human (T (b, pos)), v, vel * (1.0f + 0.05f * uni (rng)), 0.0f);
            };
            switch (st)
            {
                case ProductionStyle::Pop:
                    if (lv >= 0.7f) for (int k = 0; k < bpb * 2; ++k) note (k * 0.5, 0.5, root + (k == bpb * 2 - 1 ? 12 : 0), k % 2 == 0 ? 0.9f : 0.7f);
                    else { note (0, 2, root, 0.85f); note (2, 2, root + 7, 0.75f); }
                    break;
                case ProductionStyle::Soul:
                {
                    // root, fifth, a walk-up into the next chord
                    const int target = 28 + ((next.root - 4) % 12 + 12) % 12;
                    note (0, 1.5, root, 0.9f);
                    note (1.5, 0.5, root + 7, 0.6f);
                    note (2, 1, root + (c.minor ? 3 : 4), 0.7f);
                    note (3, 1, target + (target > root ? -1 : 1), 0.65f);   // chromatic approach
                    break;
                }
                case ProductionStyle::Classic:
                    note (0, lv >= 0.7f ? 2 : (double) bpb, root, 0.8f);
                    if (lv >= 0.7f) note (2, 2, root + 7, 0.65f);
                    break;
                case ProductionStyle::Modern:
                    note (0, lv >= 0.7f ? 1.5 : (double) bpb, root, 1.0f);
                    if (lv >= 0.7f) { note (1.75, 0.75, root, 0.8f); note (3, 1, root + 12, 0.6f); }
                    break;
            }
        }
        bs.normalise (st == ProductionStyle::Modern ? -19.0f : -22.0f);
        stems.push_back ({ names[1], std::move (bs.l), std::move (bs.r), 0.0f });
    }

    // ------------------------------------------------------------ keys (piano / Rhodes / pluck)
    if (o.keys)
    {
        Stereo k (n);
        for (int b = 0; b < bars; ++b)
        {
            const float lv = levelAt (b);
            const auto& c = song.chords[(size_t) b];
            auto chordAt = [&] (double pos, double beats, float vel, bool roll)
            {
                const auto notes = voicing (c, st == ProductionStyle::Soul || st == ProductionStyle::Classic, st == ProductionStyle::Modern ? 64 : 58);
                for (size_t i = 0; i < notes.size(); ++i)
                {
                    const double off = roll ? (double) i * 0.04 : (double) i * 0.006;
                    const double len = beatLen (b, pos) * beats;
                    const double hz = midiHz (notes[i]);
                    const auto v = st == ProductionStyle::Soul ? epNote (fs, hz, len, vel) : st == ProductionStyle::Modern ? pluckNote (fs, hz, len) : pianoNote (fs, hz, len, vel);
                    k.add (human (T (b, pos) + off), v, 0.5f, -0.35f + 0.25f * (float) i);
                }
                if (st != ProductionStyle::Modern)   // left hand
                    k.add (human (T (b, pos)), pianoNote (fs, midiHz (40 + ((c.root - 4) % 12 + 12) % 12), beatLen (b, pos) * beats, vel * 0.8f), 0.45f, -0.4f);
            };
            switch (st)
            {
                case ProductionStyle::Pop:
                    if (lv >= 0.7f) for (int q = 0; q < bpb; ++q) chordAt (q, 1, q == 0 ? 0.8f : 0.6f, false);
                    else { chordAt (0, 2, 0.65f, false); chordAt (2, 2, 0.55f, false); }
                    break;
                case ProductionStyle::Soul:
                    chordAt (0, trip ? 1 : 1.5, 0.7f, false);
                    if (lv >= 0.5f) chordAt (trip ? 1.0 + 2.0 / 3.0 : 1.5, 1, 0.5f, false);
                    chordAt (2, 2, 0.6f, false);
                    break;
                case ProductionStyle::Classic:
                {
                    // flowing arpeggio across the bar
                    const auto notes = voicing (c, true, 60);
                    const int steps = bpb * (trip ? 3 : 2);
                    for (int s2 = 0; s2 < steps; ++s2)
                    {
                        const double pos = (double) s2 / (trip ? 3 : 2);
                        const int nn = notes[(size_t) (s2 % (int) notes.size())] + (s2 >= steps / 2 && lv >= 0.7f ? 12 : 0);
                        k.add (human (T (b, pos), 0.006), pianoNote (fs, midiHz (nn), beatLen (b, pos) * 1.5, 0.55f), 0.45f, -0.2f + 0.1f * (float) (s2 % 4));
                    }
                    k.add (human (T (b, 0)), pianoNote (fs, midiHz (36 + ((c.root - 0) % 12 + 12) % 12), beatLen (b, 0) * bpb, 0.6f), 0.5f, -0.3f);
                    break;
                }
                case ProductionStyle::Modern:
                    if (lv >= 0.3f)
                        for (int q = 0; q < bpb; ++q)
                            for (double off : { 0.0, 0.75 }) if (lv >= 0.7f || off == 0.0) chordAt (q + off, 0.5, 0.6f, false);
                    break;
            }
        }
        k.normalise (st == ProductionStyle::Classic ? -24.0f : -27.0f);
        stems.push_back ({ names[2], std::move (k.l), std::move (k.r), 0.0f });
    }

    // ------------------------------------------------------------ pad (synth pad / organ / strings / air)
    if (o.pad)
    {
        Stereo p (n);
        for (int b = 0; b < bars; ++b)
        {
            const float lv = levelAt (b);
            if (st == ProductionStyle::Pop && lv < 0.5f) continue;
            const auto& c = song.chords[(size_t) b];
            const auto notes = voicing (c, st == ProductionStyle::Soul, st == ProductionStyle::Classic ? 55 : 52);
            const double len = T (b + 1, 0) - T (b, 0);
            const float g = 0.25f + 0.35f * lv;
            for (size_t i = 0; i < notes.size(); ++i)
            {
                const double hz = midiHz (notes[i]);
                switch (st)
                {
                    case ProductionStyle::Soul:    p.add (human (T (b, 0)), organNote (fs, hz, len), g, -0.3f + 0.3f * (float) i); break;
                    case ProductionStyle::Classic:
                        p.add (human (T (b, 0)), stringsNote (fs, hz, len), g, -0.5f + 0.5f * (float) i);
                        if (lv >= 0.7f) p.add (human (T (b, 0)), stringsNote (fs, hz * 2.0, len), g * 0.5f, 0.4f - 0.3f * (float) i);
                        break;
                    default:
                        p.add (human (T (b, 0)), padNote (fs, hz, len, 9.0), g, -0.6f);
                        p.add (human (T (b, 0)), padNote (fs, hz, len, -7.0), g, 0.6f);
                        break;
                }
            }
        }
        p.normalise (st == ProductionStyle::Classic ? -24.0f : -28.0f);
        stems.push_back ({ names[3], std::move (p.l), std::move (p.r), 0.0f });
    }
    return stems;
}

} // namespace spasix
