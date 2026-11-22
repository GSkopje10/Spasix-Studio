#pragma once

#include <complex>
#include <vector>

namespace spasix
{

/** Radix-2 FFT, in place (size must be a power of two). */
void fft (std::vector<std::complex<float>>& a);

/** A spectrum on a musical (log) frequency axis: `bands` points from 20 Hz to 20 kHz, in dB. */
struct Spectrum
{
    static constexpr int bands = 96;
    std::vector<float> db = std::vector<float> ((size_t) bands, -120.0f);
    static float freqOf (int band);           // centre frequency of a point
    static int   bandOf (float hz);
    float at (float hz) const;
};

/** One block (any length >= 64): the instantaneous spectrum (Hann window, zero-padded to 4096). */
Spectrum spectrumOf (const float* x, int n, double fs);

/** The long-term spectrum of a whole recording (averaged power, silent parts ignored). */
Spectrum averageSpectrum (const float* x, int n, double fs);

/** Where two parts fight for the same frequencies (both strong there): centre, how strong, how wide. */
struct Clash
{
    float hz = 0;        // where
    float severity = 0;  // 0..1
    float widthOct = 1;  // how wide (octaves)
};
std::vector<Clash> findClashes (const Spectrum& a, const Spectrum& b, float loHz = 60.0f, float hiHz = 8000.0f);

} // namespace spasix
