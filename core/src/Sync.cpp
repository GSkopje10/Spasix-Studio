#include "spasix/Sync.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spasix
{

namespace
{
    /** Onset strength every 1 ms: how much the sound's level jumps up (in dB), after a gentle high-pass that
        favours attacks. Quiet parts (below the track's own floor) count as nothing. */
    std::vector<float> onsets (const float* x, int n, double fs, int hop)
    {
        const int frames = n / hop;
        std::vector<float> lev ((size_t) std::max (0, frames));
        // one-pole high-pass ~200 Hz: the body of a note matters less than its start
        const float a = (float) std::exp (-2.0 * 3.14159265358979 * 200.0 / fs);
        float px = 0, py = 0;
        for (int f = 0; f < frames; ++f)
        {
            double e = 0;
            for (int i = 0; i < hop; ++i)
            {
                const float v = x[f * hop + i];
                const float y = a * (py + v - px);
                px = v; py = y;
                e += (double) y * y;
            }
            lev[(size_t) f] = (float) (10.0 * std::log10 (e / hop + 1e-12));
        }
        if (lev.empty()) return lev;
        // the track's own floor: its quietest fifth
        auto sorted = lev;
        std::nth_element (sorted.begin(), sorted.begin() + (long) sorted.size() / 5, sorted.end());
        const float floorDb = sorted[sorted.size() / 5] + 6.0f;
        std::vector<float> d (lev.size(), 0.0f);
        for (size_t f = 4; f < lev.size(); ++f)
        {
            // rise over ~4 ms against the level just before (a strum / consonant / hit), only above the floor
            const float before = std::max ({ lev[f - 2], lev[f - 3], lev[f - 4] });
            const float rise = lev[f] - before;
            d[f] = lev[f] > floorDb && rise > 0.0f ? rise : 0.0f;
        }
        // zero mean, unit size: tracks at different levels compare fairly
        const double mean = std::accumulate (d.begin(), d.end(), 0.0) / (double) d.size();
        double ss = 0; for (auto& v : d) { v = (float) (v - mean); ss += (double) v * v; }
        const double sd = std::sqrt (ss / (double) d.size()) + 1e-9;
        for (auto& v : d) v = (float) (v / sd);
        return d;
    }
}

SyncResult findLateness (const float* part, int partLength, const float* reference, int referenceLength, double fs,
                         double maxEarlyMs, double maxLateMs)
{
    SyncResult r;
    const int hop = std::max (1, (int) (fs * 0.001));   // 1 ms
    const auto a = onsets (part, partLength, fs, hop), b = onsets (reference, referenceLength, fs, hop);
    const int n = (int) std::min (a.size(), b.size());
    if (n < 2000) return r;   // under 2 s: too little to tell
    const int lo = -(int) std::round (maxEarlyMs), hi = (int) std::round (maxLateMs);
    std::vector<double> c ((size_t) (hi - lo + 1), 0.0);
    for (int L = lo; L <= hi; ++L)
    {
        double s = 0;
        const int k0 = std::max (0, -L), k1 = std::min (n, n - L);
        for (int k = k0; k < k1; ++k) s += (double) a[(size_t) (k + L)] * b[(size_t) k];   // the part's onset at k+L matches the reference's at k
        c[(size_t) (L - lo)] = s / std::max (1, k1 - k0);
    }
    const auto best = (int) (std::max_element (c.begin(), c.end()) - c.begin());
    // how clearly it stands out: against the spread of the correlation away from the peak
    std::vector<double> rest;
    for (int i = 0; i < (int) c.size(); ++i) if (std::abs (i - best) > 8) rest.push_back (c[(size_t) i]);
    if (rest.size() < 10) return r;
    const double mean = std::accumulate (rest.begin(), rest.end(), 0.0) / (double) rest.size();
    double ss = 0; for (auto v : rest) ss += (v - mean) * (v - mean);
    const double sd = std::sqrt (ss / (double) rest.size()) + 1e-12;
    r.confidence = (c[(size_t) best] - mean) / sd;
    // sub-millisecond: a parabola through the peak and its neighbours
    double frac = 0.0;
    if (best > 0 && best + 1 < (int) c.size())
    {
        const double y0 = c[(size_t) best - 1], y1 = c[(size_t) best], y2 = c[(size_t) best + 1];
        const double den = y0 - 2 * y1 + y2;
        if (std::abs (den) > 1e-12) frac = std::clamp (0.5 * (y0 - y2) / den, -0.5, 0.5);
    }
    r.lagMs = (double) (best + lo) + frac;
    r.found = r.confidence > 12.0;   // real matches score in the hundreds, unrelated parts below ~5
    return r;
}

std::vector<float> clickReference (int length, double fs, double bpm, long long firstBeat)
{
    std::vector<float> x ((size_t) std::max (0, length), 0.0f);
    if (bpm <= 0) return x;
    const double beat = fs * 60.0 / bpm;
    const int burst = (int) (fs * 0.012);
    for (double t = (double) firstBeat; t < length; t += beat)
    {
        if (t < 0) continue;
        for (int i = 0; i < burst && (long long) t + i < length; ++i)
            x[(size_t) ((long long) t + i)] = (float) (0.8 * std::sin (2 * 3.14159265358979 * 2000.0 * i / fs) * std::exp (-i / (fs * 0.003)));
    }
    return x;
}

std::vector<float> delayTestSignal (double fs)
{
    std::vector<float> x ((size_t) (fs * 4.6), 0.0f);
    const double at[] = { 0.40, 0.93, 1.64, 2.25, 3.08, 3.75 };
    unsigned int seed = 12345u;
    const int burst = (int) (fs * 0.025);
    for (double t : at)
        for (int i = 0; i < burst; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const float noise = (float) ((seed >> 9) & 0x3fff) / 8192.0f - 1.0f;
            x[(size_t) (t * fs) + (size_t) i] = 0.3f * noise * (float) std::exp (-i / (fs * 0.008));
        }
    return x;
}

SyncResult findRoundTrip (const float* sent, int sentLength, const float* heard, int heardLength, double fs)
{
    return findLateness (heard, heardLength, sent, sentLength, fs, 5.0, 800.0);
}

void shiftEarlier (std::vector<float>& x, long long lag)
{
    if (lag == 0 || x.empty()) return;
    const long long n = (long long) x.size();
    if (lag > 0)
    {
        if (lag >= n) { std::fill (x.begin(), x.end(), 0.0f); return; }
        std::move (x.begin() + lag, x.end(), x.begin());
        std::fill (x.end() - lag, x.end(), 0.0f);
    }
    else
    {
        const long long l = std::min (-lag, n);
        std::move_backward (x.begin(), x.end() - l, x.end());
        std::fill (x.begin(), x.begin() + l, 0.0f);
    }
}

} // namespace spasix
