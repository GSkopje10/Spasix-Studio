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

    struct Hit { int step; char inst; float vel; };   // step in 16ths within the bar
}

std::vector<InstrumentStem> arrangeSong (const SongAnalysis& song, double fs, int n, const ArrangeOptions& o)
{
    std::vector<InstrumentStem> stems;
    if (song.bpm <= 0 || song.chords.empty() || n <= 0) return stems;

    std::mt19937 rng (o.seed);
    std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
    const double beat = 60.0 / song.bpm, sixteenth = beat / 4.0, bar = song.barLength();
    const bool swing = o.style == SoundStyle::LoFi;
    auto stepTime = [&] (int b, double step)
    {
        double t = song.firstBeatSec + b * bar + step * sixteenth;
        if (swing && ((int) step % 4) == 2) t += sixteenth * 0.33;
        return t;
    };
    auto human = [&] (double t) { return (int) std::lround ((t + uni (rng) * 0.004) * fs); };
    auto energyOf = [&] (int b) { return b >= 0 && b < (int) song.barEnergy.size() ? song.barEnergy[(size_t) b] : 0.5f; };

    const int bars = (int) song.chords.size();

    // ------------------------------------------------------------ drums
    if (o.drums)
    {
        Kit kit (fs, o.seed);
        Stereo d (n);
        auto play = [&] (const std::vector<float>& s, int b, double step, float vel, float pan)
        {
            d.add (human (stepTime (b, step)), s, vel * (1.0f + 0.1f * uni (rng)), pan);
        };
        for (int b = 0; b < bars; ++b)
        {
            const bool chorus = energyOf (b) >= 0.55f;
            const bool sectionStart = b == 0 || (chorus && energyOf (b - 1) < 0.55f);
            const bool fill = (b % 8 == 7) || (b + 1 < bars && energyOf (b + 1) >= 0.55f && ! chorus);
            if (sectionStart) play (kit.crash, b, 0, 0.5f, 0.3f);

            switch (o.style)
            {
                case SoundStyle::Pop:
                    for (int s : { 0, 8 }) play (kit.kick, b, s, 1.0f, 0);
                    if (chorus || o.energy > 0.7f) play (kit.kick, b, 10, 0.7f, 0);
                    for (int s : { 4, 12 }) { play (kit.snare, b, s, 0.8f, 0.05f); if (chorus) play (kit.clap, b, s, 0.6f, -0.1f); }
                    for (int s = 0; s < 16; s += 2) play (s == 14 && chorus ? kit.hatO : kit.hatC, b, s, s % 4 == 0 ? 0.55f : 0.4f, 0.35f);
                    break;
                case SoundStyle::Ballad:
                    play (kit.kick, b, 0, 0.85f, 0);
                    if (chorus) play (kit.kick, b, 10, 0.5f, 0);
                    play (chorus ? kit.snare : kit.rim, b, 8, chorus ? 0.7f : 0.55f, 0.05f);
                    if (chorus) for (int s = 0; s < 16; s += 4) play (kit.hatC, b, s, 0.35f, 0.35f);
                    break;
                case SoundStyle::Rock:
                    for (int s : { 0, 6, 8 }) play (kit.kick, b, s, 1.0f, 0);
                    if (chorus) play (kit.kick, b, 10, 0.8f, 0);
                    for (int s : { 4, 12 }) play (kit.snare, b, s, 1.0f, 0.05f);
                    for (int s = 0; s < 16; s += 2) play (chorus ? kit.hatO : kit.hatC, b, s, chorus ? 0.35f : 0.5f, 0.35f);
                    break;
                case SoundStyle::Acoustic:
                    for (int s = 0; s < 16; ++s) play (kit.shaker, b, s, s % 2 == 0 ? 0.5f : 0.3f, 0.4f);
                    play (kit.kick, b, 0, 0.6f, 0);
                    if (chorus) play (kit.kick, b, 6, 0.45f, 0);
                    for (int s : { 4, 12 }) play (kit.rim, b, s, 0.6f, -0.1f);
                    break;
                case SoundStyle::LoFi:
                    play (kit.kick, b, 0, 0.9f, 0);
                    play (kit.kick, b, 10, 0.75f, 0);
                    for (int s : { 4, 12 }) play (kit.snare, b, s, 0.6f, 0.05f);
                    for (int s = 0; s < 16; s += 2) play (kit.hatC, b, s, s % 4 == 0 ? 0.35f : 0.22f, 0.3f);
                    break;
            }
            if (fill && o.style != SoundStyle::Acoustic && o.style != SoundStyle::LoFi)
                for (int s = 12; s < 16; ++s) play (s < 14 ? kit.snare : kit.tom, b, s, 0.5f + 0.1f * (float) (s - 12), -0.2f);
        }
        d.normalise (o.style == SoundStyle::Rock ? -19.0f : (o.style == SoundStyle::Ballad || o.style == SoundStyle::Acoustic ? -25.0f : -21.0f));
        stems.push_back ({ "AI Drums", std::move (d.l), std::move (d.r), 0.0f });
    }

    // ------------------------------------------------------------ bass
    if (o.bass)
    {
        Stereo bs (n);
        for (int b = 0; b < bars; ++b)
        {
            const auto& c = song.chords[(size_t) b];
            const int root = 28 + ((c.root - 4) % 12 + 12) % 12;   // E1 .. D#2
            const bool chorus = energyOf (b) >= 0.55f;
            struct N { int step, len, iv; };
            std::vector<N> notes;
            auto note = [&notes] (int step, int len, int iv) { notes.push_back ({ step, len, iv }); };
            switch (o.style)
            {
                case SoundStyle::Pop:      for (int s = 0; s < 16; s += 2) note (s, 2, (s == 14 && chorus) ? 12 : 0); break;
                case SoundStyle::Ballad:   note (0, 8, 0); note (8, 8, chorus ? 7 : 0); break;
                case SoundStyle::Rock:     for (int s = 0; s < 16; s += 2) note (s, 2, 0); break;
                case SoundStyle::Acoustic: note (0, 6, 0); note (8, 6, 7); break;
                case SoundStyle::LoFi:     note (0, 6, 0); note (10, 2, 12); note (12, 4, 7); break;
            }
            for (auto& nt : notes)
            {
                const auto v = bassNote (fs, midiHz (root + nt.iv), nt.len * sixteenth * 0.92);
                bs.add (human (stepTime (b, nt.step)), v, 0.9f * (1.0f + 0.06f * uni (rng)), 0.0f);
            }
        }
        bs.normalise (-22.0f);
        stems.push_back ({ "AI Bass", std::move (bs.l), std::move (bs.r), 0.0f });
    }

    // ------------------------------------------------------------ keys (electric piano)
    if (o.keys)
    {
        Stereo k (n);
        const bool sevenths = o.style == SoundStyle::LoFi || o.style == SoundStyle::Ballad;
        for (int b = 0; b < bars; ++b)
        {
            const auto& c = song.chords[(size_t) b];
            const bool chorus = energyOf (b) >= 0.55f;
            std::vector<std::pair<int, int>> hits;   // step, length
            switch (o.style)
            {
                case SoundStyle::Pop:      hits = chorus ? std::vector<std::pair<int, int>> { { 0, 3 }, { 6, 2 }, { 8, 3 }, { 14, 2 } } : std::vector<std::pair<int, int>> { { 0, 8 }, { 8, 8 } }; break;
                case SoundStyle::Ballad:   hits = { { 0, 16 } }; break;
                case SoundStyle::Rock:     hits = { { 0, 8 }, { 8, 8 } }; break;
                case SoundStyle::Acoustic: hits = { { 0, 16 } }; break;
                case SoundStyle::LoFi:     hits = { { 0, 5 }, { 6, 4 }, { 12, 4 } }; break;
            }
            const auto notes = voicing (c, sevenths, 60);
            for (auto& h : hits)
            {
                const double len = h.second * sixteenth;
                for (size_t i = 0; i < notes.size(); ++i)
                {
                    // ballads roll the chord like an arpeggio
                    const double roll = o.style == SoundStyle::Ballad ? (double) i * sixteenth * 0.5 : (double) i * 0.008;
                    k.add (human (stepTime (b, h.first) + roll), epNote (fs, midiHz (notes[i]), len, 0.7f), 0.5f, -0.3f + 0.2f * (float) i);
                }
            }
        }
        k.normalise (o.style == SoundStyle::Acoustic ? -32.0f : -27.0f);
        stems.push_back ({ "AI Keys", std::move (k.l), std::move (k.r), 0.0f });
    }

    // ------------------------------------------------------------ pad
    if (o.pad)
    {
        Stereo p (n);
        for (int b = 0; b < bars; ++b)
        {
            const auto& c = song.chords[(size_t) b];
            const bool chorus = energyOf (b) >= 0.55f;
            if (! chorus && o.style == SoundStyle::Rock) continue;
            const auto notes = voicing (c, o.style == SoundStyle::LoFi, 55);
            for (size_t i = 0; i < notes.size(); ++i)
            {
                p.add (human (stepTime (b, 0)), padNote (fs, midiHz (notes[i]), bar, 9.0), chorus ? 0.5f : 0.3f, -0.6f);
                p.add (human (stepTime (b, 0)), padNote (fs, midiHz (notes[i]), bar, -7.0), chorus ? 0.5f : 0.3f, 0.6f);
            }
        }
        p.normalise (o.style == SoundStyle::Ballad ? -26.0f : -29.0f);
        stems.push_back ({ "AI Pad", std::move (p.l), std::move (p.r), 0.0f });
    }
    return stems;
}

} // namespace spasix
