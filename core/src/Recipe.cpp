#include "spasix/Recipe.h"

#include <algorithm>
#include <cmath>

namespace spasix
{

float micRestThresholdDb (const std::vector<float>& mic, const std::vector<float>& pk, double fs)
{
    const int w = std::max (1, (int) (fs * 0.25));
    std::vector<float> dm, dp;
    for (size_t s = 0; s + (size_t) w <= std::min (mic.size(), pk.size()); s += (size_t) w)
    {
        double a = 0, b = 0;
        for (int i = 0; i < w; ++i) { a += (double) mic[s + (size_t) i] * mic[s + (size_t) i]; b += (double) pk[s + (size_t) i] * pk[s + (size_t) i]; }
        dm.push_back ((float) (10 * std::log10 (a / w + 1e-12)));
        dp.push_back ((float) (10 * std::log10 (b / w + 1e-12)));
    }
    if (dm.size() < 8) return -200.0f;
    auto sorted = dp; std::sort (sorted.begin(), sorted.end());
    const float guitarOn = sorted[sorted.size() * 4 / 10];
    std::vector<float> withGuitar;
    for (size_t k = 0; k < dm.size(); ++k) if (dp[k] > guitarOn) withGuitar.push_back (dm[k]);
    if (withGuitar.size() < 4) return -200.0f;
    std::sort (withGuitar.begin(), withGuitar.end());
    const float bleed = withGuitar[withGuitar.size() * 2 / 10], sing = withGuitar[withGuitar.size() * 8 / 10];
    if (sing - bleed < 6.0f) return -200.0f;   // the voice hardly stands out from the bleed: leave the mic alone
    return bleed + 0.35f * (sing - bleed);
}

std::vector<std::pair<double, float>> songLevelerCurve (const std::vector<float>& m, double fs, float range, float strength)
{
    std::vector<std::pair<double, float>> out;
    const int w = std::max (1, (int) (fs * 0.5));
    const size_t k = m.size() / (size_t) w;
    if (k < 8) return out;
    std::vector<float> db (k);
    for (size_t b = 0; b < k; ++b)
    {
        double e = 0;
        for (int i = 0; i < w; ++i) e += (double) m[b * (size_t) w + (size_t) i] * m[b * (size_t) w + (size_t) i];
        db[b] = (float) (10 * std::log10 (e / w + 1e-12));
    }
    auto act = db; std::sort (act.begin(), act.end());
    const float loud = act[act.size() * 95 / 100];
    std::vector<float> on; for (float d : db) if (d > loud - 25) on.push_back (d);
    std::sort (on.begin(), on.end());
    const float target = on[on.size() / 2];
    std::vector<float> g (k, 0.0f);
    float held = 0;
    const long half = 6;   // +-3 s
    for (size_t b = 0; b < k; ++b)
    {
        double sum = 0; int c = 0;
        for (long j = (long) b - half; j <= (long) b + half; ++j)
            if (j >= 0 && j < (long) k && db[(size_t) j] > loud - 25) { sum += std::pow (10.0, db[(size_t) j] / 10.0); ++c; }
        if (c > half) held = std::clamp (strength * (target - (float) (10 * std::log10 (sum / c))), -range, range);
        g[b] = held;
    }
    for (size_t b = 0; b < k; ++b)
    {
        float s2 = 0; int c = 0;
        for (long j = (long) b - 4; j <= (long) b + 4; ++j) if (j >= 0 && j < (long) k) { s2 += g[(size_t) j]; ++c; }
        out.push_back ({ ((double) b + 0.5) * 0.5, s2 / (float) c });
    }
    return out;
}

int micPickupLag (const std::vector<float>& mic, const std::vector<float>& pk, double fs, double maxMs)
{
    const size_t n = std::min (mic.size(), pk.size());
    if (n < (size_t) (fs * 4)) return 0;
    // the loudest 20 s (or what there is): the guitar is playing there
    const size_t len = std::min (n, (size_t) (fs * 20)), from = (n - len) / 2;
    const int maxLag = (int) (maxMs * fs / 1000.0);
    double best = 0; int bestLag = 0;
    double aa = 0, bb = 0;
    for (size_t i = from; i < from + len; ++i) { aa += (double) mic[i] * mic[i]; bb += (double) pk[i] * pk[i]; }
    for (int L = -maxLag; L <= maxLag; ++L)
    {
        double ab = 0;
        for (size_t i = from + (size_t) maxLag; i + (size_t) maxLag < from + len; ++i) ab += (double) mic[i + (size_t) (long) L] * pk[i];
        if (ab > best) { best = ab; bestLag = L; }
    }
    const double corr = best / std::sqrt (aa * bb + 1e-20);
    return corr > 0.25 ? bestLag : 0;   // the two clearly hear the same guitar
}

} // namespace spasix

