#include "spasix/Repair.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numeric>

namespace spasix
{
namespace
{
    constexpr double pi = 3.14159265358979323846;

    void fft (std::vector<std::complex<float>>& a, bool inverse)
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
            const double ang = 2.0 * pi / (double) len * (inverse ? 1.0 : -1.0);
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
        if (inverse) for (auto& c : a) c /= (float) n;
    }

    /** Spikes far above the local "roughness" of the signal: crackle, clicks from dropouts. */
    int fixClicks (std::vector<float>& x, double fs)
    {
        const int n = (int) x.size();
        if (n < 64) return 0;
        std::vector<float> d (n, 0.0f);
        for (int i = 1; i < n - 1; ++i) d[(size_t) i] = std::abs (x[(size_t) i + 1] - 2.0f * x[(size_t) i] + x[(size_t) i - 1]);
        // local reference: mean second difference over ~10 ms
        const int w = std::max (16, (int) (fs * 0.01));
        std::vector<double> cum (n + 1, 0.0);
        for (int i = 0; i < n; ++i) cum[(size_t) i + 1] = cum[(size_t) i] + d[(size_t) i];
        int fixed = 0;
        for (int i = 2; i < n - 2; ++i)
        {
            const int a = std::max (0, i - w), b = std::min (n, i + w);
            const double local = (cum[(size_t) b] - cum[(size_t) a]) / (double) (b - a);
            // a click is an isolated jump: far above the local roughness, and the samples around it are calm
            // (a strum or a consonant has a burst of roughness, not one lonely spike)
            const float around = std::max ({ d[(size_t) i - 2], d[(size_t) i + 2] });
            if (d[(size_t) i] > 30.0 * local + 0.05 && d[(size_t) i] > 0.15 && around < 0.25f * d[(size_t) i])
            {
                // replace a few samples around the spike with a straight line between its neighbours
                const int s = std::max (1, i - 2), e = std::min (n - 2, i + 2);
                const float x0 = x[(size_t) s - 1], x1 = x[(size_t) e + 1];
                for (int k = s; k <= e; ++k)
                    x[(size_t) k] = x0 + (x1 - x0) * (float) (k - s + 1) / (float) (e - s + 2);
                ++fixed;
                i = e + 2;
            }
        }
        return fixed;
    }

    /** Runs of EXACT zeros inside the music: the audio driver dropped a buffer while recording (Bluetooth,
        a busy computer, a too-small buffer). Fill each hole by crossfading the audio just before it into the
        audio just after it - an 8 ms hole disappears completely. */
    /** The strongest repeating period (in samples) of the `win` samples that end at `end` (step -1: that start at end, read backwards). */
    int periodAt (const std::vector<float>& x, int end, int step, int lo, int hi, int win)
    {
        auto at = [&] (int k) { return x[(size_t) (end + step * k)]; };   // k = 1..: going away from the hole
        double best = -2.0; int bp = lo;
        for (int p = lo; p <= hi; ++p)
        {
            double ab = 0, aa = 0, bb = 0;
            for (int k = 1; k <= win; ++k) { const double a = at (k), b = at (k + p); ab += a * b; aa += a * a; bb += b * b; }
            const double c = ab / std::sqrt (aa * bb + 1e-20);
            if (c > best) { best = c; bp = p; }
        }
        return bp;
    }

