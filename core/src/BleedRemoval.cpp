#include "spasix/BleedRemoval.h"
#include "spasix/Analysis.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <deque>

namespace spasix
{
namespace
{
    constexpr double pi = 3.14159265358979323846;
    constexpr int N = 2048, H = 512, K = N / 2 + 1;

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
            const double ang = (inverse ? 2.0 : -2.0) * pi / (double) len;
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
        if (inverse) for (auto& v : a) v /= (float) n;
    }

    struct Stft
    {
        std::vector<float> win;
        std::vector<std::complex<float>> buf;
        Stft() : win ((size_t) N), buf ((size_t) N)
        {
            for (int i = 0; i < N; ++i) win[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * pi * i / N));
        }
        /** spectrum (K bins) of the frame starting at `start` */
        void frame (const std::vector<float>& x, size_t start, std::vector<std::complex<float>>& out)
        {
            for (int i = 0; i < N; ++i) buf[(size_t) i] = x[start + (size_t) i] * win[(size_t) i];
            fft (buf, false);
            out.assign (buf.begin(), buf.begin() + K);
        }
    };

    /** moving average over `w` neighbours (centred), clamped at the edges */
    std::vector<float> smooth (const std::vector<float>& x, int w)
    {
        std::vector<float> y (x.size());
        const int h = w / 2;
        for (int i = 0; i < (int) x.size(); ++i)
        {
            double s = 0; int c = 0;
            for (int j = std::max (0, i - h); j <= std::min ((int) x.size() - 1, i + h); ++j) { s += x[(size_t) j]; ++c; }
            y[(size_t) i] = (float) (s / std::max (1, c));
        }
        return y;
    }
}

