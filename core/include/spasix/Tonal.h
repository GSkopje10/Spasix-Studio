#pragma once

#include "Spectrum.h"
#include "Mastering.h"

#include <array>
#include <string>
#include <vector>

namespace spasix
{

/** Tonal balance (like Ozone's): how the whole song's sound spreads from the deep lows to the air,
    compared with what finished, released songs of a style look like. */
enum class TonalStyle { Acoustic, Pop, SoulRnB, Rock, HipHop };
inline constexpr int numTonalStyles = 5;
const char* toString (TonalStyle s);

/** The target shape (dB, 0 at 1 kHz) of a style at a frequency. */
float tonalTargetDb (TonalStyle s, float hz);

struct TonalReport
{
    static constexpr int regions = 5;   // deep lows, low-mids (mud), mids, presence, air
    std::array<float, regions> deviationDb {};   // + = more than released songs, - = less
    static const char* regionName (int r);
    static float regionLowHz (int r);
    static float regionHighHz (int r);
    Spectrum smoothed;     // the song's curve, smoothed and lined up at 1 kHz with the target
    std::vector<std::string> advice;
};

TonalReport analyseTonal (const Spectrum& mix, TonalStyle style);

/** What the master's tone controls (low end, low-mids, presence, air) do at a frequency, in dB. */
float masterToneDb (const MasterSettings& m, double fs, float hz);

/** Moves the master's tone controls (low end, low-mids, presence, brightness) so the song gets closer to the target -
    gently: at most +/- 3 dB per region, and only where it is clearly off (more than 1.5 dB). */
MasterSettings matchTonal (const MasterSettings& current, const TonalReport& r, std::vector<std::string>& what);

} // namespace spasix
