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
