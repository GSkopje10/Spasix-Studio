#include "spasix/ToneMatch.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>

namespace spasix
{
namespace
{
    constexpr double pi = 3.14159265358979323846;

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
            const double ang = -2.0 * pi / (double) len;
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

    /** The take's most typical stretch: up to `seconds` of audio made of 2 s pieces spread over the whole take. */
    std::vector<float> excerpt (const std::vector<float>& x, double fs, double seconds)
    {
        const int piece = (int) (fs * 2.0);
        const int want = (int) (fs * seconds);
        if ((int) x.size() <= want) return x;
        const int pieces = want / piece;
        std::vector<float> out;
        out.reserve ((size_t) want);
        for (int p = 0; p < pieces; ++p)
        {
            const size_t start = (size_t) ((double) p / pieces * (double) (x.size() - (size_t) piece));
            out.insert (out.end(), x.begin() + (long) start, x.begin() + (long) start + piece);
        }
        return out;
    }

    std::vector<float> renderDry (const ChannelSettings& s, const std::vector<float>& in, double fs)
    {
        ChannelSettings t = s;
        t.reverbSend = 0.0f; t.delaySend = 0.0f; t.doubler = 0.0f;   // tone only, no space
        ChannelStrip st;
        st.prepare (fs, 512);
        st.setSettings (t);
        std::vector<float> L (512), R (512), out (in.size());
        for (size_t i = 0; i < in.size(); i += 512)
        {
            const int m = (int) std::min<size_t> (512, in.size() - i);
            std::fill (L.begin(), L.end(), 0.0f);   // the strip adds into its output
            std::fill (R.begin(), R.end(), 0.0f);
            st.process (in.data() + i, L.data(), R.data(), m);
            for (int j = 0; j < m; ++j) out[i + (size_t) j] = 0.5f * (L[(size_t) j] + R[(size_t) j]);
        }
        return out;
    }

    // the tone EQ bands the fit may move (the last EQ insert holds the tone; the channel EQ when there are no inserts)
    struct Handles { float* low = nullptr; std::vector<float*> presence; float* air = nullptr; };

