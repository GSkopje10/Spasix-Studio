#include "spasix/Detect.h"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <complex>
#include <vector>

namespace spasix
{
namespace
{
    constexpr double pi = 3.14159265358979323846;

    struct Frame { float db = -120.0f; float periodicity = 0.0f; float f0 = 0.0f; };

    /** Normalised autocorrelation peak in the pitch range and its lag (on a low-passed, decimated copy). */
    void pitchOf (const std::vector<float>& y, double yfs, float& best, float& f0)
    {
        best = 0.0f; f0 = 0.0f;
        const int minLag = std::max (2, (int) (yfs / 1000.0)), maxLag = (int) (yfs / 40.0);
        double r0 = 0;
        for (auto v : y) r0 += (double) v * v;
        if (r0 <= 1e-12) return;
        for (int lag = minLag; lag <= maxLag && lag < (int) y.size() / 2; ++lag)
        {
            double acc = 0;
            for (size_t i = 0; i + (size_t) lag < y.size(); ++i) acc += (double) y[i] * y[i + (size_t) lag];
            const float r = (float) (acc / r0 * (double) y.size() / (double) (y.size() - (size_t) lag));
            if (r > best) { best = r; f0 = (float) (yfs / lag); }
        }
    }

    float bandShare (const float* x, int n, double fs, double lo, double hi)
    {
        // average power spectrum over a few 4096-point windows
        const int N = 4096;
        if (n < N) return -60.0f;
        std::vector<double> spec ((size_t) N / 2 + 1, 0.0);
        std::vector<std::complex<double>> buf ((size_t) N);
        const int windows = std::min (24, n / N);
        for (int w = 0; w < windows; ++w)
        {
            const int start = (int) ((double) w / windows * (n - N));
            for (int i = 0; i < N; ++i) buf[(size_t) i] = x[start + i] * (0.5 - 0.5 * std::cos (2.0 * pi * i / N));
            // radix-2 FFT
            for (int i = 1, j = 0; i < N; ++i)
            {
                int bit = N >> 1;
                for (; j & bit; bit >>= 1) j ^= bit;
                j ^= bit;
                if (i < j) std::swap (buf[(size_t) i], buf[(size_t) j]);
            }
            for (int len = 2; len <= N; len <<= 1)
            {
                const std::complex<double> wl (std::cos (-2.0 * pi / len), std::sin (-2.0 * pi / len));
                for (int i = 0; i < N; i += len)
                {
                    std::complex<double> wk (1.0, 0.0);
                    for (int k = 0; k < len / 2; ++k)
                    {
                        const auto u = buf[(size_t) (i + k)], v = buf[(size_t) (i + k + len / 2)] * wk;
                        buf[(size_t) (i + k)] = u + v; buf[(size_t) (i + k + len / 2)] = u - v;
                        wk *= wl;
                    }
                }
            }
            for (int k = 0; k <= N / 2; ++k) spec[(size_t) k] += std::norm (buf[(size_t) k]);
        }
        double all = 0, part = 0;
        for (int k = 1; k <= N / 2; ++k)
        {
            const double f = k * fs / N;
            if (f < 30.0) continue;
            all += spec[(size_t) k];
            if (f >= lo && f < hi) part += spec[(size_t) k];
        }
        return all > 0 ? (float) (10.0 * std::log10 (part / all + 1e-12)) : -60.0f;
    }