    /** Runs of exact digital silence inside audio: the computer dropped a buffer while recording.
        The missing piece is rebuilt from the note itself: the waveform before the hole is continued forwards at its own
        pitch period, the waveform after it backwards, and the two are cross-faded - so the voice or the string keeps
        ringing through the hole instead of stuttering. */
    int fixDigitalHoles (std::vector<float>& x, double fs)
    {
        const int n = (int) x.size();
        const int minRun = 4, maxRun = (int) (fs * 0.1);   // 24-bit audio never has 4 exact zeros in a row inside sound
        const int lo = std::max (8, (int) (fs / 1000.0)), hiMax = (int) (fs * 0.031), win = (int) (fs * 0.0107);
        int fixed = 0;
        std::vector<float> fwd, bwd;
        for (int i = 1; i < n; )
        {
            if (x[(size_t) i] != 0.0f || x[(size_t) i - 1] == 0.0f) { ++i; continue; }
            int e = i;
            while (e < n && x[(size_t) e] == 0.0f) ++e;
            const int L = e - i;
            if (L >= minRun && L <= maxRun && e < n && i - L >= 0 && e + L <= n)
            {
                // real audio on both sides (not the silence of a pause)
                double before = 0, after = 0;
                for (int k = 0; k < L; ++k) { before += std::abs (x[(size_t) (i - L + k)]); after += std::abs (x[(size_t) (e + k)]); }
                if (before / L > 1e-4 && after / L > 1e-4)
                {
                    // how far we can look on each side for the period
                    const int hi1 = std::min (hiMax, i - 1 - win), hi2 = std::min (hiMax, n - e - 1 - win);
                    const int p1 = hi1 > lo ? periodAt (x, i, -1, lo, hi1, win) : L;
                    const int p2 = hi2 > lo ? periodAt (x, e - 1, 1, lo, hi2, win) : L;
                    fwd.assign ((size_t) L, 0.0f); bwd.assign ((size_t) L, 0.0f);
                    for (int k = 0; k < L; ++k)   // continue forwards (repeating what is already continued)
                        fwd[(size_t) k] = k - p1 >= 0 ? fwd[(size_t) (k - p1)] : x[(size_t) (i + k - p1)];
                    for (int k = L - 1; k >= 0; --k)
                        bwd[(size_t) k] = k + p2 < L ? bwd[(size_t) (k + p2)] : x[(size_t) (i + k + p2)];
                    for (int k = 0; k < L; ++k)
                    {
                        const float w = 0.5f - 0.5f * (float) std::cos (3.14159265358979 * (k + 0.5) / L);
                        x[(size_t) (i + k)] = (1.0f - w) * fwd[(size_t) k] + w * bwd[(size_t) k];
                    }
                    ++fixed;
                }
            }
            i = e;
        }
        return fixed;
    }

    /** The signal vanishing for a moment between two loud parts: fill it with the audio just before it.
        Only a REAL dropout counts: the sound falls to (almost) digital silence, far below any room or string noise.
        A note you stop with your hand and the next one 20 ms later is music - it once got "filled" and cracked. */
    int fixGaps (std::vector<float>& x, double fs)
    {
        const int n = (int) x.size();
        const int hop = std::max (8, (int) (fs * 0.001));   // 1 ms frames
        const int frames = n / hop;
        if (frames < 20) return 0;
        std::vector<float> e ((size_t) frames, 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            double s = 0;
            for (int i = 0; i < hop; ++i) { const float v = x[(size_t) (f * hop + i)]; s += (double) v * v; }
            e[(size_t) f] = (float) (10.0 * std::log10 (s / hop + 1e-12));
        }
        int fixed = 0;
        for (int f = 5; f < frames - 5; ++f)
        {
            // a drop of 30 dB within 1-2 ms, from a loud signal
            const float before = std::max ({ e[(size_t) f - 1], e[(size_t) f - 2], e[(size_t) f - 3] });
            if (before < -35.0f || e[(size_t) f] > before - 30.0f || e[(size_t) f - 1] < before - 6.0f) continue;
            int g = f;
            while (g < frames && e[(size_t) g] < before - 24.0f && g - f < 60) ++g;
            const int len = g - f;
            if (g >= frames || len < 2 || len >= 60) { f = g; continue; }
            float deepest = -200.0f; for (int k = f; k < g; ++k) deepest = std::max (deepest, e[(size_t) k]);
            if (deepest > -75.0f) { f = g; continue; }   // room / string noise is still there: a real quiet moment, not missing audio
            const float after = std::max ({ e[(size_t) g], e[(size_t) std::min (frames - 1, g + 1)], e[(size_t) std::min (frames - 1, g + 2)] });
            if (after < before - 12.0f) { f = g; continue; }   // a real stop (end of a phrase), not a dropout
            // fill: repeat the audio just before the gap, crossfaded into what comes after
            const int s0 = f * hop, s1 = g * hop, L = s1 - s0;
            if (s0 - L < 0 || s1 + 64 >= n) { f = g; continue; }
            const int fadeIn = std::min (32, L / 4);   // into the fill smoothly too (no step where it starts)
            for (int i = 0; i < L; ++i)
            {
                const float t = (float) i / (float) L;
                const float in = i < fadeIn ? (float) (i + 1) / (float) (fadeIn + 1) : 1.0f;
                const float src = x[(size_t) (s0 - L + i)];
                x[(size_t) (s0 + i)] = in * (src * (1.0f - t * t) + x[(size_t) (s0 + i)] * (t * t)) + (1.0f - in) * x[(size_t) (s0 + i)];
            }
            ++fixed;
            f = g;
        }
        return fixed;
    }

