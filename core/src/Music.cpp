#include "spasix/Music.h"
#include "spasix/Analysis.h"
#include "spasix/Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>
#include <random>
#include <cstdio>

namespace spasix
{

namespace
{
    const char* pcNames[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const int majorScale[7] = { 0, 2, 4, 5, 7, 9, 11 };
    const int minorScale[7] = { 0, 2, 3, 5, 7, 8, 10 };

    void fft (std::vector<std::complex<float>>& a)
    {
        const size_t n = a.size();
        for (size_t i = 1, j = 0; i < n; ++i)
        {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap (a[i], a[j]);
        }
        for (size_t len = 2; len <= n; len <<= 1)
        {
            const double ang = -2.0 * kPi / (double) len;
            const std::complex<float> wl ((float) std::cos (ang), (float) std::sin (ang));
            for (size_t i = 0; i < n; i += len)
            {
                std::complex<float> w (1.0f, 0.0f);
                for (size_t k = 0; k < len / 2; ++k)
                {
                    const auto u = a[i + k], v = a[i + k + len / 2] * w;
                    a[i + k] = u + v;
                    a[i + k + len / 2] = u - v;
                    w *= wl;
                }
            }
        }
    }

    /** Magnitude spectra of hann-windowed frames. */
    std::vector<std::vector<float>> spectra (const std::vector<float>& x, int size, int hop)
    {
        std::vector<std::vector<float>> out;
        std::vector<float> win ((size_t) size);
        for (int i = 0; i < size; ++i) win[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * kPi * i / size);
        std::vector<std::complex<float>> buf ((size_t) size);
        for (size_t start = 0; start + (size_t) size <= x.size(); start += (size_t) hop)
        {
            for (int i = 0; i < size; ++i) buf[(size_t) i] = { x[start + (size_t) i] * win[(size_t) i], 0.0f };
            fft (buf);
            std::vector<float> mag ((size_t) size / 2);
            for (size_t k = 0; k < mag.size(); ++k) mag[k] = std::abs (buf[k]);
            out.push_back (std::move (mag));
        }
        return out;
    }

    bool inScale (int pc, int root, bool minor)
    {
        const int* sc = minor ? minorScale : majorScale;
        for (int i = 0; i < 7; ++i) if ((root + sc[i]) % 12 == pc) return true;
        return false;
    }
}

std::string Chord::name() const { return std::string (pcNames[((root % 12) + 12) % 12]) + (minor ? "m" : ""); }

std::string SongAnalysis::keyName() const { return std::string (pcNames[keyRoot]) + (keyMinor ? " minor" : " major"); }

const char* toString (SectionType t)
{
    switch (t)
    {
        case SectionType::Intro:     return "Intro";
        case SectionType::Verse:     return "Verse";
        case SectionType::PreChorus: return "Pre-Chorus";
        case SectionType::Chorus:    return "Chorus";
        case SectionType::Bridge:    return "Bridge";
        case SectionType::Outro:     return "Outro";
    }
    return "";
}

std::string Section::name() const
{
    const bool numbered = type == SectionType::Verse || type == SectionType::Chorus || type == SectionType::PreChorus;
    return std::string (toString (type)) + (numbered ? " " + std::to_string (number) : std::string());
}

double SongAnalysis::timeAtBeat (double beat) const
{
    if (beats.size() < 2)
    {
        const double period = bpm > 0 ? 60.0 / bpm : 0.5;
        return firstBeatSec + beat * period;
    }
    const double last = (double) beats.size() - 1.0;
    if (beat <= 0) return beats[0] + beat * (beats[1] - beats[0]);
    if (beat >= last) return beats.back() + (beat - last) * (beats.back() - beats[beats.size() - 2]);
    const size_t i = (size_t) beat;
    const double f = beat - (double) i;
    return beats[i] + f * (beats[i + 1] - beats[i]);
}

const Section* SongAnalysis::sectionAt (int bar) const
{
    for (auto& sc : sections) if (bar >= sc.firstBar && bar < sc.firstBar + sc.numBars) return &sc;
    return nullptr;
}

int SongAnalysis::barAt (double sec) const
{
    const int bars = numBars();
    for (int b = bars - 1; b >= 0; --b) if (sec >= barStart (b)) return b;
    return 0;
}

// ======================================================================= song analysis

namespace
{
    /** Onset strength (log spectral flux, slow trend removed), normalised. */
    std::vector<float> onsetEnvelope (const std::vector<float>& mono, double fs, double& envRate)
    {
        const int hop = std::max (128, (int) std::lround (fs / 94.0));
        envRate = fs / hop;
        const auto sp = spectra (mono, 1024, hop);
        std::vector<float> env (sp.size(), 0.0f);
        for (size_t f = 1; f < sp.size(); ++f)
        {
            float flux = 0;
            for (size_t k = 2; k < sp[f].size(); ++k)
            {
                const float d = std::log1p (sp[f][k]) - std::log1p (sp[f - 1][k]);
                if (d > 0) flux += d;
            }
            env[f] = flux;
        }
        // remove the slow trend (centred half-second average) so only onsets remain
        std::vector<double> prefix (env.size() + 1, 0.0);
        for (size_t i = 0; i < env.size(); ++i) prefix[i + 1] = prefix[i] + env[i];
        std::vector<float> out (env.size(), 0.0f);
        const long half = std::max (1L, (long) (envRate * 0.25));
        for (long i = 0; i < (long) env.size(); ++i)
        {
            const long a = std::max (0L, i - half), b = std::min ((long) env.size(), i + half + 1);
            out[(size_t) i] = std::max (0.0f, env[(size_t) i] - (float) ((prefix[(size_t) b] - prefix[(size_t) a]) / (double) (b - a)));
        }
        double m = 0, v = 0;
        for (float x : out) m += x;
        m /= std::max<size_t> (1, out.size());
        for (float x : out) v += (x - m) * (x - m);
        const float sd = (float) std::sqrt (v / std::max<size_t> (1, out.size())) + 1e-9f;
        for (auto& x : out) x /= sd;
        return out;
    }

