#pragma once

#include <algorithm>
#include <cmath>

namespace spasix
{
constexpr double kPi = 3.14159265358979323846;

inline float dbToGain (float db)    { return std::pow (10.0f, db / 20.0f); }
inline float gainToDb (float g)     { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }
inline float powerToDb (double p)   { return (float) (10.0 * std::log10 (std::max (p, 1.0e-20))); }

/** Second-order filter coefficients (RBJ "Audio EQ Cookbook"), normalised so a0 == 1. */
struct BiquadCoeffs
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    static BiquadCoeffs lowPass   (double fs, double hz, double q)                { return make (Kind::lowPass, fs, hz, q, 0.0); }
    static BiquadCoeffs highPass  (double fs, double hz, double q)                { return make (Kind::highPass, fs, hz, q, 0.0); }
    static BiquadCoeffs bandPass  (double fs, double hz, double q)                { return make (Kind::bandPass, fs, hz, q, 0.0); }
    static BiquadCoeffs peak      (double fs, double hz, double q, double gainDb) { return make (Kind::peak, fs, hz, q, gainDb); }
    static BiquadCoeffs lowShelf  (double fs, double hz, double q, double gainDb) { return make (Kind::lowShelf, fs, hz, q, gainDb); }
    static BiquadCoeffs highShelf (double fs, double hz, double q, double gainDb) { return make (Kind::highShelf, fs, hz, q, gainDb); }
    static BiquadCoeffs notch     (double fs, double hz, double q)                { return make (Kind::notch, fs, hz, q, 0.0); }

    /** Gain of this filter at a frequency, in dB (for drawing EQ curves). */
    double magnitudeDb (double fs, double hz) const
    {
        const double w = 2.0 * kPi * hz / fs;
        const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        return 10.0 * std::log10 ((nr * nr + ni * ni) / std::max (1e-30, dr * dr + di * di) + 1e-30);
    }

private:
    enum class Kind { lowPass, highPass, bandPass, peak, lowShelf, highShelf, notch };

    static BiquadCoeffs make (Kind kind, double fs, double hz, double q, double gainDb)
    {
        hz = std::clamp (hz, 10.0, fs * 0.49);
        q  = std::max (q, 0.05);

        const double w0    = 2.0 * kPi * hz / fs;
        const double cw    = std::cos (w0);
        const double sw    = std::sin (w0);
        const double alpha = sw / (2.0 * q);
        const double A     = std::pow (10.0, gainDb / 40.0);
        const double sqA2  = 2.0 * std::sqrt (A) * alpha;

        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

        switch (kind)
        {
            case Kind::lowPass:
                b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
                a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
                break;
            case Kind::highPass:
                b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
                a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
                break;
            case Kind::bandPass:
                b0 = alpha; b1 = 0; b2 = -alpha;
                a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
                break;
            case Kind::notch:
                b0 = 1; b1 = -2 * cw; b2 = 1;
                a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
                break;
            case Kind::peak:
                b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
                a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
                break;
            case Kind::lowShelf:
                b0 = A * ((A + 1) - (A - 1) * cw + sqA2);
                b1 = 2 * A * ((A - 1) - (A + 1) * cw);
                b2 = A * ((A + 1) - (A - 1) * cw - sqA2);
                a0 = (A + 1) + (A - 1) * cw + sqA2;
                a1 = -2 * ((A - 1) + (A + 1) * cw);
                a2 = (A + 1) + (A - 1) * cw - sqA2;
                break;
            case Kind::highShelf:
                b0 = A * ((A + 1) + (A - 1) * cw + sqA2);
                b1 = -2 * A * ((A - 1) + (A + 1) * cw);
                b2 = A * ((A + 1) + (A - 1) * cw - sqA2);
                a0 = (A + 1) - (A - 1) * cw + sqA2;
                a1 = 2 * ((A - 1) - (A + 1) * cw);
                a2 = (A + 1) - (A - 1) * cw - sqA2;
                break;
        }

        BiquadCoeffs c;
        c.b0 = b0 / a0; c.b1 = b1 / a0; c.b2 = b2 / a0;
        c.a1 = a1 / a0; c.a2 = a2 / a0;
        return c;
    }
};

/** Transposed direct form II biquad, one channel. */
class Biquad
{
public:
    void setCoeffs (const BiquadCoeffs& c) noexcept { k = c; }
    void reset() noexcept                           { z1 = z2 = 0.0; }

    float process (float x) noexcept
    {
        const double y = k.b0 * x + z1;
        z1 = k.b1 * x - k.a1 * y + z2;
        z2 = k.b2 * x - k.a2 * y;
        return (float) y;
    }

    void process (float* data, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
            data[i] = process (data[i]);
    }

private:
    BiquadCoeffs k;
    double z1 = 0.0, z2 = 0.0;
};

/** One-pole smoothing coefficient for a time constant in milliseconds. */
inline float timeCoeff (double fs, double ms)
{
    if (ms <= 0.0) return 0.0f;
    return (float) std::exp (-1.0 / (ms * 0.001 * fs));
}

} // namespace spasix
