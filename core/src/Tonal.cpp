#include "spasix/Tonal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace spasix
{

const char* toString (TonalStyle s)
{
    switch (s)
    {
        case TonalStyle::Acoustic: return "Acoustic / ballad";
        case TonalStyle::Pop:      return "Pop";
        case TonalStyle::SoulRnB:  return "Soul / R&B";
        case TonalStyle::Rock:     return "Rock";
        case TonalStyle::HipHop:   return "Hip-hop / urban";
    }
    return "";
}

float tonalTargetDb (TonalStyle s, float hz)
{
    // long-term spectra of finished, released songs (1/3-octave, 0 dB at 1 kHz)
    static const float f[] = { 30, 60, 120, 250, 500, 1000, 2000, 4000, 8000, 16000 };
    static const float t[numTonalStyles][10] = {
        { -2.0f, 3.0f, 5.0f, 4.5f, 2.5f, 0.0f, -2.5f, -6.0f, -10.0f, -18.0f },   // acoustic / ballad
        {  4.0f, 7.0f, 7.0f, 5.0f, 2.5f, 0.0f, -3.0f, -6.5f, -10.0f, -17.0f },   // pop
        {  5.0f, 8.0f, 7.5f, 5.0f, 2.5f, 0.0f, -3.0f, -6.5f, -10.5f, -17.0f },   // soul / R&B
        {  2.0f, 6.0f, 7.0f, 5.0f, 2.5f, 0.0f, -2.0f, -5.0f,  -9.0f, -16.0f },   // rock
        {  8.0f, 11.0f, 9.0f, 5.0f, 2.0f, 0.0f, -3.0f, -6.5f, -10.0f, -16.0f },  // hip-hop
    };
    const int si = std::clamp ((int) s, 0, numTonalStyles - 1);
    if (hz <= f[0]) return t[si][0];
    if (hz >= f[9]) return t[si][9];
    for (int k = 0; k < 9; ++k)
        if (hz <= f[k + 1])
        {
            const float a = std::log (hz / f[k]) / std::log (f[k + 1] / f[k]);
            return t[si][k] + a * (t[si][k + 1] - t[si][k]);
        }
    return 0.0f;
}

const char* TonalReport::regionName (int r)
{
    static const char* n[] = { "Lows (bass, kick)", "Low-mids (mud, boxy)", "Mids (body of voice and guitar)", "Presence (words, clarity)", "Air (shine, breath)" };
    return n[std::clamp (r, 0, regions - 1)];
}
float TonalReport::regionLowHz (int r)  { static const float v[] = { 30, 150, 500, 2000, 6000 };  return v[std::clamp (r, 0, regions - 1)]; }
float TonalReport::regionHighHz (int r) { static const float v[] = { 150, 500, 2000, 6000, 16000 }; return v[std::clamp (r, 0, regions - 1)]; }

TonalReport analyseTonal (const Spectrum& mix, TonalStyle style)
{
    TonalReport r;
    // 1/3-octave smoothing (the raw curve is peaky: single notes)
    const int span = std::max (1, Spectrum::bands / 30 / 2);
    for (int k = 0; k < Spectrum::bands; ++k)
    {
        double p = 0; int c = 0;
        for (int j = std::max (0, k - span); j <= std::min (Spectrum::bands - 1, k + span); ++j) { p += std::pow (10.0, mix.db[(size_t) j] / 10.0); ++c; }
        r.smoothed.db[(size_t) k] = (float) (10.0 * std::log10 (p / std::max (1, c) + 1e-14));
    }
    // line up at the mids (500 Hz - 2 kHz), where every style agrees
    double off = 0; int c = 0;
    for (int k = 0; k < Spectrum::bands; ++k)
    {
        const float f = Spectrum::freqOf (k);
        if (f >= 500 && f <= 2000) { off += r.smoothed.db[(size_t) k] - tonalTargetDb (style, f); ++c; }
    }
    off /= std::max (1, c);
    for (auto& v : r.smoothed.db) v -= (float) off;
    for (int g = 0; g < TonalReport::regions; ++g)
    {
        double d = 0; int n = 0;
        for (int k = 0; k < Spectrum::bands; ++k)
        {
            const float f = Spectrum::freqOf (k);
            if (f >= TonalReport::regionLowHz (g) && f < TonalReport::regionHighHz (g)) { d += r.smoothed.db[(size_t) k] - tonalTargetDb (style, f); ++n; }
        }
        r.deviationDb[(size_t) g] = (float) (d / std::max (1, n));
    }
    auto say = [&] (int g, const char* more, const char* less)
    {
        const float d = r.deviationDb[(size_t) g];
        if (d > 2.0f) r.advice.push_back (std::string (TonalReport::regionName (g)) + ": " + more);
        else if (d < -2.0f) r.advice.push_back (std::string (TonalReport::regionName (g)) + ": " + less);
    };
    say (0, "heavier than released songs - can boom on big speakers", "lighter than released songs - can sound thin on good speakers");
    say (1, "too much - the song can sound muddy or boxy", "a little hollow");
    say (2, "forward - can tire the ears", "scooped - the voice and guitar can lose their body");
    say (3, "forward - can sound harsh or shouty", "the words may not cut through on phones");
    say (4, "bright - check the 's' sounds and the cymbals", "dark - a touch of air would open it up");
    return r;
}

float masterToneDb (const MasterSettings& s, double fs, float hz)
{
    double db = 0;
    db += BiquadCoeffs::lowShelf (fs, 110.0, 0.7, 3.0 * std::clamp (s.lowEnd, -1.0f, 1.0f)).magnitudeDb (fs, hz);
    db += BiquadCoeffs::highShelf (fs, 7000.0, 0.6, 3.0 * std::clamp (s.brightness, -1.0f, 1.0f)).magnitudeDb (fs, hz);
    db += BiquadCoeffs::peak (fs, 300.0, 0.9, 3.0 * std::clamp (s.lowMid, -1.0f, 1.0f)).magnitudeDb (fs, hz);
    db += BiquadCoeffs::peak (fs, 3000.0, 0.8, 3.0 * std::clamp (s.presence, -1.0f, 1.0f)).magnitudeDb (fs, hz);
    return (float) db;
}

MasterSettings matchTonal (const MasterSettings& current, const TonalReport& r, std::vector<std::string>& what)
{
    MasterSettings m = current;
    auto adjust = [&] (float& control, float deviation, const char* name)
    {
        if (std::abs (deviation) < 1.5f) return;
        const float before = control;
        control = std::clamp (control - std::clamp (deviation, -3.0f, 3.0f) / 3.0f, -1.0f, 1.0f);   // each control: +/-1 = +/-3 dB
        if (std::abs (control - before) > 0.01f)
        {
            char buf[96];
            std::snprintf (buf, sizeof (buf), "%s %s %.1f dB", name, control > before ? "up" : "down", std::abs (control - before) * 3.0f);
            what.push_back (buf);
        }
    };
    adjust (m.lowEnd,     r.deviationDb[0], "Low end");
    adjust (m.lowMid,     r.deviationDb[1], "Low-mids");
    adjust (m.presence,   r.deviationDb[3], "Presence");
    adjust (m.brightness, r.deviationDb[4], "Air");
    if (what.empty()) what.push_back ("Already close to released songs of this style - nothing to change.");
    return m;
}

} // namespace spasix
