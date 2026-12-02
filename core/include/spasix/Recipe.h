#pragma once

#include <utility>
#include <vector>

namespace spasix
{

/** The engineering steps from Claude's masters, so the AI Producer does exactly the same. */

/** The vocal mic between phrases: where it only hears the guitar (bleed) it can rest a few dB down.
    Returns the level (dB RMS, 20 ms) above which the singer is singing: between the bleed and the singing level. */
float micRestThresholdDb (const std::vector<float>& vocalMic, const std::vector<float>& guitar, double sampleRate);

/** The song leveler: a mastering engineer's hand on the whole mix - quiet sections up, loud ones down, over seconds.
    Returns (time s, gain dB) points every 0.5 s, smoothed; rangeDb caps the move. */
std::vector<std::pair<double, float>> songLevelerCurve (const std::vector<float>& mono, double sampleRate,
                                                        float rangeDb = 6.0f, float strength = 0.7f);

/** The same guitar on a mic and a pickup: how much later the mic hears it (samples; + = mic later). 0 = not sure. */
int micPickupLag (const std::vector<float>& mic, const std::vector<float>& pickup, double sampleRate, double maxMs = 10.0);

} // namespace spasix