    /** Periodicity of the onset envelope. Each tempo also collects its double / triple / quadruple periods,
        so the real pulse beats impostors at odd ratios like 4:3. */
    struct TempoScorer
    {
        std::vector<double> ac;
        double envRate = 94.0;
        int maxLag = 0;

        TempoScorer (const std::vector<float>& env, double rate) : envRate (rate)
        {
            maxLag = std::min ((int) env.size() - 1, (int) (envRate * 60.0 / 40.0 * 4.0) + 2);
            if (maxLag < 8) return;
            double mean = 0;
            for (float x : env) mean += x;
            mean /= (double) env.size();
            ac.assign ((size_t) maxLag + 1, 0.0);
            for (int l = 0; l <= maxLag; ++l)
            {
                double a = 0;
                for (size_t i = (size_t) l; i < env.size(); ++i) a += (env[i] - mean) * (env[i - (size_t) l] - mean);
                ac[(size_t) l] = a / (double) env.size();
            }
        }
        double A (double L) const
        {
            const int i = (int) L;
            if (i < 0 || i + 1 > maxLag) return 0.0;
            const double f = L - i;
            return ac[(size_t) i] * (1.0 - f) + ac[(size_t) i + 1] * f;
        }
        double score (double bpm) const
        {
            if (ac.empty()) return 0.0;
            const double L = envRate * 60.0 / bpm;
            // every multiple of the real beat period lines up with onsets; an impostor only matches some of them
            const double duple = A (L) + 0.5 * A (2 * L) + 0.33 * A (3 * L) + 0.25 * A (4 * L) + 0.25 * A (L / 2);
            const double triple = A (L) + 0.5 * A (3 * L) + 0.25 * A (L / 3);
            return std::max (duple, triple);
        }
        double best (double centreBpm, double octaves) const
        {
            double bestScore = -1e300, bestBpm = centreBpm;
            for (double bpm = 50.0; bpm <= 180.0; bpm += 0.5)
            {
                const double sc = score (bpm) * prior (bpm, centreBpm, octaves);
                if (sc > bestScore) { bestScore = sc; bestBpm = bpm; }
            }
            return bestBpm;
        }
        static double prior (double bpm, double centre, double octaves) { return std::exp (-0.5 * std::pow (std::log2 (bpm / centre) / octaves, 2.0)); }
    };

    /** Dynamic-programming beat tracker (Ellis 2007): beats land on onsets while the spacing stays close to the tempo,
        so a live performance that speeds up and slows down is followed beat by beat. */
    std::vector<double> trackBeats (const std::vector<float>& env, double envRate, double bpm)
    {
        const double P = envRate * 60.0 / bpm;
        const int n = (int) env.size();
        std::vector<double> score (env.begin(), env.end());
        std::vector<int> back ((size_t) n, -1);
        const int lo = std::max (1, (int) std::lround (P * 0.5)), hi = (int) std::lround (P * 2.0);
        const double alpha = 100.0;
        for (int t = lo; t < n; ++t)
        {
            double best = -1e300; int arg = -1;
            for (int tau = std::max (0, t - hi); tau <= t - lo; ++tau)
            {
                const double d = std::log ((t - tau) / P);
                const double v = score[(size_t) tau] - alpha * d * d;
                if (v > best) { best = v; arg = tau; }
            }
            if (arg >= 0) { score[(size_t) t] = env[(size_t) t] + best; back[(size_t) t] = arg; }
        }
        int t = std::max (0, n - (int) P);
        for (int i = t; i < n; ++i) if (score[(size_t) i] > score[(size_t) t]) t = i;
        std::vector<double> beats;
        for (; t >= 0; t = back[(size_t) t]) { beats.push_back (t / envRate); if (back[(size_t) t] < 0) break; }
        std::reverse (beats.begin(), beats.end());
        return beats;
    }