namespace spasix
{
TempoReport analyseTempo (const float* x, int n, double fs)
{
    TempoReport r;
    const int h = std::max (1, (int) (fs * 0.005));   // 5 ms
    const int frames = n / h;
    if (frames < 400) return r;   // under 2 s
    std::vector<float> e ((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        double s = 0;
        for (int i = 0; i < h; ++i) s += (double) x[f * h + i] * x[f * h + i];
        e[(size_t) f] = (float) (10 * std::log10 (s / h + 1e-12));
    }
    auto sorted = e; std::nth_element (sorted.begin(), sorted.begin() + (long) sorted.size() * 3 / 10, sorted.end());
    const float floorDb = sorted[sorted.size() * 3 / 10] + 6.0f;
    std::vector<float> d ((size_t) frames, 0.0f);
    for (int f = 3; f < frames; ++f)
        d[(size_t) f] = e[(size_t) f] > floorDb ? std::max (0.0f, e[(size_t) f] - std::max ({ e[(size_t) f - 1], e[(size_t) f - 2], e[(size_t) f - 3] })) : 0.0f;
    // strong attacks, at least 120 ms apart
    std::vector<double> t;
    const int gap = 24;
    for (int f = gap; f + gap < frames; ++f)
    {
        if (d[(size_t) f] <= 6.0f) continue;
        bool peak = true;
        for (int k = f - gap; k <= f + gap && peak; ++k) if (d[(size_t) k] > d[(size_t) f]) peak = false;
        if (peak) t.push_back ((double) f * h / fs);
    }
    r.attacks = (int) t.size();
    if (t.size() < 6) return r;
    // the steady beat that fits the attacks best (60-130 bpm preferred: a quarter note, not an eighth)
    double bestScore = -1, bestP = 0, bestPhase = 0;
    for (double p = 60.0 / 180.0; p <= 60.0 / 50.0; p += 0.001)
    {
        double cs = 0, sn = 0;
        for (double v : t) { cs += std::cos (2 * 3.14159265358979 * v / p); sn += std::sin (2 * 3.14159265358979 * v / p); }
        const double coh = std::sqrt (cs * cs + sn * sn) / (double) t.size();
        const double bpm = 60.0 / p;
        const double pref = std::exp (-0.5 * std::pow (std::log2 (bpm / 92.0) / 0.9, 2.0));
        if (coh * pref > bestScore) { bestScore = coh * pref; bestP = p; bestPhase = std::atan2 (sn, cs); }
    }
    double cs = 0;
    std::vector<double> miss;
    for (double v : t)
    {
        double ph = 2 * 3.14159265358979 * v / bestP - bestPhase;
        ph = std::remainder (ph, 2 * 3.14159265358979);
        cs += std::cos (ph);
        // an attack on the half beat (an eighth) is on time too
        const double half = std::remainder (2 * 3.14159265358979 * v / (bestP * 0.5) - 2 * bestPhase, 2 * 3.14159265358979);
        miss.push_back (std::min (std::abs (ph) / (2 * 3.14159265358979) * bestP, std::abs (half) / (2 * 3.14159265358979) * bestP * 0.5) * 1000.0);
    }
    std::nth_element (miss.begin(), miss.begin() + (long) miss.size() / 2, miss.end());
    r.bpm = 60.0 / bestP;
    r.fit = cs / (double) t.size();
    r.typicalMissMs = miss[miss.size() / 2];
    r.feel = r.typicalMissMs < 20 ? TempoReport::Feel::Steady : r.typicalMissMs < 40 ? TempoReport::Feel::FairlySteady : TempoReport::Feel::Free;
    return r;
}
} // namespace spasix

namespace spasix
{
std::pair<double, double> musicBounds (const std::vector<float>& x, double fs)
{
    const int h = std::max (1, (int) (fs * 0.05));   // 50 ms
    const int n = (int) x.size() / h;
    if (n < 40) return { -1, -1 };
    std::vector<float> db ((size_t) n);
    for (int f = 0; f < n; ++f)
    {
        double e = 0;
        for (int i = 0; i < h; ++i) e += (double) x[(size_t) (f * h + i)] * x[(size_t) (f * h + i)];
        db[(size_t) f] = (float) (10 * std::log10 (e / h + 1e-12));
    }
    auto sorted = db; std::sort (sorted.begin(), sorted.end());
    const float ref = sorted[sorted.size() * 95 / 100];   // playing level
    const float thr = ref - 24.0f;
    // playing = at least 60 % of the next 1.5 s above the threshold (a knock or a breath is over in a moment)
    const int win = 30;
    auto playing = [&] (int f)
    {
        int on = 0, c = 0;
        for (int k = f; k < std::min (n, f + win); ++k) { on += db[(size_t) k] > thr ? 1 : 0; ++c; }
        return c > 0 && on >= c * 6 / 10;
    };
    int start = -1;
    for (int f = 0; f < n; ++f) if (db[(size_t) f] > thr && playing (f)) { start = f; break; }
    if (start < 0) return { -1, -1 };
    int last = start;
    for (int f = n - 1; f > start; --f)
    {
        // the last note: playing level held for a moment (going backwards)
        int on = 0, c = 0;
        for (int k = std::max (start, f - win + 1); k <= f; ++k) { on += db[(size_t) k] > thr ? 1 : 0; ++c; }
        if (db[(size_t) f] > thr && on >= c * 6 / 10) { last = f; break; }
    }
    // its ring: until the sound falls 40 dB under the playing level (or 4 s)
    int end = last;
    while (end + 1 < n && end - last < 80 && db[(size_t) end + 1] > ref - 40.0f) ++end;
    return { (double) start * h / fs, (double) (end + 1) * h / fs };
}
} // namespace spasix