    /** Fills [s0, s1) with the audio just before it, faded in and crossfaded into what comes after. */
    void fillFromBefore (std::vector<float>& x, long s0, long s1)
    {
        const long L = s1 - s0;
        if (L <= 0 || s0 - L < 0 || s1 >= (long) x.size()) return;
        const long fadeIn = std::min (32L, L / 4);
        for (long i = 0; i < L; ++i)
        {
            const float t = (float) i / (float) L;
            const float in = i < fadeIn ? (float) (i + 1) / (float) (fadeIn + 1) : 1.0f;
            const float src = x[(size_t) (s0 - L + i)];
            x[(size_t) (s0 + i)] = in * (src * (1.0f - t * t) + x[(size_t) (s0 + i)] * (t * t)) + (1.0f - in) * x[(size_t) (s0 + i)];
        }
    }

    /** Gentle spectral gate: bins at the noise floor are turned down, music above it untouched. */
    float reduceNoise (std::vector<float>& x, double /*fs*/, float strength)
    {
        const int N = 2048, H = N / 4;
        const int n = (int) x.size();
        if (n < N * 4) return 0.0f;
        std::vector<float> win ((size_t) N);
        for (int i = 0; i < N; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * pi * i / N));
        const int frames = (n - N) / H + 1;
        const int bins = N / 2 + 1;
        std::vector<std::complex<float>> buf ((size_t) N);

        // 1. noise print from the quietest third of the track (per bin, the median magnitude there)
        std::vector<float> frameEnergy ((size_t) frames);
        for (int f = 0; f < frames; ++f)
        {
            double en = 0;
            for (int i = 0; i < N; i += 4) { const float v = x[(size_t) (f * H + i)]; en += (double) v * v; }
            frameEnergy[(size_t) f] = (float) en;
        }
        std::vector<int> order ((size_t) frames);
        std::iota (order.begin(), order.end(), 0);
        std::sort (order.begin(), order.end(), [&] (int a, int b) { return frameEnergy[(size_t) a] < frameEnergy[(size_t) b]; });
        // only learn the noise from real pauses: the quietest 10 %, and they must sit well below the music
        const int quiet = std::max (8, frames / 10);
        {
            std::vector<float> sortedE (frameEnergy);
            std::sort (sortedE.begin(), sortedE.end());
            const double median = sortedE[sortedE.size() / 2] + 1e-20;
            const double quietLevel = sortedE[(size_t) (quiet - 1)] + 1e-20;
            if (10.0 * std::log10 (median / quietLevel) < 25.0) return 0.0f;   // no real pauses (a mixed / mastered song): leave it alone
        }
        const int sampled = std::min (quiet, 400);   // enough for a stable print, cheap on long songs
        std::vector<char> isQuiet ((size_t) frames, 0);
        for (int q = 0; q < quiet; ++q) isQuiet[(size_t) order[(size_t) q]] = 1;
        std::vector<std::vector<float>> qm ((size_t) bins, std::vector<float> ((size_t) sampled));
        for (int q = 0; q < sampled; ++q)
        {
            const int f = order[(size_t) ((long long) q * quiet / sampled)];
            for (int i = 0; i < N; ++i) buf[(size_t) i] = x[(size_t) (f * H + i)] * win[(size_t) i];
            fft (buf, false);
            for (int k = 0; k < bins; ++k) qm[(size_t) k][(size_t) q] = std::abs (buf[(size_t) k]);
        }
        std::vector<float> noise ((size_t) bins);
        for (int k = 0; k < bins; ++k)
        {
            auto& c = qm[(size_t) k];
            std::nth_element (c.begin(), c.begin() + sampled / 2, c.end());
            noise[(size_t) k] = c[(size_t) (sampled / 2)];
        }