    float median (std::vector<float> v)
    {
        if (v.empty()) return 0.0f;
        std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
        return v[v.size() / 2];
    }
}

InputGuess guessInstrument (const float* x, int n, double fs)
{
    InputGuess g;
    if (n < (int) (fs * 1.0)) return g;
    float pk = 0;
    for (int i = 0; i < n; ++i) pk = std::max (pk, std::abs (x[i]));
    g.peakDb = 20.0f * std::log10 (pk + 1e-9f);
    if (g.peakDb < -50.0f) { g.why = "nothing on this input"; return g; }

    // ---- 20 ms frames: level; 40 ms analysis windows: pitch clarity
    const int hop = (int) (fs * 0.02);
    const int frames = n / hop;
    std::vector<Frame> fr ((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        double e = 0;
        for (int i = 0; i < hop; ++i) { const float v = x[f * hop + i]; e += (double) v * v; }
        fr[(size_t) f].db = (float) (10.0 * std::log10 (e / hop + 1e-12));
    }
    std::vector<float> levels;
    for (auto& f : fr) levels.push_back (f.db);
    std::sort (levels.begin(), levels.end());
    const float loud = levels[(size_t) (levels.size() * 95 / 100)];
    const float gate = std::max (loud - 30.0f, -60.0f);   // the parts you actually play / sing
    int activeFrames = 0;
    for (auto& f : fr) if (f.db > gate) ++activeFrames;
    if (activeFrames < frames / 30) { g.why = "almost nothing on this input"; return g; }
    g.active = true;

    // pitch clarity on every 2nd active frame (decimated ~12 kHz, band-limited 60 Hz - 3 kHz)
    const int dec = std::max (1, (int) (fs / 12000.0));
    const double yfs = fs / dec;
    const int win = (int) (fs * 0.04);
    std::vector<float> per, f0s;
    for (int f = 0; f + 2 < frames; f += 2)
    {
        if (fr[(size_t) f].db <= gate) continue;
        std::vector<float> y;
        float lp = 0, hpPrev = 0, hp = 0;
        for (int i = 0; i < win && f * hop + i < n; ++i)
        {
            const float v = x[f * hop + i];
            hp = 0.985f * (hp + v - hpPrev); hpPrev = v;
            lp += 0.4f * (hp - lp);
            if (i % dec == 0) y.push_back (lp);
        }
        float best = 0, f0 = 0;
        pitchOf (y, yfs, best, f0);
        per.push_back (best);
        if (best > 0.55f) f0s.push_back (f0);
    }
    const float periodicity = median (per);
    const float pitch = median (f0s);

    // onsets: sudden rises of 8 dB+ above the recent minimum, per second of playing
    int onsets = 0;
    float decaySum = 0; int decayN = 0;
    for (int f = 3; f < frames - 12; ++f)
    {
        const float before = std::min ({ fr[(size_t) f - 1].db, fr[(size_t) f - 2].db, fr[(size_t) f - 3].db });
        if (fr[(size_t) f].db > gate && fr[(size_t) f].db - before > 8.0f)
        {
            ++onsets;
            decaySum += fr[(size_t) f].db - fr[(size_t) f + 10].db;   // how far it has fallen 200 ms later
            ++decayN;
            f += 4;
        }
    }
    const float activeSec = (float) activeFrames * 0.02f;
    const float onsetRate = (float) onsets / std::max (1.0f, activeSec);
    const float decay200 = decayN > 0 ? decaySum / (float) decayN : 0.0f;
    const float low = bandShare (x, n, fs, 30, 250), high = bandShare (x, n, fs, 4000, 20000), air = bandShare (x, n, fs, 9000, 20000);

    char buf[160];
    std::snprintf (buf, sizeof (buf), " (clarity %.2f, pitch %.0f Hz, %.1f hits/s, -%.0f dB after 0.2 s, lows %.0f dB, highs %.0f dB)",
                   periodicity, pitch, onsetRate, decay200, low, high);
    const std::string numbers = buf;

    if ((periodicity < 0.35f && onsetRate > 1.0f && decay200 > 12.0f)
        || (onsetRate > 1.2f && decay200 > 15.0f && high > -28.0f))   // tuned drums (a deep kick) still have hats / snare on top
    {
        g.source = SourceType::Drums; g.confidence = 0.8f;
        g.why = "sharp hits that die away fast, no clear pitch - drums / percussion";
    }
    else if (pitch > 0 && pitch < 100.0f && low > -1.5f && periodicity > 0.9f)   // one deep note at a time (a guitar pickup booms too, but plays chords)
    {
        g.source = SourceType::Bass; g.confidence = 0.75f;
        g.why = "deep notes, almost all the energy under 250 Hz - a bass";
    }
    else if (periodicity > 0.8f && pitch > 80.0f && pitch < 1100.0f && decay200 < 2.5f && onsetRate < 3.0f)   // a voice holds its notes; a string fades
    {
        g.source = SourceType::Vocal; g.confidence = periodicity > 0.75f ? 0.8f : 0.6f;
        g.why = "one clear, held pitch that moves like a melody - a voice";
    }
    else if ((decay200 > 4.0f && onsetRate > 0.3f) || (onsetRate >= 0.8f && periodicity < 0.8f && low > -2.5f))   // plucked, or strummed chords with a booming body
    {
        // plucked or strummed: a guitar. A mic hears the room and the air; a pickup hardly anything above 9 kHz
        g.source = air > -38.0f ? SourceType::AcousticGuitarMic : SourceType::AcousticGuitarDI;
        g.confidence = 0.6f;
        g.why = air > -38.0f ? "plucked / strummed notes with room sound - an acoustic guitar on a mic"
                             : "plucked / strummed notes, no air on top - a guitar on its pickup (acoustic or electric)";
    }
    else if (periodicity > 0.4f)
    {
        g.source = SourceType::Keys; g.confidence = 0.45f;
        g.why = "steady chords and notes - keys / piano / synth";
    }
    else
    {
        g.source = SourceType::Generic; g.confidence = 0.3f;
        g.why = "an instrument SpasiX can't name for sure";
    }
    g.why += numbers;
    return g;
}

} // namespace spasix
