#include "spasix/Spectrum.h"

#include <algorithm>
#include <cmath>

namespace spasix
{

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
        const double ang = -2.0 * 3.14159265358979323846 / (double) len;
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

float Spectrum::freqOf (int band) { return 20.0f * std::pow (1000.0f, (float) band / (float) (bands - 1)); }
int Spectrum::bandOf (float hz)
{
    const float b = std::log (std::max (hz, 20.0f) / 20.0f) / std::log (1000.0f) * (float) (bands - 1);
    return std::clamp ((int) std::lround (b), 0, bands - 1);
}
float Spectrum::at (float hz) const { return db[(size_t) bandOf (hz)]; }

namespace
{
    constexpr int N = 4096;

    /** Power per FFT bin -> dB per log band (each band averages the bins between its edges). */
    Spectrum toBands (const std::vector<double>& power, double fs)
    {
        Spectrum s;
        const double binHz = fs / N;
        for (int b = 0; b < Spectrum::bands; ++b)
        {
            const double f = Spectrum::freqOf (b);
            const double lo = f / std::pow (1000.0, 0.5 / (Spectrum::bands - 1)), hi = f * std::pow (1000.0, 0.5 / (Spectrum::bands - 1));
            double p = 0;
            if (hi - lo < 2.0 * binHz)
            {
                // low down a band is narrower than the FFT bins: read the spectrum at the band's own frequency
                const double kf = std::clamp (f / binHz, 1.0, (double) (N / 2 - 2));
                const int k = (int) kf; const double fr = kf - k;
                p = std::max (power[(size_t) k] * (1.0 - fr) + power[(size_t) k + 1] * fr, std::max (power[(size_t) k], power[(size_t) k + 1]) * (fr < 0.5 ? 1.0 - fr : fr) * 0.98);
            }
            else
            {
                const int k0 = std::clamp ((int) std::lround (lo / binHz), 1, N / 2 - 1), k1 = std::clamp ((int) std::lround (hi / binHz), k0, N / 2 - 1);
                for (int k = k0; k <= k1; ++k) p = std::max (p, power[(size_t) k]);   // the strongest bin: a note reads at its real level
            }
            s.db[(size_t) b] = (float) (10.0 * std::log10 (p + 1e-14));
        }
        return s;
    }

    void addPower (const float* x, int n, std::vector<double>& power, std::vector<std::complex<float>>& buf)
    {
        std::fill (buf.begin(), buf.end(), std::complex<float> (0.0f, 0.0f));
        const int m = std::min (n, N);
        for (int i = 0; i < m; ++i)
        {
            const float w = 0.5f - 0.5f * std::cos (2.0f * 3.14159265f * (float) i / (float) (m - 1));
            buf[(size_t) i] = { x[i] * w, 0.0f };
        }
        fft (buf);
        const double norm = 16.0 / ((double) m * (double) m);   // Hann: a full-scale sine reads 0 dB
        for (int k = 0; k < N / 2; ++k) power[(size_t) k] += std::norm (buf[(size_t) k]) * norm;
    }
}

Spectrum spectrumOf (const float* x, int n, double fs)
{
    std::vector<double> power ((size_t) N / 2, 0.0);
    std::vector<std::complex<float>> buf ((size_t) N);
    if (n >= 64) addPower (x, n, power, buf);
    return toBands (power, fs);
}

Spectrum averageSpectrum (const float* x, int n, double fs)
{
    std::vector<double> power ((size_t) N / 2, 0.0);
    std::vector<std::complex<float>> buf ((size_t) N);
    std::vector<double> one ((size_t) N / 2, 0.0);
    // look at up to ~240 frames spread over the whole recording; skip near-silent ones
    const int frames = std::max (1, std::min (240, n / N));
    const int step = std::max (N, (n - N) / frames);
    double maxRms = 0;
    for (int s = 0; s + N <= n; s += step)
    {
        double e = 0; for (int i = 0; i < N; ++i) e += (double) x[s + i] * x[s + i];
        maxRms = std::max (maxRms, e / N);
    }
    int used = 0;
    for (int s = 0; s + N <= n; s += step)
    {
        double e = 0; for (int i = 0; i < N; ++i) e += (double) x[s + i] * x[s + i];
        if (e / N < maxRms * 0.003) continue;   // pauses don't count
        addPower (x + s, N, power, buf);
        ++used;
    }
    if (used == 0 && n >= 64) { addPower (x, std::min (n, N), power, buf); used = 1; }
    for (auto& p : power) p /= std::max (1, used);
    return toBands (power, fs);
}

std::vector<Clash> findClashes (const Spectrum& a, const Spectrum& b, float loHz, float hiHz)
{
    // both parts strong at the same place (within 15 dB of their own peak) = they fight there
    const float pa = *std::max_element (a.db.begin(), a.db.end()), pb = *std::max_element (b.db.begin(), b.db.end());
    std::vector<float> score ((size_t) Spectrum::bands, 0.0f);
    for (int k = 0; k < Spectrum::bands; ++k)
    {
        const float f = Spectrum::freqOf (k);
        if (f < loHz || f > hiHz) continue;
        const float ra = a.db[(size_t) k] - pa, rb = b.db[(size_t) k] - pb;
        const float both = std::min (ra, rb);   // the weaker of the two decides
        if (both > -15.0f) score[(size_t) k] = (both + 15.0f) / 15.0f;
    }
    std::vector<Clash> out;
    for (int k = 0; k < Spectrum::bands;)
    {
        if (score[(size_t) k] <= 0) { ++k; continue; }
        int e = k; float best = 0; int at = k;
        while (e < Spectrum::bands && score[(size_t) e] > 0) { if (score[(size_t) e] > best) { best = score[(size_t) e]; at = e; } ++e; }
        Clash c;
        c.hz = Spectrum::freqOf (at);
        c.severity = best;
        c.widthOct = std::max (0.3f, std::log2 (Spectrum::freqOf (e - 1) / Spectrum::freqOf (k)));
        out.push_back (c);
        k = e;
    }
    std::sort (out.begin(), out.end(), [] (const Clash& x, const Clash& y) { return x.severity > y.severity; });
    return out;
}

} // namespace spasix