    Handles handlesOf (ChannelSettings& s)
    {
        Handles h;
        for (auto it = s.inserts.rbegin(); it != s.inserts.rend(); ++it)
        {
            if (it->type != ModuleType::EQ) continue;
            for (auto& b : it->bands)
            {
                if (! b.on) continue;
                if (b.kind == EqBand::HighShelf && b.freq >= 7000.0f && h.air == nullptr) h.air = &b.gainDb;
                else if (b.kind == EqBand::Peak && b.freq >= 2000.0f && b.freq <= 6500.0f) h.presence.push_back (&b.gainDb);
                else if (b.kind == EqBand::LowShelf && b.freq <= 250.0f && h.low == nullptr) h.low = &b.gainDb;
            }
            if (h.air != nullptr || ! h.presence.empty()) break;   // the tone EQ found
        }
        // a low shelf can sit in an earlier clean-up EQ
        if (h.low == nullptr)
            for (auto& m : s.inserts)
                if (m.type == ModuleType::EQ)
                    for (auto& b : m.bands)
                        if (b.on && b.kind == EqBand::LowShelf && b.freq <= 250.0f && h.low == nullptr) h.low = &b.gainDb;
        if (s.inserts.empty())
        {
            h.low = &s.lowDb;
            h.presence = { &s.presenceDb };
            h.air = &s.airDb;
        }
        return h;
    }
}

ToneShares measureTone (const float* x, int n, double fs)
{
    ToneShares t;
    const int N = 4096;
    if (n < N * 4) return t;
    const int hop = N;
    const int frames = n / hop - 1;
    std::vector<float> rms ((size_t) frames);
    for (int f = 0; f < frames; ++f)
    {
        double e = 0;
        for (int i = 0; i < N; i += 2) { const float v = x[(size_t) (f * hop + i)]; e += (double) v * v; }
        rms[(size_t) f] = (float) (10.0 * std::log10 (e / (N / 2) + 1e-12));
    }
    auto sorted = rms;
    std::sort (sorted.begin(), sorted.end());
    const float floor = sorted[sorted.size() / 10];
    const float gate = std::max (floor + 15.0f, sorted[sorted.size() / 2] - 20.0f);

    std::vector<double> spec ((size_t) (N / 2 + 1), 0.0);
    std::vector<std::complex<float>> buf ((size_t) N);
    int used = 0;
    for (int f = 0; f < frames; ++f)
    {
        if (rms[(size_t) f] < gate) continue;
        for (int i = 0; i < N; ++i)
        {
            const float w = (float) (0.5 - 0.5 * std::cos (2.0 * pi * i / N));
            buf[(size_t) i] = x[(size_t) (f * hop + i)] * w;
        }
        fft (buf);
        for (int k = 0; k <= N / 2; ++k) spec[(size_t) k] += (double) std::norm (buf[(size_t) k]);
        ++used;
    }
    if (used < 4) return t;
    auto band = [&] (double lo, double hi)
    {
        double e = 0;
        for (int k = 1; k <= N / 2; ++k) { const double f = k * fs / N; if (f >= lo && f < hi) e += spec[(size_t) k]; }
        return e;
    };
    const double total = band (60.0, 20000.0) + 1e-30;
    auto share = [&] (double lo, double hi) { return (float) (10.0 * std::log10 (band (lo, hi) / total + 1e-12)); };
    t.low = share (80, 250); t.lowMid = share (250, 800); t.mid = share (800, 2500);
    t.presence = share (2500, 6000); t.sib = share (6000, 10000); t.air = share (10000, 20000);
    t.valid = true;
    return t;
}

ToneShares toneTarget (SourceType source)
{
    ToneShares t;
    t.valid = true;
    switch (source)
    {
        case SourceType::Vocal:
            t.low = -4.8f; t.lowMid = -2.7f; t.mid = -10.0f; t.presence = -14.5f; t.sib = -24.0f; t.air = -33.0f; break;
        case SourceType::AcousticGuitarDI:
        case SourceType::AcousticGuitarMic:
            t.low = -2.5f; t.lowMid = -9.0f; t.mid = -13.0f; t.presence = -15.0f; t.sib = -25.0f; t.air = -32.0f; break;
        case SourceType::OneMicCombined:
            t.low = -4.0f; t.lowMid = -3.5f; t.mid = -10.0f; t.presence = -15.0f; t.sib = -24.0f; t.air = -32.0f; break;
        default:
            t.valid = false; break;
    }
    return t;
}

std::string fitToneToRecording (ChannelSettings& s, const std::vector<float>& dry, double fs, SourceType source)
{
    const auto target = toneTarget (source);
    if (! target.valid || dry.size() < (size_t) (fs * 4.0)) return {};
    const auto ex = excerpt (dry, fs, 40.0);
    auto h = handlesOf (s);
    if (h.presence.empty() && h.air == nullptr && h.low == nullptr) return {};

    const float start[3] = { h.low ? *h.low : 0.0f, h.presence.empty() ? 0.0f : *h.presence[0], h.air ? *h.air : 0.0f };
    const bool voice = source == SourceType::Vocal || source == SourceType::OneMicCombined;
    // how far each control may move: voices never get more than +3 dB of top (the esses would sharpen)
    const float upLimit[3]   = { 6.0f, voice ? 3.0f : 6.0f, voice ? 3.0f : 6.0f };
    const float downLimit[3] = { 6.0f, 6.0f, 9.0f };
    float moved[3] = { 0, 0, 0 };
    ModuleSettings* deEsser = nullptr;
    for (auto& m : s.inserts) if (m.type == ModuleType::DeEsser) deEsser = &m;
    const float deEssStart = deEsser != nullptr ? deEsser->deEss.thresholdDb : 0.0f;
    auto nudge = [] (float& gain, float& total, float err, float k, float up, float down)
    {
        const float step = std::clamp (err * k, -down - total, up - total);
        const float before = gain;
        gain = std::clamp (gain + step, -12.0f, 10.0f);
        total += gain - before;
    };
    for (int iter = 0; iter < 3; ++iter)
    {
        const auto out = renderDry (s, ex, fs);
        const auto m = measureTone (out.data(), (int) out.size(), fs);
        if (! m.valid) break;
        // shares move together (they are relative to the total): correct gently and repeat
        const float eLow = target.low - m.low, ePres = target.presence - m.presence, eAir = target.air - m.air, eSib = target.sib - m.sib;
        if (voice && deEsser != nullptr && eSib < -1.0f)   // too much "s": the de-esser works harder, never the voice duller
            deEsser->deEss.thresholdDb = std::max (deEssStart - 8.0f, deEsser->deEss.thresholdDb + std::max (-4.0f, eSib * 1.5f));
        if (std::abs (eLow) < 1.0f && std::abs (ePres) < 1.0f && std::abs (eAir) < 1.5f) break;
        // a preset built for depth (Soul Power) keeps its chest: the fit may add warmth but never take it away
        const bool keepsDepth = s.chainName.find ("Soul Power") != std::string::npos;
        if (h.low != nullptr) nudge (*h.low, moved[0], eLow, 0.5f, upLimit[0], keepsDepth ? 0.0f : downLimit[0]);
        if (! h.presence.empty())
        {
            const float before = moved[1];
            for (size_t i = 0; i < h.presence.size(); ++i) { float t = before; nudge (*h.presence[i], t, ePres, 0.6f, upLimit[1], downLimit[1]); if (i == 0) moved[1] = t; }
        }
        if (h.air != nullptr) nudge (*h.air, moved[2], eAir, 0.5f, upLimit[2], downLimit[2]);
    }
    std::string note;
    auto add = [&] (const char* what, float from, float* now)
    {
        if (now == nullptr || std::abs (*now - from) < 0.5f) return;
        char b[64];
        std::snprintf (b, sizeof (b), "%s%s %+.1f dB", note.empty() ? "" : ", ", what, *now - from);
        note += b;
    };
    add ("depth", start[0], h.low);
    add ("presence", start[1], h.presence.empty() ? nullptr : h.presence[0]);
    add ("air", start[2], h.air);
    if (deEsser != nullptr && deEsser->deEss.thresholdDb < deEssStart - 0.5f)
    {
        char b[64];
        std::snprintf (b, sizeof (b), "%sde-esser %+.1f dB", note.empty() ? "" : ", ", deEsser->deEss.thresholdDb - deEssStart);
        note += b;
    }
    return note;
}

} // namespace spasix
