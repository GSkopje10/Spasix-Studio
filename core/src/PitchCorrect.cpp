#include "spasix/PitchCorrect.h"

#include <algorithm>

namespace spasix
{
namespace
{
    constexpr int detN = 1024;     // analysis window at fs / 2 (~43 ms at 48 kHz)
    constexpr int ring = 16384;    // delay line
    constexpr double pi = 3.14159265358979323846;
    const int majorScale[7] = { 0, 2, 4, 5, 7, 9, 11 };
    const int minorScale[7] = { 0, 2, 3, 5, 7, 8, 10 };
}

void PitchCorrector::prepare (double sampleRate)
{
    fs = sampleRate;
    detBuf.assign ((size_t) detN * 2, 0.0f);
    work.assign ((size_t) detN, 0.0f);
    diff.assign ((size_t) detN / 2 + 1, 0.0f);
    bufL.assign ((size_t) ring, 0.0f);
    bufR.assign ((size_t) ring, 0.0f);
    window = (int) (fs * 0.032);
    minDelay = (int) (fs * 0.002);
    reset();
}

void PitchCorrector::reset()
{
    std::fill (detBuf.begin(), detBuf.end(), 0.0f);
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    std::fill (bufR.begin(), bufR.end(), 0.0f);
    detPos = decimCount = hopCount = writePos = 0;
    decimAcc = 0.0f;
    phase = 0.5;
    ratio = targetRatio = 1.0f;
    wet = 0.0f;
    voiced = false;
    detectedMidi = prevMidi = 0.0f;
    lastCents = 0.0f;
}

void PitchCorrector::setParams (int k, int sc, float sp, float am)
{
    key = k; scale = sc;
    speed = std::clamp (sp, 0.0f, 1.0f);
    amount = std::clamp (am, 0.0f, 1.0f);
}

void PitchCorrector::detect() noexcept
{
    // newest detN decimated samples, in order
    for (int i = 0; i < detN; ++i) work[(size_t) i] = detBuf[(size_t) ((detPos + i) % (detN * 2))];
    double energy = 0;
    for (auto v : work) energy += (double) v * v;
    const double dfs = fs * 0.5;
    if (energy / detN < 1e-6) { voiced = false; return; }

    // YIN: cumulative mean normalised difference
    const int maxLag = std::min (detN / 2, (int) (dfs / 75.0)), minLag = std::max (2, (int) (dfs / 1000.0));
    const int W = detN - maxLag;
    diff[0] = 1.0f;
    double running = 0;
    int best = -1;
    for (int tau = 1; tau <= maxLag; ++tau)
    {
        double d = 0;
        for (int i = 0; i < W; ++i) { const float x = work[(size_t) i] - work[(size_t) (i + tau)]; d += (double) x * x; }
        running += d;
        diff[(size_t) tau] = running > 0 ? (float) (d * tau / running) : 1.0f;
    }
    for (int tau = minLag; tau < maxLag; ++tau)
        if (diff[(size_t) tau] < 0.15f) { while (tau + 1 < maxLag && diff[(size_t) tau + 1] < diff[(size_t) tau]) ++tau; best = tau; break; }
    if (best < 0) { voiced = false; return; }
    // parabolic refinement
    double t = best;
    if (best > 1 && best < maxLag)
    {
        const double a = diff[(size_t) best - 1], b = diff[(size_t) best], c = diff[(size_t) best + 1];
        const double den = a - 2 * b + c;
        if (std::abs (den) > 1e-9) t += 0.5 * (a - c) / den;
    }
    const float hz = (float) (dfs / t);
    prevMidi = detectedMidi;
    detectedMidi = 69.0f + 12.0f * std::log2 (hz / 440.0f);
    voiced = true;
}

float PitchCorrector::readTap (const std::vector<float>& buf, double delay) const noexcept
{
    double pos = (double) writePos - delay;
    while (pos < 0) pos += ring;
    const int i0 = (int) pos;
    const float frac = (float) (pos - i0);
    const float a = buf[(size_t) (i0 % ring)], b = buf[(size_t) ((i0 + 1) % ring)];
    return a + (b - a) * frac;
}

void PitchCorrector::processStereo (float* l, float* r, int n) noexcept
{
    const int hop = 256;   // a new pitch every ~10 ms
    const float glide = 1.0f - std::exp (-1.0f / (float) (fs * (0.004 + 0.16 * speed)));   // how fast the correction follows
    const float wetGlide = 1.0f - std::exp (-1.0f / (float) (fs * 0.03));
    const double nominal = minDelay + 0.5 * window;   // the dry signal is delayed the same, so they blend cleanly

    for (int i = 0; i < n; ++i)
    {
        const float mono = 0.5f * (l[i] + r[i]);
        decimAcc += mono;
        if (++decimCount == 2)
        {
            detBuf[(size_t) detPos] = decimAcc * 0.5f;
            detPos = (detPos + 1) % (detN * 2);
            decimAcc = 0.0f; decimCount = 0;
            if (++hopCount >= hop / 2)
            {
                hopCount = 0;
                detect();
                float cents = 0.0f;
                // fast pitch movement (a run, a slide, a scoop): hands off
                const bool moving = std::abs (detectedMidi - prevMidi) > 0.35f;
                if (voiced && ! moving)
                {
                    float target = std::round (detectedMidi);
                    if (key >= 0)
                    {
                        const int* sc = scale == 1 ? minorScale : majorScale;
                        float bestD = 99.0f;
                        for (int oct = -1; oct <= 1; ++oct)
                            for (int k = 0; k < 7; ++k)
                            {
                                const float cand = (float) (std::floor ((detectedMidi - key) / 12.0f) * 12 + key + sc[k] + 12 * oct);
                                if (std::abs (cand - detectedMidi) < bestD) { bestD = std::abs (cand - detectedMidi); target = cand; }
                            }
                    }
                    const float off = target - detectedMidi;
                    // only notes that are a little off: never pull a note more than 70 cents
                    if (std::abs (off) < 0.7f) cents = off * 100.0f * amount;
                }
                lastCents = cents;
                targetRatio = std::pow (2.0f, cents / 1200.0f);
            }
        }

        ratio += glide * (targetRatio - ratio);
        const bool correcting = std::abs (ratio - 1.0f) > 0.0003f;
        wet += wetGlide * ((correcting ? 1.0f : 0.0f) - wet);

        bufL[(size_t) writePos] = l[i];
        bufR[(size_t) writePos] = r[i];

        // two heads, half a window apart, sliding at (1 - ratio): the classic tape-head pitch shifter
        phase += (1.0 - ratio) / (double) window;
        if (phase >= 1.0) phase -= 1.0;
        if (phase < 0.0) phase += 1.0;
        const double p2 = std::fmod (phase + 0.5, 1.0);
        const double d1 = minDelay + phase * window, d2 = minDelay + p2 * window;
        const float g1 = (float) std::pow (std::sin (pi * phase), 2.0), g2 = (float) std::pow (std::sin (pi * p2), 2.0);
        const float wl = g1 * readTap (bufL, d1) + g2 * readTap (bufL, d2);
        const float wr = g1 * readTap (bufR, d1) + g2 * readTap (bufR, d2);
        const float dl = readTap (bufL, nominal), dr = readTap (bufR, nominal);

        writePos = (writePos + 1) % ring;
        l[i] = dl + wet * (wl - dl);
        r[i] = dr + wet * (wr - dr);
    }
}

} // namespace spasix