        // 2. gains: subtract the noise print, never below a floor (keeps it natural, no "underwater" sound)
        const float over = 1.0f + 1.0f * strength;
        const float floorGain = std::pow (10.0f, (-6.0f - 8.0f * strength) / 20.0f);
        std::vector<float> out ((size_t) n, 0.0f), norm ((size_t) n, 0.0f);
        std::vector<float> prevGain ((size_t) bins, 1.0f), g ((size_t) bins);
        double inNoise = 0, outNoise = 0;
        for (int f = 0; f < frames; ++f)
        {
            for (int i = 0; i < N; ++i) buf[(size_t) i] = x[(size_t) (f * H + i)] * win[(size_t) i];
            fft (buf, false);
            for (int k = 0; k < bins; ++k)
            {
                const float m = std::abs (buf[(size_t) k]) + 1e-9f;
                float gk = 1.0f - over * noise[(size_t) k] / m;
                gk = std::max (floorGain, std::min (1.0f, gk));
                // smooth over time: open fast, close slowly (no fluttering "musical noise")
                gk = gk > prevGain[(size_t) k] ? gk : prevGain[(size_t) k] * 0.7f + gk * 0.3f;
                g[(size_t) k] = gk;
            }
            for (int k = 0; k < bins; ++k)   // and across neighbouring bins
            {
                const float a = g[(size_t) std::max (0, k - 1)], b = g[(size_t) std::min (bins - 1, k + 1)];
                const float gk = 0.25f * a + 0.5f * g[(size_t) k] + 0.25f * b;
                prevGain[(size_t) k] = g[(size_t) k];
                if (isQuiet[(size_t) f])
                {
                    const double m2 = (double) std::norm (buf[(size_t) k]);
                    inNoise += m2;
                    outNoise += m2 * gk * gk;
                }
                buf[(size_t) k] *= gk;
                if (k > 0 && k < N / 2) buf[(size_t) (N - k)] = std::conj (buf[(size_t) k]);
            }
            fft (buf, true);
            for (int i = 0; i < N; ++i)
            {
                out[(size_t) (f * H + i)] += buf[(size_t) i].real() * win[(size_t) i];
                norm[(size_t) (f * H + i)] += win[(size_t) i] * win[(size_t) i];
            }
        }
        for (int i = 0; i < n; ++i)
            if (norm[(size_t) i] > 1e-3f) x[(size_t) i] = out[(size_t) i] / norm[(size_t) i];
        return inNoise > 0 && outNoise > 0 ? (float) (10.0 * std::log10 (inNoise / outNoise)) : 0.0f;
    }
}

/** Clipping (the input gain was too high): the flat tops are rebuilt with a smooth curve fitted to the samples just
    before and after each clipped run (least-squares cubic) - the wave gets its rounded peak back instead of a buzzy edge.
    Only when the track really clipped (it reaches full scale and many samples sit at the top), runs up to 3 ms. */
