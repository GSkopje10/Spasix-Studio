#include "spasix/Loudness.h"

#include <algorithm>
#include <cmath>

namespace spasix
{

void KWeighting::prepare (double fs)
{
    // Coefficient derivation as used by libebur128, valid for any sample rate.
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K  = std::tan (kPi * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        BiquadCoeffs c;
        c.b0 = (Vh + Vb * K / Q + K * K) / a0;
        c.b1 = 2.0 * (K * K - Vh) / a0;
        c.b2 = (Vh - Vb * K / Q + K * K) / a0;
        c.a1 = 2.0 * (K * K - 1.0) / a0;
        c.a2 = (1.0 - K / Q + K * K) / a0;
        shelf.setCoeffs (c);
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K  = std::tan (kPi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        BiquadCoeffs c;
        c.b0 = 1.0; c.b1 = -2.0; c.b2 = 1.0;
        c.a1 = 2.0 * (K * K - 1.0) / a0;
        c.a2 = (1.0 - K / Q + K * K) / a0;
        hp.setCoeffs (c);
    }
    reset();
}

static float energyToLufs (double meanSquare) { return (float) (-0.691 + 10.0 * std::log10 (std::max (meanSquare, 1.0e-20))); }

/** Gated integration over a set of block energies (BS.1770: absolute -70 LUFS gate, then relative gate). */
static float gatedLoudness (const std::vector<double>& blocks, float relativeGateLu)
{
    double sum = 0; int count = 0;
    for (double e : blocks)
        if (energyToLufs (e) > -70.0f) { sum += e; ++count; }
    if (count == 0) return -70.0f;

    const float relGate = energyToLufs (sum / count) + relativeGateLu;
    sum = 0; count = 0;
    for (double e : blocks)
        if (energyToLufs (e) > -70.0f && energyToLufs (e) > relGate) { sum += e; ++count; }
    return count == 0 ? -70.0f : energyToLufs (sum / count);
}

LoudnessResult measureLoudness (const float* const* channels, int numChannels, int numSamples, double fs)
{
    LoudnessResult res;
    numChannels = std::clamp (numChannels, 1, 2);
    if (numSamples <= 0) return res;

    // K-weighted squared signal summed over channels, accumulated into 100 ms sub-blocks
    const int sub = std::max (1, (int) std::lround (fs * 0.1));
    std::vector<double> subBlocks;
    subBlocks.reserve ((size_t) (numSamples / sub + 1));

    KWeighting kw[2];
    for (int c = 0; c < numChannels; ++c) kw[c].prepare (fs);

    double acc = 0; int accN = 0;
    float peak = 0;
    for (int i = 0; i < numSamples; ++i)
    {
        double e = 0;
        for (int c = 0; c < numChannels; ++c)
        {
            const float x = channels[c][i];
            peak = std::max (peak, std::abs (x));
            const float k = kw[c].process (x);
            e += (double) k * k;
        }
        acc += e;
        if (++accN == sub) { subBlocks.push_back (acc / sub); acc = 0; accN = 0; }
    }
    res.samplePeakDb = gainToDb (peak);

    // True-peak estimate: 4x oversampling with a windowed-sinc interpolator
    {
        constexpr int over = 4, taps = 12;   // taps per phase on each side
        float tp = peak;
        for (int c = 0; c < numChannels; ++c)
        {
            const float* x = channels[c];
            for (int i = taps; i < numSamples - taps; ++i)
            {
                if (std::abs (x[i]) < peak * 0.5f) continue;   // only near peaks: fast and sufficient
                for (int ph = 1; ph < over; ++ph)
                {
                    const double frac = (double) ph / over;
                    double s = 0;
                    for (int k = -taps + 1; k <= taps; ++k)
                    {
                        const double t = k - frac;
                        const double sinc = std::sin (kPi * t) / (kPi * t);
                        const double win  = 0.5 + 0.5 * std::cos (kPi * t / taps);
                        s += x[i + k] * sinc * win;
                    }
                    tp = std::max (tp, (float) std::abs (s));
                }
            }
        }
        res.truePeakDb = gainToDb (tp);
    }

    // Momentary blocks: 400 ms, 75 % overlap  -> 4 sub-blocks, hop 1 sub-block
    std::vector<double> momentary;
    for (size_t i = 3; i < subBlocks.size(); ++i)
        momentary.push_back ((subBlocks[i] + subBlocks[i - 1] + subBlocks[i - 2] + subBlocks[i - 3]) / 4.0);
    if (momentary.empty() && ! subBlocks.empty())
    {
        double s = 0; for (double v : subBlocks) s += v;
        momentary.push_back (s / (double) subBlocks.size());
    }
    res.integratedLufs = gatedLoudness (momentary, -10.0f);

    // Short-term: 3 s windows (30 sub-blocks)
    std::vector<double> shortTerm;
    for (size_t i = 29; i < subBlocks.size(); i += 1)
    {
        double s = 0;
        for (size_t k = i - 29; k <= i; ++k) s += subBlocks[k];
        shortTerm.push_back (s / 30.0);
    }
    float stMax = -70.0f;
    for (double e : shortTerm) stMax = std::max (stMax, energyToLufs (e));
    res.shortTermMaxLufs = shortTerm.empty() ? res.integratedLufs : stMax;

    // Loudness range: 10th..95th percentile of gated short-term values (relative gate -20 LU)
    if (shortTerm.size() > 2)
    {
        double sum = 0; int n = 0;
        for (double e : shortTerm) if (energyToLufs (e) > -70.0f) { sum += e; ++n; }
        if (n > 0)
        {
            const float gate = energyToLufs (sum / n) - 20.0f;
            std::vector<float> vals;
            for (double e : shortTerm) { const float l = energyToLufs (e); if (l > -70.0f && l > gate) vals.push_back (l); }
            if (vals.size() > 2)
            {
                std::sort (vals.begin(), vals.end());
                const auto at = [&] (double q) { return vals[(size_t) std::lround (q * (double) (vals.size() - 1))]; };
                res.loudnessRangeLu = at (0.95) - at (0.10);
            }
        }
    }
    return res;
}

void MomentaryLoudness::prepare (double fs)
{
    kl.prepare (fs); kr.prepare (fs);
    blockSamples = std::max (1, (int) (fs * 0.1));
    ring.assign (4, 0.0);
    blockSum = 0; blockCount = 0; ringPos = 0; lufs = -70.0f;
}

void MomentaryLoudness::process (const float* l, const float* r, int n) noexcept
{
    if (ring.empty()) return;
    for (int i = 0; i < n; ++i)
    {
        const float a = kl.process (l[i]);
        const float b = r != nullptr ? kr.process (r[i]) : a;
        blockSum += (double) a * a + (double) b * b;
        if (++blockCount >= blockSamples)
        {
            ring[(size_t) ringPos] = blockSum / blockSamples;
            ringPos = (ringPos + 1) % (int) ring.size();
            blockSum = 0; blockCount = 0;
            double s = 0; for (double v : ring) s += v;
            lufs = std::max (-70.0f, energyToLufs (s / (double) ring.size()));
        }
    }
}

} // namespace spasix