    double cosine (const std::array<double, 12>& a, const std::array<double, 12>& b)
    {
        double ab = 0, aa = 0, bb = 0;
        for (size_t i = 0; i < 12; ++i) { ab += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
        return aa > 0 && bb > 0 ? ab / std::sqrt (aa * bb) : 0.0;
    }

    /** Verse / chorus / bridge from repetition (chroma of 4-bar phrases) and energy. */
    void detectSections (SongAnalysis& s, const std::vector<std::array<double, 12>>& chroma)
    {
        s.sections.clear();
        const int bars = s.numBars();
        if (bars <= 0) return;
        const int phraseLen = 4;
        const int phrases = (bars + phraseLen - 1) / phraseLen;

        std::vector<float> energy ((size_t) phrases, 0.0f);
        for (int p = 0; p < phrases; ++p)
        {
            int cnt = 0;
            for (int b = p * phraseLen; b < std::min (bars, (p + 1) * phraseLen); ++b) { energy[(size_t) p] += s.barEnergy[(size_t) b]; ++cnt; }
            energy[(size_t) p] /= (float) std::max (1, cnt);
        }
        auto phraseSim = [&] (int p, int q)
        {
            double sum = 0; int cnt = 0;
            for (int k = 0; k < phraseLen; ++k)
            {
                const int a = p * phraseLen + k, b = q * phraseLen + k;
                if (a >= bars || b >= bars) break;
                sum += cosine (chroma[(size_t) a], chroma[(size_t) b]);
                ++cnt;
            }
            return cnt > 0 ? sum / cnt : 0.0;
        };

        // group phrases that repeat (same chord pattern) under one label
        std::vector<std::vector<double>> sim ((size_t) phrases, std::vector<double> ((size_t) phrases, 0.0));
        std::vector<double> all;
        for (int p = 0; p < phrases; ++p)
            for (int q = 0; q < phrases; ++q)
            {
                sim[(size_t) p][(size_t) q] = phraseSim (p, q);
                if (p < q) all.push_back (sim[(size_t) p][(size_t) q]);
            }
        std::sort (all.begin(), all.end());
        // "the same" is relative: the top quarter of similarities in this song, and never below 0.85
        const double same = all.empty() ? 1.0 : std::max (0.85, all[(size_t) (all.size() * 0.75)]);
        std::vector<int> label ((size_t) phrases, -1);
        int labels = 0;
        for (int p = 0; p < phrases; ++p)
        {
            double best = same; int bestQ = -1;
            for (int q = 0; q < p; ++q) if (sim[(size_t) p][(size_t) q] >= best) { best = sim[(size_t) p][(size_t) q]; bestQ = q; }
            label[(size_t) p] = bestQ >= 0 ? label[(size_t) bestQ] : labels++;
        }

        std::vector<float> sorted (energy);
        std::sort (sorted.begin(), sorted.end());
        const float median = sorted[sorted.size() / 2];

        // chorus: among the parts that come back, the one with the most energy (it usually also comes back the most)
        std::vector<SectionType> type ((size_t) phrases, SectionType::Verse);
        int chorusLabel = -1; double chorusScore = -1;
        for (int l = 0; l < labels; ++l)
        {
            float e = 0; int cnt = 0, firstAt = -1;
            for (int p = 0; p < phrases; ++p) if (label[(size_t) p] == l) { e += energy[(size_t) p]; ++cnt; if (firstAt < 0) firstAt = p; }
            if (cnt < 2 || firstAt == 0) continue;   // a song rarely opens on its chorus
            const double score = e / cnt + 0.08 * std::min (cnt, 4);
            if (score > chorusScore) { chorusScore = score; chorusLabel = l; }
        }
        if (chorusLabel >= 0)
        {
            for (int p = 0; p < phrases; ++p) if (label[(size_t) p] == chorusLabel) type[(size_t) p] = SectionType::Chorus;
        }
        else if (phrases > 2)
        {
            const float loud = sorted[(size_t) std::min<size_t> (sorted.size() - 1, (size_t) (sorted.size() * 0.7))];
            for (int p = 1; p < phrases; ++p) if (energy[(size_t) p] >= loud) type[(size_t) p] = SectionType::Chorus;
        }
        // intro / outro: quiet edges
        if (phrases >= 4 && energy[0] < median * 0.8f && type[0] != SectionType::Chorus) type[0] = SectionType::Intro;
        if (phrases >= 4 && energy[(size_t) phrases - 1] < median && type[(size_t) phrases - 1] != SectionType::Chorus) type[(size_t) phrases - 1] = SectionType::Outro;
        // bridge: a one-off phrase late in the song that isn't a chorus
        for (int p = phrases * 6 / 10; p < phrases - 1; ++p)
        {
            int count = 0;
            for (int q = 0; q < phrases; ++q) if (label[(size_t) q] == label[(size_t) p]) ++count;
            if (count == 1 && type[(size_t) p] == SectionType::Verse && p > 0 && type[(size_t) p - 1] == SectionType::Chorus) { type[(size_t) p] = SectionType::Bridge; break; }
        }
        // pre-chorus: a verse phrase that leads into a chorus and builds up
        for (int p = 1; p + 1 < phrases; ++p)
            if (type[(size_t) p] == SectionType::Verse && type[(size_t) p + 1] == SectionType::Chorus && type[(size_t) p - 1] == SectionType::Verse
                && energy[(size_t) p] > energy[(size_t) p - 1] + 0.1f)
                type[(size_t) p] = SectionType::PreChorus;

        // merge phrases into sections and number them
        int counts[6] = {};
        for (int p = 0; p < phrases; ++p)
        {
            const int firstBar = p * phraseLen, len = std::min (phraseLen, bars - firstBar);
            if (! s.sections.empty() && s.sections.back().type == type[(size_t) p]) { s.sections.back().numBars += len; continue; }
            Section sc;
            sc.type = type[(size_t) p];
            sc.firstBar = firstBar;
            sc.numBars = len;
            sc.number = ++counts[(int) sc.type];
            s.sections.push_back (sc);
        }
    }
}

SongAnalysis analyseSong (const std::vector<const float*>& tracks, int n, double fs, double knownBpm, int beatsPerBar, double tempoHint)
{
    SongAnalysis s;
    s.beatsPerBar = beatsPerBar;
    s.durationSec = n / fs;
    if (tracks.empty() || n < (int) fs) { s.bpm = knownBpm > 0 ? knownBpm : 90; return s; }

    std::vector<float> mono ((size_t) n, 0.0f);
    for (auto* t : tracks) for (int i = 0; i < n; ++i) mono[(size_t) i] += t[i] / (float) tracks.size();

    double envRate = 94.0;
    const auto env = onsetEnvelope (mono, fs, envRate);
    auto envAt = [&] (double sec)
    {
        const long i = std::lround (sec * envRate);
        float m = 0;
        for (long k = i - 1; k <= i + 1; ++k) if (k >= 0 && k < (long) env.size()) m = std::max (m, env[(size_t) k]);
        return m;
    };

    // ---- chroma frames (for downbeats, chords, sections)
    const int csize = 8192, chop = 2048;
    const auto csp = spectra (mono, csize, chop);
    const double binHz = fs / csize;
    std::vector<std::array<double, 12>> frameChroma (csp.size(), std::array<double, 12> {});
    std::vector<double> frameEnergy (csp.size(), 0.0);
    for (size_t f = 0; f < csp.size(); ++f)
        for (size_t k = (size_t) (55.0 / binHz); k < csp[f].size() && k * binHz < 2000.0; ++k)
        {
            const double hz = k * binHz;
            const int pc = ((int) std::lround (69.0 + 12.0 * std::log2 (hz / 440.0)) % 12 + 12) % 12;
            frameChroma[f][(size_t) pc] += std::sqrt (csp[f][k]);
            frameEnergy[f] += csp[f][k] * csp[f][k];
        }
    auto chromaBetween = [&] (double t0, double t1)
    {
        std::array<double, 12> c {};
        for (size_t f = 0; f < csp.size(); ++f)
        {
            const double t = (f * chop + csize * 0.5) / fs;
            if (t >= t0 && t < t1) for (size_t k = 0; k < 12; ++k) c[k] += frameChroma[f][k];
        }
        return c;
    };

    // ---- beats
    if (knownBpm > 0)
    {
        s.bpm = knownBpm;
        s.firstBeatSec = 0.0;   // recorded against the click from the first beat
        for (double t = 0; t < s.durationSec + 60.0 / knownBpm; t += 60.0 / knownBpm) s.beats.push_back (t);
    }
    else
    {
        const TempoScorer scorer (env, envRate);
        double bpm = tempoHint > 0 ? scorer.best (tempoHint, 0.12) : scorer.best (95.0, 1.0);
        auto beats = trackBeats (env, envRate, bpm);

        // metrical level: the real beat is periodic across the whole song AND lands on the accented onsets.
        // Compare the tempo with its half (eighth notes counted as beats) and two thirds (12/8 counted in pairs).
        if (tempoHint <= 0 && beats.size() > 16)
        {
            auto salience = [&] (const std::vector<double>& b)
            {
                double sum = 0;
                for (double t : b) sum += envAt (t);
                return b.empty() ? 0.0 : sum / (double) b.size();
            };
            auto total = [&] (double t, const std::vector<double>& b)
            {
                // periodicity alone favours the fastest steady pulse (eighth notes); how hard the beats hit decides
                return std::sqrt (std::max (0.0, scorer.score (t))) * std::pow (salience (b), 1.5) * TempoScorer::prior (t, 95.0, 1.0);
            };
            double bestTotal = total (bpm, beats) * 1.05;   // the first choice wins ties
            for (double f : { 0.5, 2.0 / 3.0 })
            {
                if (bpm * f < 50.0) continue;
                const double cand = scorer.best (bpm * f, 0.05);
                auto b = trackBeats (env, envRate, cand);
                const double tt = total (cand, b);
                if (tt > bestTotal) { bestTotal = tt; bpm = cand; beats = std::move (b); }
            }
        }
        if (beats.size() < 4) { const double p = 60.0 / bpm; beats.clear(); for (double t = 0; t < s.durationSec; t += p) beats.push_back (t); }

        // feel: are the beats split in three (12/8, soul, shuffle) or in two?
        double trip = 0, duo = 0;
        for (size_t i = 0; i + 1 < beats.size(); ++i)
        {
            const double a = beats[i], d = beats[i + 1] - a;
            trip += envAt (a + d / 3.0) + envAt (a + 2.0 * d / 3.0);
            duo += envAt (a + d / 2.0) + 0.5 * (envAt (a + d / 4.0) + envAt (a + 3.0 * d / 4.0));
        }
        s.tripletFeel = trip > duo * 1.15;

        // downbeat: chords change on the "one" - pick the phase with the most harmonic change (plus accents)
        std::vector<double> novelty (beats.size(), 0.0);
        for (size_t i = 2; i + 2 < beats.size(); ++i)
            novelty[i] = 1.0 - cosine (chromaBetween (beats[i - 2], beats[i]), chromaBetween (beats[i], beats[i + 2]));
        int bestPhase = 0; double bestScore = -1;
        for (int ph = 0; ph < beatsPerBar; ++ph)
        {
            double sc = 0; int cnt = 0;
            for (size_t i = (size_t) ph; i < beats.size(); i += (size_t) beatsPerBar) { sc += novelty[i] + 0.15 * envAt (beats[i]); ++cnt; }
            sc /= std::max (1, cnt);
            if (sc > bestScore) { bestScore = sc; bestPhase = ph; }
        }
        // complete the pickup bar so bar 0 starts on a downbeat
        std::vector<double> grid (beats.begin() + bestPhase, beats.end());
        const double p0 = beats.size() > 1 ? beats[1] - beats[0] : 60.0 / bpm;
        while (! grid.empty() && grid.front() > 0.05)
        {
            std::vector<double> pre;
            for (int k = beatsPerBar; k >= 1; --k) pre.push_back (grid.front() - k * p0);
            grid.insert (grid.begin(), pre.begin(), pre.end());
            if (grid.front() <= 0.05) break;
        }
        // keep bar 0 the first bar that actually has music in it
        while (grid.size() > (size_t) beatsPerBar && grid[(size_t) beatsPerBar] <= 0.0) grid.erase (grid.begin(), grid.begin() + beatsPerBar);
        s.beats = grid;
        std::vector<double> ibi;
        for (size_t i = 1; i < beats.size(); ++i) ibi.push_back (beats[i] - beats[i - 1]);
        std::sort (ibi.begin(), ibi.end());
        s.bpm = ibi.empty() ? bpm : std::round (600.0 / ibi[ibi.size() / 2]) / 10.0;
        s.firstBeatSec = s.beats.empty() ? 0.0 : s.beats.front();
    }

    // ---- bars
    int bars = 0;
    while (s.barStart (bars) < s.durationSec - 0.5) ++bars;
    bars = std::max (1, bars);

    std::vector<std::array<double, 12>> chroma ((size_t) bars, std::array<double, 12> {});
    std::array<double, 12> total {};
    std::vector<double> barRms ((size_t) bars, 0.0);
    for (size_t f = 0; f < csp.size(); ++f)
    {
        const double t = (f * chop + csize * 0.5) / fs;
        int bar = -1;
        for (int b = 0; b < bars; ++b) if (t >= s.barStart (b) && t < s.barStart (b + 1)) { bar = b; break; }
        if (bar < 0) continue;
        for (size_t k = 0; k < 12; ++k) { chroma[(size_t) bar][k] += frameChroma[f][k]; total[k] += frameChroma[f][k]; }
        barRms[(size_t) bar] += frameEnergy[f];
    }

    // ---- key (Krumhansl-Schmuckler)
    {
        const double maj[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
        const double minr[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
        auto corr = [&] (const double* prof, int root)
        {
            double mx = 0, my = 0;
            for (int i = 0; i < 12; ++i) { mx += total[(size_t) ((i + root) % 12)]; my += prof[i]; }
            mx /= 12; my /= 12;
            double num = 0, dx = 0, dy = 0;
            for (int i = 0; i < 12; ++i)
            {
                const double a = total[(size_t) ((i + root) % 12)] - mx, b = prof[i] - my;
                num += a * b; dx += a * a; dy += b * b;
            }
            return dx > 0 && dy > 0 ? num / std::sqrt (dx * dy) : 0.0;
        };
        double best = -2, second = -2;
        for (int r = 0; r < 12; ++r)
            for (int m = 0; m < 2; ++m)
            {
                const double c = corr (m ? minr : maj, r);
                if (c > best) { second = best; best = c; s.keyRoot = r; s.keyMinor = m == 1; }
                else if (c > second) second = c;
            }
        s.keyConfidence = (float) std::clamp ((best - second) * 5.0 + best * 0.5, 0.0, 1.0);
    }

    // ---- chords per bar (triad templates, diatonic chords preferred, sticky)
    Chord prev { s.keyRoot, s.keyMinor, 0, 0 };
    for (int b = 0; b < bars; ++b)
    {
        auto& c = chroma[(size_t) b];
        const double norm = std::sqrt (std::inner_product (c.begin(), c.end(), c.begin(), 0.0));
        Chord best = prev;
        double bestScore = -1;
        if (norm > 0)
            for (int r = 0; r < 12; ++r)
                for (int m = 0; m < 2; ++m)
                {
                    const int third = (r + (m ? 3 : 4)) % 12, fifth = (r + 7) % 12;
                    double score = (c[(size_t) r] * 1.0 + c[(size_t) third] * 0.85 + c[(size_t) fifth] * 0.7) / (norm * 1.53);
                    if (inScale (r, s.keyRoot, s.keyMinor) && inScale (third, s.keyRoot, s.keyMinor) && inScale (fifth, s.keyRoot, s.keyMinor)) score += 0.08;
                    if (r == prev.root && (m == 1) == prev.minor) score += 0.04;   // harmony tends to hold
                    if (score > bestScore) { bestScore = score; best = { r, m == 1, 0, 0 }; }
                }
        best.startSec = s.barStart (b);
        best.endSec = s.barStart (b + 1);
        s.chords.push_back (best);
        prev = best;
    }

    // ---- energy per bar (per second, so short and long bars compare)
    {
        for (int b = 0; b < bars; ++b) barRms[(size_t) b] /= std::max (0.1, s.barStart (b + 1) - s.barStart (b));
        std::vector<double> sorted (barRms);
        std::sort (sorted.begin(), sorted.end());
        const double lo = sorted[(size_t) (sorted.size() * 0.1)], hi = sorted[(size_t) std::min (sorted.size() - 1, (size_t) (sorted.size() * 0.9))];
        for (double e : barRms)
        {
            // dB scale: a chorus is a few dB louder, not ten times
            const double d = 10.0 * std::log10 ((e + 1e-12) / (lo + 1e-12)), range = 10.0 * std::log10 ((hi + 1e-12) / (lo + 1e-12));
            s.barEnergy.push_back (range > 0.5 ? (float) std::clamp (d / range, 0.0, 1.0) : 0.5f);
        }
    }

    detectSections (s, chroma);
    return s;
}

// ======================================================================= centre (vocal) extraction

std::vector<float> extractCentre (const float* left, const float* right, int n, double fs)
{
    std::vector<float> out ((size_t) n, 0.0f), norm ((size_t) n, 0.0f);
    const int N = 2048, hop = 512;
    std::vector<float> win ((size_t) N);
    for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * kPi * i / N);
    std::vector<std::complex<float>> L ((size_t) N), R ((size_t) N), C ((size_t) N);
    const double binHz = fs / N;
    for (int start = -N + hop; start < n; start += hop)
    {
        for (int i = 0; i < N; ++i)
        {
            const int k = start + i;
            const float w = win[(size_t) i];
            L[(size_t) i] = { k >= 0 && k < n ? left[k] * w : 0.0f, 0.0f };
            R[(size_t) i] = { k >= 0 && k < n ? right[k] * w : 0.0f, 0.0f };
        }
        fft (L); fft (R);
        for (int b = 0; b <= N / 2; ++b)
        {
            const auto l = L[(size_t) b], r = R[(size_t) b];
            const float el = std::norm (l), er = std::norm (r);
            const float sim = el + er > 1e-12f ? 2.0f * std::abs (l * std::conj (r)) / (el + er) : 0.0f;   // 1 = identical in both sides
            const double hz = b * binHz;
            const float band = hz < 90.0 ? 0.0f : hz < 150.0 ? (float) ((hz - 90.0) / 60.0) : hz > 9000.0 ? 0.3f : 1.0f;
            const float mask = std::pow (std::clamp (sim, 0.0f, 1.0f), 6.0f) * band;
            C[(size_t) b] = 0.5f * (l + r) * mask;
            if (b > 0 && b < N / 2) C[(size_t) (N - b)] = std::conj (C[(size_t) b]);
        }
        // inverse FFT via conjugation
        for (auto& c : C) c = std::conj (c);
        fft (C);
        for (int i = 0; i < N; ++i)
        {
            const int k = start + i;
            if (k < 0 || k >= n) continue;
            const float w = win[(size_t) i];
            out[(size_t) k] += std::conj (C[(size_t) i]).real() / (float) N * w;
            norm[(size_t) k] += w * w;
        }
    }
    for (size_t i = 0; i < out.size(); ++i) if (norm[i] > 1e-3f) out[i] /= norm[i];
    return out;
}

// ======================================================================= PSOLA

std::vector<float> shiftVoice (const float* x, int n, double fs, const std::vector<float>& semis, double frameSec)
{
    std::vector<float> out ((size_t) n, 0.0f), norm ((size_t) n, 0.0f);
    if (n <= 0) return out;

    const auto pitch = trackPitch (x, n, fs, 70.0f, 900.0f);
    auto f0At = [&] (double t) -> float
    {
        if (pitch.empty()) return 0.0f;
        const double step = pitch.size() > 1 ? pitch[1].timeSec - pitch[0].timeSec : 0.01;
        const long i = std::lround ((t - pitch[0].timeSec) / step);
        if (i < 0 || i >= (long) pitch.size()) return 0.0f;
        const auto& f = pitch[(size_t) i];
        return f.confidence > 0.6f ? f.hz : 0.0f;
    };
    auto semiAt = [&] (double t) -> float
    {
        const long i = std::lround (t / frameSec);
        return i >= 0 && i < (long) semis.size() ? semis[(size_t) i] : 0.0f;
    };

    // analysis marks: one per pitch period on voiced parts (locked to waveform peaks), 5 ms otherwise
    struct Mark { int pos, period; bool voiced; };
    std::vector<Mark> marks;
    const int unvoicedStep = (int) (0.005 * fs);
    for (int t = 0; t < n; )
    {
        const float f0 = f0At (t / fs);
        if (f0 > 0)
        {
            const int P = std::max (16, (int) std::lround (fs / f0));
            int best = t;
            const int r = P / 5;
            for (int k = std::max (0, t - r); k < std::min (n, t + r); ++k) if (x[k] > x[best]) best = k;
            if (! marks.empty() && best <= marks.back().pos) best = marks.back().pos + P;
            if (best >= n) break;
            marks.push_back ({ best, P, true });
            t = best + P;
        }
        else
        {
            marks.push_back ({ t, unvoicedStep, false });
            t += unvoicedStep;
        }
    }
    if (marks.empty()) return std::vector<float> (x, x + n);

    // synthesis: re-space the grains by the pitch ratio, always taking the nearest analysis grain
    size_t k = 0;
    double ts = marks[0].pos;
    while (ts < n)
    {
        while (k + 1 < marks.size() && std::abs (marks[k + 1].pos - ts) <= std::abs (marks[k].pos - ts)) ++k;
        const Mark& m = marks[k];
        const int P = m.period;
        const float ratio = m.voiced ? std::pow (2.0f, semiAt (ts / fs) / 12.0f) : 1.0f;
        const int centre = (int) std::lround (ts);
        for (int j = -P; j < P; ++j)
        {
            const int src = m.pos + j, dst = centre + j;
            if (src < 0 || src >= n || dst < 0 || dst >= n) continue;
            const float w = 0.5f + 0.5f * (float) std::cos (kPi * j / P);
            out[(size_t) dst] += x[src] * w;
            norm[(size_t) dst] += w;
        }
        ts += m.voiced ? P / ratio : P;
    }
    for (size_t i = 0; i < out.size(); ++i) if (norm[i] > 0.15f) out[i] /= norm[i]; else out[i] = norm[i] > 0 ? out[i] / 0.15f : 0.0f;
    return out;
}

// ======================================================================= styles + backing vocal plan

const char* toString (ProductionStyle st)
{
    switch (st)
    {
        case ProductionStyle::Pop:     return "Pop";
        case ProductionStyle::Soul:    return "Soul";
        case ProductionStyle::Classic: return "Classic";
        case ProductionStyle::Modern:  return "Modern";
    }
    return "";
}

const char* describe (ProductionStyle st)
{
    switch (st)
    {
        case ProductionStyle::Pop:     return "Bright and catchy: punchy drums, driving bass, piano / keys, doubled and harmonised choruses.";
        case ProductionStyle::Soul:    return "Warm and live: soft groove, Rhodes and organ, walking bass, gospel-style stacked harmonies and answers.";
        case ProductionStyle::Classic: return "Timeless ballad: piano and strings, drums only when it lifts, one elegant harmony in the chorus.";
        case ProductionStyle::Modern:  return "Today's radio: half-time beat, deep 808 bass, airy synths, tight vocal stacks and ad-lib echoes.";
    }
    return "";
}

BackingVocalPlan suggestBackingVocals (const SongAnalysis& song, ProductionStyle style)
{
    BackingVocalPlan plan;
    int choruses = 0;
    for (auto& sc : song.sections) if (sc.type == SectionType::Chorus) ++choruses;

    for (auto& sc : song.sections)
    {
        SectionVocals v;
        std::string why;
        const bool lastChorus = sc.type == SectionType::Chorus && sc.number == choruses && choruses > 1;
        switch (sc.type)
        {
            case SectionType::Intro:
                why = "Intro: let the song breathe - no backing vocals.";
                break;
            case SectionType::Verse:
                if (style == ProductionStyle::Soul)        { v.echoes = true;  why = "Verse: soul call-and-response - the ends of your lines answered in harmony."; }
                else if (style == ProductionStyle::Modern) { v.doubles = true; why = "Verse: a tight double under you, the modern stacked sound."; }
                else if (style == ProductionStyle::Pop && sc.number > 1) { v.doubles = true; why = "Verse " + std::to_string (sc.number) + ": a light double so the second verse grows."; }
                else why = "Verse: just you - the story needs to be clear.";
                break;
            case SectionType::PreChorus:
                v.harmonyHigh = true;
                if (style == ProductionStyle::Modern) v.octaveLow = true;
                why = "Pre-chorus: a harmony comes in to build up to the chorus.";
                break;
            case SectionType::Chorus:
                switch (style)
                {
                    case ProductionStyle::Pop:     v.doubles = v.harmonyHigh = true; v.harmonyLow = lastChorus;
                                                   why = "Chorus: doubled lead + harmony above" + std::string (lastChorus ? " + harmony below for the big last chorus." : "."); break;
                    case ProductionStyle::Soul:    v.harmonyHigh = v.harmonyLow = true; v.octaveLow = lastChorus;
                                                   why = "Chorus: gospel-style three-part harmony" + std::string (lastChorus ? ", plus a low octave for the final lift." : "."); break;
                    case ProductionStyle::Classic: v.harmonyHigh = true; v.octaveLow = lastChorus;
                                                   why = "Chorus: one elegant harmony above" + std::string (lastChorus ? ", deepened by a low octave at the end." : "."); break;
                    case ProductionStyle::Modern:  v.doubles = v.harmonyHigh = v.octaveLow = true;
                                                   why = "Chorus: full stack - doubles, harmony and a low octave."; break;
                }
                break;
            case SectionType::Bridge:
                if (style == ProductionStyle::Classic) { v.harmonyLow = true; why = "Bridge: a soft harmony below for a different colour."; }
                else if (style == ProductionStyle::Soul) { v.harmonyHigh = v.harmonyLow = true; why = "Bridge: the choir stays with you."; }
                else { v.echoes = true; why = "Bridge: echoes answer your lines to change the feel."; }
                break;
            case SectionType::Outro:
                if (style == ProductionStyle::Soul || style == ProductionStyle::Modern) { v.echoes = true; why = "Outro: echoes as the song fades."; }
                else why = "Outro: just you to close.";
                break;
        }
        plan.sections.push_back (v);
        plan.reasons.push_back (why);
    }
    if (song.sections.empty())
    {
        SectionVocals v; v.doubles = v.harmonyHigh = true;
        plan.sections.push_back (v);
        plan.reasons.push_back ("Short idea: doubles and a harmony throughout.");
    }
    return plan;
}

// ======================================================================= backing vocals

std::vector<VocalStem> makeBackingVocals (const float* lead, int n, double fs, const SongAnalysis& song, const BackingVocalPlan& plan)
{
    std::vector<VocalStem> stems;
    if (n <= 0) return stems;

    const double frameSec = 0.01;
    const auto pitch = trackPitch (lead, n, fs, 70.0f, 900.0f);
    const int frames = (int) (n / fs / frameSec) + 1;
    const int* scale = song.keyMinor ? minorScale : majorScale;

    // ---- which part sings where: the section of every sample (sections cover bars; before / after them use the nearest)
    auto partOn = [&] (double t, int part) -> bool
    {
        int idx = 0;
        if (! song.sections.empty())
        {
            const int bar = song.barAt (t);
            idx = (int) song.sections.size() - 1;
            for (int i = 0; i < (int) song.sections.size(); ++i)
                if (bar < song.sections[(size_t) i].firstBar + song.sections[(size_t) i].numBars) { idx = i; break; }
        }
        if (idx < 0 || idx >= (int) plan.sections.size()) return false;
        const auto& v = plan.sections[(size_t) idx];
        switch (part)
        {
            case 0: return v.doubles;
            case 1: return v.harmonyHigh;
            case 2: return v.harmonyLow;
            case 3: return v.octaveLow;
            case 4: return v.echoes;
        }
        return false;
    };
    bool used[5] = {};
    for (auto& v : plan.sections) { used[0] |= v.doubles; used[1] |= v.harmonyHigh; used[2] |= v.harmonyLow; used[3] |= v.octaveLow; used[4] |= v.echoes; }

    auto sectionGate = [&] (int part)
    {
        std::vector<float> g ((size_t) n, 0.0f);
        const float slew = 1.0f / (float) (0.12 * fs);
        float cur = 0;
        const int step = (int) (0.05 * fs);
        for (int i = 0; i < n; i += step)
        {
            const float target = partOn (i / fs, part) ? 1.0f : 0.0f;
            for (int j = i; j < std::min (n, i + step); ++j) { cur += std::clamp (target - cur, -slew, slew); g[(size_t) j] = cur; }
        }
        return g;
    };

    // ---- voiced mask: backing singers hold the notes; consonants and breaths stay with the lead (that's what sounds messy)
    std::vector<float> voiced ((size_t) n, 0.0f);
    {
        std::vector<char> v ((size_t) frames, 0);
        for (auto& f : pitch)
        {
            const long i = std::lround (f.timeSec / frameSec);
            if (i >= 0 && i < frames && f.hz > 0 && f.confidence > 0.6f) v[(size_t) i] = 1;
        }
        // close tiny gaps, drop tiny blips
        for (int i = 1; i + 1 < frames; ++i) if (! v[(size_t) i] && v[(size_t) i - 1] && v[(size_t) i + 1]) v[(size_t) i] = 1;
        float cur = 0;
        const float att = 1.0f / (float) (0.015 * fs), rel = 1.0f / (float) (0.06 * fs);
        for (int i = 0; i < n; ++i)
        {
            const long fi = (long) (i / fs / frameSec);
            const float target = fi < frames && v[(size_t) fi] ? 1.0f : 0.0f;
            cur += target > cur ? std::min (att, target - cur) : -std::min (rel, cur - target);
            voiced[(size_t) i] = cur;
        }
    }

    // ---- harmony curves: the nearest chord tone above / below each melody note (falls back to the scale)
    auto chordAt = [&] (double t) -> const Chord*
    {
        if (song.chords.empty()) return nullptr;
        return &song.chords[(size_t) std::clamp (song.barAt (t), 0, song.numBars() - 1)];
    };
    auto harmonyCurve = [&] (int direction)
    {
        std::vector<float> curve ((size_t) frames, 0.0f);
        for (const auto& f : pitch)
        {
            if (f.hz <= 0 || f.confidence < 0.6f) continue;
            const int idx = (int) std::lround (f.timeSec / frameSec);
            if (idx < 0 || idx >= frames) continue;
            const double midi = 69.0 + 12.0 * std::log2 (f.hz / 440.0);
            const int note = (int) std::lround (midi);
            int target = 0;
            bool found = false;
            if (const Chord* c = chordAt (f.timeSec))
            {
                const int tones[3] = { c->root % 12, (c->root + (c->minor ? 3 : 4)) % 12, (c->root + 7) % 12 };
                for (int d = 3; d <= 9 && ! found; ++d)
                {
                    const int cand = note + direction * d;
                    for (int tn : tones) if (((cand % 12) + 12) % 12 == tn) { target = cand; found = true; break; }
                }
            }
            if (! found)
            {
                // diatonic third above / sixth below
                int bestDeg = 0, bestNote = note; double bestDist = 99;
                for (int oct = -1; oct <= 11; ++oct)
                    for (int d = 0; d < 7; ++d)
                    {
                        const int nn = song.keyRoot + scale[d] + 12 * oct;
                        if (std::abs (nn - midi) < bestDist) { bestDist = std::abs (nn - midi); bestNote = nn; bestDeg = d + 7 * oct; }
                    }
                const int deg = bestDeg + (direction > 0 ? 2 : -5);
                const int octv = (int) std::floor (deg / 7.0);
                target = song.keyRoot + scale[((deg % 7) + 7) % 7] + 12 * octv + (note - bestNote);
            }
            curve[(size_t) idx] = (float) (target - note);
        }
        // hold each interval for the length of a note: median over 9 frames, then no flicker shorter than 60 ms
        std::vector<float> sm (curve);
        for (int i = 4; i + 4 < frames; ++i)
        {
            float w[9];
            for (int j = 0; j < 9; ++j) w[j] = curve[(size_t) (i - 4 + j)];
            std::nth_element (w, w + 4, w + 9);
            sm[(size_t) i] = w[4];
        }
        float held = 0; int since = 0;
        for (int i = 0; i < frames; ++i)
        {
            if (sm[(size_t) i] != held && ++since >= 6) { held = sm[(size_t) i]; since = 0; }
            else if (sm[(size_t) i] == held) since = 0;
            sm[(size_t) i] = held;
        }
        return sm;
    };

    // ---- a real double never sits still: timing drifts 10-40 ms and pitch a few cents, slowly
    auto naturalDouble = [&] (unsigned seed, float centsSpread, double baseMs)
    {
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        std::vector<float> semis ((size_t) frames, 0.0f);
        float c = 0, target = 0;
        for (int i = 0; i < frames; ++i)
        {
            if (i % 40 == 0) target = u (rng) * centsSpread;
            c += (target - c) * 0.03f;
            semis[(size_t) i] = c / 100.0f;
        }
        auto shifted = shiftVoice (lead, n, fs, semis, frameSec);
        std::vector<float> out ((size_t) n, 0.0f);
        double d = baseMs, dTarget = baseMs;
        for (int i = 0; i < n; ++i)
        {
            if (i % (int) (0.35 * fs) == 0) dTarget = baseMs + 12.0 * u (rng);
            d += (dTarget - d) * (1.0 / (0.25 * fs));
            const double src = i - d * 0.001 * fs;
            const int s0 = (int) std::floor (src);
            const float fr = (float) (src - s0);
            if (s0 >= 0 && s0 + 1 < n) out[(size_t) i] = shifted[(size_t) s0] * (1.0f - fr) + shifted[(size_t) s0 + 1] * fr;
        }
        return out;
    };

    auto emit = [&] (std::vector<float> a, int part, const std::string& name, float pan, float gainDb, float unvoicedLevel)
    {
        const auto g = sectionGate (part);
        VocalStem st;
        st.name = name; st.pan = pan; st.gainDb = gainDb;
        st.audio.assign ((size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
            st.audio[(size_t) i] = a[(size_t) i] * g[(size_t) i] * (unvoicedLevel + (1.0f - unvoicedLevel) * voiced[(size_t) i]);
        stems.push_back (std::move (st));
    };
    auto delayed = [&] (const std::vector<float>& a, double ms)
    {
        std::vector<float> out ((size_t) n, 0.0f);
        const int d = (int) (ms * 0.001 * fs);
        for (int i = d; i < n; ++i) out[(size_t) i] = a[(size_t) (i - d)];
        return out;
    };

    if (used[0])
    {
        emit (naturalDouble (11, 9.0f, 22.0), 0, "Double L", -0.8f, -10.0f, 0.3f);
        emit (naturalDouble (29, 9.0f, 30.0), 0, "Double R", 0.8f, -10.0f, 0.3f);
    }
    std::vector<float> high;
    if (used[1] || used[4]) high = shiftVoice (lead, n, fs, harmonyCurve (+1), frameSec);
    if (used[1]) emit (delayed (high, 14.0), 1, "Harmony High", -0.45f, -12.0f, 0.0f);
    if (used[2]) emit (delayed (shiftVoice (lead, n, fs, harmonyCurve (-1), frameSec), 17.0), 2, "Harmony Low", 0.45f, -13.0f, 0.0f);
    if (used[3]) emit (delayed (shiftVoice (lead, n, fs, std::vector<float> ((size_t) frames, -12.0f), frameSec), 10.0), 3, "Octave Low", 0.0f, -15.0f, 0.0f);

    if (used[4])
    {
        // answers: the last words of each line, sung back in harmony one beat after the line ends
        std::vector<float> echo ((size_t) n, 0.0f);
        std::vector<std::pair<int, int>> lines;   // voiced phrases with gaps < 0.3 s
        int start = -1, lastVoiced = -1;
        for (int i = 0; i < n; i += 64)
        {
            const bool v = voiced[(size_t) i] > 0.5f;
            if (v) { if (start < 0) start = i; lastVoiced = i; }
            else if (start >= 0 && i - lastVoiced > (int) (0.3 * fs)) { lines.emplace_back (start, lastVoiced); start = -1; }
        }
        if (start >= 0) lines.emplace_back (start, lastVoiced);
        for (size_t li = 0; li < lines.size(); ++li)
        {
            const auto [a, e] = lines[li];
            if (e - a < (int) (0.5 * fs) || ! partOn (e / fs, 4)) continue;
            const int len = std::min ((int) (0.9 * fs), (e - a) / 2);
            const double beat = song.bpm > 0 ? 60.0 / song.bpm : 0.6;
            const int at = e + (int) (beat * fs * 0.75);
            const int limit = li + 1 < lines.size() ? lines[li + 1].first + (int) (0.15 * fs) : n;
            const int fade = (int) (0.04 * fs);
            for (int k = 0; k < len; ++k)
            {
                const int dst = at + k, src = e - len + k;
                if (dst >= n || dst >= limit || src < 0) break;
                const float w = std::min ({ 1.0f, (float) k / fade, (float) (len - k) / fade, (float) (limit - dst) / fade });
                echo[(size_t) dst] += high[(size_t) src] * voiced[(size_t) src] * w;
            }
        }
        VocalStem st;
        st.name = "Echoes"; st.pan = 0.35f; st.gainDb = -11.0f;
        st.audio = std::move (echo);
        stems.push_back (std::move (st));
    }
    return stems;
}

} // namespace spasix