static int fixClipping (std::vector<float>& x, double fs)
{
    float peak = 0; for (float v : x) peak = std::max (peak, std::abs (v));
    if (peak < 0.97f) return 0;
    const float t = 0.94f;   // full scale is 1.0 (an MP3 of a clipped file wobbles a little around it)
    size_t over = 0; for (float v : x) if (std::abs (v) >= t) ++over;
    if (over < 50) return 0;
    const int maxRun = std::max (4, (int) (fs * 0.003)), side = 2;
    int fixed = 0;
    const size_t n = x.size();
    for (size_t i = (size_t) side; i + (size_t) side < n; ++i)
    {
        if (std::abs (x[i]) < t) continue;
        const float sign = x[i] > 0 ? 1.0f : -1.0f;
        size_t j = i;
        while (j + 1 < n && x[j + 1] * sign >= t) ++j;
        const int run = (int) (j - i + 1);
        if (run < 2 || run > maxRun || j + (size_t) side + 1 >= n) { i = j; continue; }
        // least-squares cubic through `side` samples on each side (positions relative to the run start)
        double ata[4][4] = {}, atb[4] = {};
        for (int k = 0; k < 2 * side; ++k)
        {
            const long idx = k < side ? (long) i - side + k : (long) j + 1 + (k - side);
            const double u = (double) (idx - (long) i) / (double) (run + 1);
            const double row[4] = { 1, u, u * u, u * u * u };
            for (int a = 0; a < 4; ++a) { atb[a] += row[a] * x[(size_t) idx]; for (int b = 0; b < 4; ++b) ata[a][b] += row[a] * row[b]; }
        }
        // solve 4x4 (Gauss-Jordan)
        double c[4]; bool ok = true;
        for (int col = 0; col < 4 && ok; ++col)
        {
            int piv = col; for (int r = col + 1; r < 4; ++r) if (std::abs (ata[r][col]) > std::abs (ata[piv][col])) piv = r;
            if (std::abs (ata[piv][col]) < 1e-12) { ok = false; break; }
            if (piv != col) { for (int b = 0; b < 4; ++b) std::swap (ata[col][b], ata[piv][b]); std::swap (atb[col], atb[piv]); }
            for (int r = 0; r < 4; ++r) if (r != col)
            {
                const double f = ata[r][col] / ata[col][col];
                for (int b = 0; b < 4; ++b) ata[r][b] -= f * ata[col][b];
                atb[r] -= f * atb[col];
            }
        }
        if (! ok) { i = j; continue; }
        for (int a = 0; a < 4; ++a) c[a] = atb[a] / ata[a][a];
        bool better = true;
        std::vector<float> rebuilt ((size_t) run);
        for (int k = 0; k < run; ++k)
        {
            const double u = (double) (k) / (double) (run + 1);
            const double y = c[0] + c[1] * u + c[2] * u * u + c[3] * u * u * u;
            // the true peak was higher than the flat top - never lower, never wilder than 2x full scale
            rebuilt[(size_t) k] = (float) (sign * std::clamp (y * sign, (double) std::abs (x[i + (size_t) k]), 2.0));
            if (! std::isfinite (rebuilt[(size_t) k])) better = false;
        }
        if (better) { for (int k = 0; k < run; ++k) x[i + (size_t) k] = rebuilt[(size_t) k]; ++fixed; }
        i = j;
    }
    return fixed;
}

