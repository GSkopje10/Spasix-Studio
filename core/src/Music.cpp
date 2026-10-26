#include "spasix/Music.h"
#include "spasix/Analysis.h"
#include "spasix/Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>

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

// ======================================================================= song analysis

SongAnalysis analyseSong (const std::vector<const float*>& tracks, int n, double fs, double knownBpm, int beatsPerBar)
{
    SongAnalysis s;
    s.beatsPerBar = beatsPerBar;
    s.durationSec = n / fs;
    if (tracks.empty() || n < (int) fs) { s.bpm = knownBpm > 0 ? knownBpm : 90; return s; }

    std::vector<float> mono ((size_t) n, 0.0f);
    for (auto* t : tracks) for (int i = 0; i < n; ++i) mono[(size_t) i] += t[i] / (float) tracks.size();

    // ---- onset strength (spectral flux) at ~94 frames/s
    const int hop = std::max (256, (int) std::lround (fs / 94.0));
    const auto sp = spectra (mono, 1024, hop);
    const double envRate = fs / hop;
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
    {
        // remove slow trend so only onsets remain
        std::vector<float> smooth (env.size(), 0.0f);
        const int w = (int) (envRate * 0.5);
        double acc = 0;
        for (size_t i = 0; i < env.size(); ++i)
        {
            acc += env[i];
            if ((int) i >= w) acc -= env[i - (size_t) w];
            smooth[i] = (float) (acc / std::min<double> ((double) (i + 1), (double) w));
        }
        for (size_t i = 0; i < env.size(); ++i) env[i] = std::max (0.0f, env[i] - smooth[i]);
    }

    // ---- tempo
    if (knownBpm > 0)
    {
        s.bpm = knownBpm;
        s.firstBeatSec = 0.0;   // recorded against the click from the first beat
    }
    else
    {
        double best = -1; double bestLag = envRate * 60.0 / 100.0;
        const int minLag = (int) (envRate * 60.0 / 180.0), maxLag = (int) (envRate * 60.0 / 60.0);
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            double ac = 0;
            for (size_t i = (size_t) lag; i < env.size(); ++i) ac += (double) env[i] * env[i - (size_t) lag];
            const double bpm = envRate * 60.0 / lag;
            const double w = std::exp (-0.5 * std::pow (std::log2 (bpm / 100.0) / 0.8, 2.0));   // prefer musical tempi
            if (ac * w > best) { best = ac * w; bestLag = lag; }
        }
        s.bpm = std::round (envRate * 60.0 / bestLag * 2.0) / 2.0;

        // beat phase: offset whose beat grid collects the most onset energy
        const double beatFrames = envRate * 60.0 / s.bpm;
        double bestPhase = 0, bestSum = -1;
        for (int off = 0; off < (int) beatFrames; ++off)
        {
            double sum = 0;
            for (double t = off; t < (double) env.size(); t += beatFrames) sum += env[(size_t) t];
            if (sum > bestSum) { bestSum = sum; bestPhase = off; }
        }
        // downbeat: the beat (of the bar) with the strongest accents
        double bestBar = -1; int down = 0;
        for (int b = 0; b < beatsPerBar; ++b)
        {
            double sum = 0;
            for (double t = bestPhase + b * beatFrames; t < (double) env.size(); t += beatFrames * beatsPerBar) sum += env[(size_t) t];
            if (sum > bestBar) { bestBar = sum; down = b; }
        }
        s.firstBeatSec = (bestPhase + down * beatFrames) / envRate;
        while (s.firstBeatSec - s.barLength() >= 0.0) s.firstBeatSec -= s.barLength();
    }

    // ---- chroma per bar
    const int csize = 8192, chop = 2048;
    const auto csp = spectra (mono, csize, chop);
    const double binHz = fs / csize;
    const double barLen = s.barLength();
    const int bars = std::max (1, (int) std::ceil ((s.durationSec - s.firstBeatSec) / barLen));
    std::vector<std::array<double, 12>> chroma ((size_t) bars, std::array<double, 12> {});
    std::array<double, 12> total {};
    std::vector<double> barRms ((size_t) bars, 0.0);
    for (size_t f = 0; f < csp.size(); ++f)
    {
        const double t = (f * chop + csize * 0.5) / fs;
        const int bar = (int) std::floor ((t - s.firstBeatSec) / barLen);
        if (bar < 0 || bar >= bars) continue;
        double e = 0;
        for (size_t k = (size_t) (55.0 / binHz); k < csp[f].size() && k * binHz < 2000.0; ++k)
        {
            const double hz = k * binHz;
            const int pc = ((int) std::lround (69.0 + 12.0 * std::log2 (hz / 440.0)) % 12 + 12) % 12;
            const double m = std::sqrt (csp[f][k]);
            chroma[(size_t) bar][(size_t) pc] += m;
            total[(size_t) pc] += m;
            e += csp[f][k] * csp[f][k];
        }
        barRms[(size_t) bar] += e;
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
        best.startSec = s.firstBeatSec + b * barLen;
        best.endSec = best.startSec + barLen;
        s.chords.push_back (best);
        prev = best;
    }

    // ---- section energy
    {
        std::vector<double> sorted (barRms);
        std::sort (sorted.begin(), sorted.end());
        const double lo = sorted[(size_t) (sorted.size() * 0.1)], hi = sorted[(size_t) std::min (sorted.size() - 1, (size_t) (sorted.size() * 0.9))];
        for (double e : barRms) s.barEnergy.push_back (hi > lo ? (float) std::clamp ((e - lo) / (hi - lo), 0.0, 1.0) : 0.5f);
    }
    return s;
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

// ======================================================================= backing vocals