BleedRemovalReport removeGuitarBleed (std::vector<float>& vocal, const std::vector<float>& guitar, double fs)
{
    BleedRemovalReport rep;
    const size_t n = std::min (vocal.size(), guitar.size());
    if (n < (size_t) (fs * 6.0)) return rep;
    const int F = (int) ((n - N) / H) + 1;

    // ---- where you sing (a confident pitch), and the padded "near singing" zones
    const auto pitch = trackPitch (vocal.data(), (int) n, fs);
    std::vector<float> sing ((size_t) F, 0.0f);
    {
        size_t p = 0;
        for (int f = 0; f < F; ++f)
        {
            const double t = (f * H + N / 2) / fs;
            while (p + 1 < pitch.size() && pitch[p + 1].timeSec <= t) ++p;
            if (! pitch.empty()) sing[(size_t) f] = pitch[p].hz > 70.0f && pitch[p].confidence > 0.6f ? 1.0f : 0.0f;
        }
    }
    const auto nearS = smooth (sing, 31);
    const auto padS = smooth (sing, std::max (3, (int) (0.8 * fs / H)));

    Stft st;
    std::vector<std::complex<float>> V, G;
    const float ringA = (float) std::exp (-H / fs / 0.25);   // the room keeps ringing ~0.25 s after each string

    // ---- pass 1: how loud the guitar is, frame by frame
    std::vector<float> ge ((size_t) F);
    for (int f = 0; f < F; ++f)
    {
        st.frame (guitar, (size_t) f * H, G);
        double e = 0;
        for (auto& c : G) e += std::norm (c);
        ge[(size_t) f] = (float) e;
    }
    auto sorted = ge;
    std::nth_element (sorted.begin(), sorted.begin() + (long) (sorted.size() * 2 / 5), sorted.end());
    const float active = sorted[sorted.size() * 2 / 5];

    // ---- pass 2: learn how each frequency of the guitar arrives in the vocal mic (guitar-only moments)
    std::vector<double> sumV ((size_t) K, 0.0), sumM ((size_t) K, 0.0);
    std::vector<float> M ((size_t) K, 0.0f);
    int learnt = 0;
    for (int f = 0; f < F; ++f)
    {
        st.frame (guitar, (size_t) f * H, G);
        for (int k = 0; k < K; ++k) M[(size_t) k] = std::max (std::norm (G[(size_t) k]), ringA * M[(size_t) k]);
        if (nearS[(size_t) f] > 0.0f || ge[(size_t) f] <= active) continue;
        st.frame (vocal, (size_t) f * H, V);
        for (int k = 0; k < K; ++k) { sumV[(size_t) k] += std::norm (V[(size_t) k]); sumM[(size_t) k] += M[(size_t) k]; }
        ++learnt;
    }
    if (learnt < (int) (1.5 * fs / H)) return rep;   // under 1.5 s of guitar on its own: nothing reliable to learn from
    std::vector<float> R ((size_t) K);
    for (int k = 0; k < K; ++k) R[(size_t) k] = (float) (sumV[(size_t) k] / (sumM[(size_t) k] + 1e-12));
    R = smooth (R, 9);

    // the vocal mic's floor between phrases: 12 dB down, faded in and out over 0.15 s
    std::vector<float> gate ((size_t) F);
    for (int f = 0; f < F; ++f) gate[(size_t) f] = padS[(size_t) f] > 0.0f ? 1.0f : 0.251f;
    gate = smooth (gate, std::max (3, (int) (0.15 * fs / H)));

    // ---- pass 3: subtract, smooth the gains over 5 frames, rebuild
    constexpr float over = 3.0f;
    std::vector<float> out (n, 0.0f), norm (n, 0.0f);
    std::fill (M.begin(), M.end(), 0.0f);
    std::deque<std::vector<float>> gains;                       // raw gains of the last 5 frames
    std::deque<std::vector<std::complex<float>>> spectra;       // their vocal spectra
    std::vector<float> g ((size_t) K), gs ((size_t) K);
    std::vector<std::complex<float>> buf ((size_t) N);
    double eBetweenIn = 0, eBetweenOut = 0, eSingIn = 0, eSingOut = 0;
    const int kLo = (int) (150.0 * N / fs), kHi = (int) (4000.0 * N / fs);

    int front = 0;   // frame index of gains.front()
    auto emit = [&] (int f)   // frame f, averaged with up to 2 neighbours each side
    {
        const int lo = std::max (front, f - 2), hi = std::min (front + (int) gains.size() - 1, f + 2);
        for (int k = 0; k < K; ++k)
        {
            double s = 0;
            for (int j = lo; j <= hi; ++j) s += gains[(size_t) (j - front)][(size_t) k];
            gs[(size_t) k] = (float) (s / (double) (hi - lo + 1));
        }
        const auto& Vm = spectra[(size_t) (f - front)];
        const float gt = gate[(size_t) f];
        const bool learnFrame = nearS[(size_t) f] <= 0.0f && ge[(size_t) f] > active;
        for (int k = 0; k < K; ++k)
        {
            const float a = gs[(size_t) std::max (0, k - 1)], b = gs[(size_t) k], c = gs[(size_t) std::min (K - 1, k + 1)];
            const float gain = (a + b + c) / 3.0f * gt;
            const auto y = Vm[(size_t) k] * gain;
            if (learnFrame) { eBetweenIn += std::norm (Vm[(size_t) k]); eBetweenOut += std::norm (y); }
            if (sing[(size_t) f] > 0.0f && k >= kLo && k <= kHi) { eSingIn += std::norm (Vm[(size_t) k]); eSingOut += std::norm (y); }
            buf[(size_t) k] = y;
        }
        for (int k = K; k < N; ++k) buf[(size_t) k] = std::conj (buf[(size_t) (N - k)]);
        fft (buf, true);
        const size_t start = (size_t) f * H;
        for (int i = 0; i < N; ++i)
        {
            const float w = st.win[(size_t) i];
            out[start + (size_t) i] += buf[(size_t) i].real() * w;
            norm[start + (size_t) i] += w * w;
        }
    };

    for (int f = 0; f < F; ++f)
    {
        st.frame (guitar, (size_t) f * H, G);
        st.frame (vocal, (size_t) f * H, V);
        const float floor = nearS[(size_t) f] > 0.0f ? 0.25f : 0.08f;   // never hollow while singing
        for (int k = 0; k < K; ++k)
        {
            M[(size_t) k] = std::max (std::norm (G[(size_t) k]), ringA * M[(size_t) k]);
            const float pv = std::norm (V[(size_t) k]);
            const float bleed = M[(size_t) k] * R[(size_t) k] * over;
            g[(size_t) k] = std::max (floor, std::clamp (1.0f - bleed / (pv + 1e-12f), 0.0f, 1.0f));
        }
        gains.push_back (g);
        spectra.push_back (V);
        while (front < f - 4) { gains.pop_front(); spectra.pop_front(); ++front; }
        if (f >= 2) emit (f - 2);
    }
    for (int f = std::max (0, F - 2); f < F; ++f) emit (f);

    for (size_t i = 0; i < n; ++i)
        vocal[i] = norm[i] > 1e-3f ? out[i] / norm[i] : vocal[i] * gate[std::min ((size_t) F - 1, i / H)];

    rep.applied = true;
    rep.betweenPhrasesDb = eBetweenIn > 0 ? (float) (10.0 * std::log10 ((eBetweenOut + 1e-20) / eBetweenIn)) : 0.0f;
    rep.voiceChangeDb = eSingIn > 0 ? (float) (10.0 * std::log10 ((eSingOut + 1e-20) / eSingIn)) : 0.0f;
    return rep;
}

} // namespace spasix