std::vector<std::pair<long, long>> findDropoutCandidates (const std::vector<float>& x, double fs)
{
    std::vector<std::pair<long, long>> out;
    const int hop = std::max (8, (int) (fs * 0.001));
    const int frames = (int) x.size() / hop;
    if (frames < 40) return out;
    std::vector<float> e ((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        double s = 0;
        for (int i = 0; i < hop; ++i) { const float v = x[(size_t) (f * hop + i)]; s += (double) v * v; }
        e[(size_t) f] = (float) (10.0 * std::log10 (s / hop + 1e-12));
    }
    for (int f = 5; f < frames - 25; ++f)
    {
        const float before = std::max ({ e[(size_t) f - 2], e[(size_t) f - 3], e[(size_t) f - 4] });
        if (before < -40.0f || e[(size_t) f] > before - 30.0f) continue;
        int g = f;
        while (g < frames && e[(size_t) g] < before - 30.0f && g - f < 22) ++g;
        const int len = g - f;
        // the inside of the gap (its first and last millisecond are the edges, half sound)
        float loudest = -200.0f; for (int k = len >= 4 ? f + 1 : f; k < (len >= 4 ? g - 1 : g); ++k) loudest = std::max (loudest, e[(size_t) k]);
        const float after = std::max ({ e[(size_t) g], e[(size_t) std::min (frames - 1, g + 1)], e[(size_t) std::min (frames - 1, g + 2)] });
        if (len >= 3 && len <= 20 && loudest < -50.0f && loudest < before - 36.0f && after > before - 15.0f)
            out.push_back ({ (long) (f - 1) * hop, (long) (g + 1) * hop });   // a frame of margin each side
        f = std::max (f, g);
    }
    return out;
}

std::vector<std::pair<long, long>> sharedDropouts (const std::vector<std::vector<std::pair<long, long>>>& perTrack, double fs)
{
    std::vector<std::pair<long, long>> out;
    if (perTrack.size() < 2) return out;
    const long tol = (long) (fs * 0.002);
    for (auto& g : perTrack[0])
    {
        std::pair<long, long> u = g;
        bool everywhere = true;
        for (size_t t = 1; t < perTrack.size() && everywhere; ++t)
        {
            bool found = false;
            for (auto& h : perTrack[t])
                if (std::abs (h.first - g.first) <= tol) { u.first = std::min (u.first, h.first); u.second = std::max (u.second, h.second); found = true; break; }
            everywhere = found;
        }
        if (everywhere) out.push_back (u);
    }
    return out;
}

RepairReport repairTrack (std::vector<float>& x, double fs, float strength, const std::vector<std::pair<long, long>>* shared)
{
    RepairReport r;
    strength = std::clamp (strength, 0.0f, 1.0f);
    r.holesFixed = fixDigitalHoles (x, fs);   // first: the holes would look like clicks and dropouts
    r.clipsFixed = fixClipping (x, fs);
    r.clicksFixed = fixClicks (x, fs);
    r.gapsFixed = fixGaps (x, fs);
    if (shared != nullptr)   // the computer lost audio on every input at once: fill it on this track too
        for (auto& g : *shared) { fillFromBefore (x, g.first, g.second); ++r.gapsFixed; }
    // measure the background in the quietest 20 % of 20 ms frames, before and after
    const int hop = std::max (16, (int) (fs * 0.02));
    const int frames = (int) x.size() / hop;
    auto frameEnergy = [&] (int f) { double e = 0; for (int i = 0; i < hop; ++i) { const float v = x[(size_t) (f * hop + i)]; e += (double) v * v; } return e; };
    std::vector<std::pair<double, int>> fe;
    for (int f = 0; f < frames; ++f) fe.push_back ({ frameEnergy (f), f });
    std::sort (fe.begin(), fe.end());
    const int q = std::max (1, frames / 5);
    double before = 0; for (int i = 0; i < q && i < frames; ++i) before += fe[(size_t) i].first;
    reduceNoise (x, fs, strength);
    double after = 0; for (int i = 0; i < q && i < frames; ++i) after += frameEnergy (fe[(size_t) i].second);
    r.noiseReducedDb = before > 0 && after > 0 ? (float) (10.0 * std::log10 (before / after)) : 0.0f;
    return r;
}

} // namespace spasix