std::vector<VocalStem> makeBackingVocals (const float* lead, int n, double fs, const SongAnalysis& song, const BackingVocalOptions& opts)
{
    std::vector<VocalStem> stems;
    if (n <= 0) return stems;

    const double frameSec = 0.01;
    const auto pitch = trackPitch (lead, n, fs, 70.0f, 900.0f);
    const int frames = (int) (n / fs / frameSec) + 1;
    const int* scale = song.keyMinor ? minorScale : majorScale;

    // per-frame diatonic interval for a harmony `steps` scale degrees away
    auto harmonyCurve = [&] (int steps)
    {
        std::vector<float> curve ((size_t) frames, 0.0f);
        for (const auto& f : pitch)
        {
            if (f.hz <= 0 || f.confidence < 0.6f) continue;
            const int idx = (int) std::lround (f.timeSec / frameSec);
            if (idx < 0 || idx >= frames) continue;
            const double midi = 69.0 + 12.0 * std::log2 (f.hz / 440.0);
            // snap to the nearest scale note, find its degree
            int bestNote = (int) std::lround (midi), bestDeg = 0;
            double bestDist = 99;
            for (int oct = -1; oct <= 11; ++oct)
                for (int d = 0; d < 7; ++d)
                {
                    const int note = song.keyRoot + scale[d] + 12 * oct;
                    if (std::abs (note - midi) < bestDist) { bestDist = std::abs (note - midi); bestNote = note; bestDeg = d + 7 * oct; }
                }
            const int targetDeg = bestDeg + steps;
            const int octave = (int) std::floor (targetDeg / 7.0);
            const int target = song.keyRoot + scale[((targetDeg % 7) + 7) % 7] + 12 * octave;
            curve[(size_t) idx] = (float) (target - bestNote);
        }
        // median smoothing keeps note changes clean
        std::vector<float> sm (curve);
        for (int i = 3; i + 3 < frames; ++i)
        {
            float w[7];
            for (int j = 0; j < 7; ++j) w[j] = curve[(size_t) (i - 3 + j)];
            std::nth_element (w, w + 3, w + 7);
            sm[(size_t) i] = w[3];
        }
        return sm;
    };

    // where the lead is in its louder sections (choruses)
    std::vector<float> gate ((size_t) n, 1.0f);
    if (opts.loudPartsOnly)
    {
        const int win = (int) (fs * 0.5);
        std::vector<float> lv;
        for (int s = 0; s + win <= n; s += win)
        {
            double e = 0; for (int i = 0; i < win; ++i) e += (double) lead[s + i] * lead[s + i];
            lv.push_back (powerToDb (e / win));
        }
        std::vector<float> active;
        for (float v : lv) if (v > -50.0f) active.push_back (v);
        std::sort (active.begin(), active.end());
        const float thr = active.empty() ? -30.0f : active[(size_t) (active.size() * 0.55)];
        // 4-second smoothing so choruses are whole sections, not single words
        std::vector<float> on (lv.size(), 0.0f);
        int onCount = 0;
        for (size_t i = 0; i < lv.size(); ++i)
        {
            // silent gaps count as -60 dB so a single pause can't hide a whole chorus
            double sum = 0; int cnt = 0;
            for (long j = (long) i - 4; j <= (long) i + 4; ++j)
                if (j >= 0 && j < (long) lv.size()) { sum += std::max (-60.0f, lv[(size_t) j]); ++cnt; }
            on[i] = cnt > 0 && sum / cnt >= thr - 4.0f ? 1.0f : 0.0f;
            onCount += (int) on[i];
        }
        // a song with no clear loud sections gets backing vocals throughout
        if (onCount < (int) (lv.size() / 5)) std::fill (on.begin(), on.end(), 1.0f);
        float g = 0.0f;
        const float slew = 1.0f / (float) (0.15 * fs);
        for (int i = 0; i < n; ++i)
        {
            const size_t w = (size_t) (i / win);
            const float target = w < on.size() ? on[w] : 0.0f;
            g += std::clamp (target - g, -slew, slew);
            gate[(size_t) i] = g;
        }
    }

    auto finish = [&] (std::vector<float> a, int delaySamples, const std::string& name, float pan, float gainDb)
    {
        VocalStem st;
        st.name = name; st.pan = pan; st.gainDb = gainDb;
        st.audio.assign ((size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const int src = i - delaySamples;
            if (src >= 0 && src < n) st.audio[(size_t) i] = a[(size_t) src] * gate[(size_t) i];
        }
        stems.push_back (std::move (st));
    };

    if (opts.doubles)
    {
        finish (shiftVoice (lead, n, fs, std::vector<float> ((size_t) frames, 0.09f), frameSec), (int) (0.019 * fs), "Double L", -0.85f, -9.0f);
        finish (shiftVoice (lead, n, fs, std::vector<float> ((size_t) frames, -0.08f), frameSec), (int) (0.028 * fs), "Double R", 0.85f, -9.0f);
    }
    if (opts.harmonyAbove) finish (shiftVoice (lead, n, fs, harmonyCurve (2), frameSec), (int) (0.012 * fs), "Harmony High", -0.5f, -11.0f);
    if (opts.harmonyBelow) finish (shiftVoice (lead, n, fs, harmonyCurve (-5), frameSec), (int) (0.015 * fs), "Harmony Low", 0.5f, -11.0f);
    if (opts.octaveBelow)
    {
        auto c = std::vector<float> ((size_t) frames, -12.0f);
        finish (shiftVoice (lead, n, fs, c, frameSec), (int) (0.01 * fs), "Octave Low", 0.0f, -13.0f);
    }
    return stems;
}

} // namespace spasix
