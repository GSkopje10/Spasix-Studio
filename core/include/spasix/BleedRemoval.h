#pragma once

#include <vector>

namespace spasix
{

struct BleedRemovalReport
{
    bool applied = false;           // false: the vocal mic hardly heard the guitar (or there was nothing to learn from)
    float betweenPhrasesDb = 0;     // how much the guitar went down in the vocal mic where you don't sing
    float voiceChangeDb = 0;        // how much the voice itself changed while singing (should stay below ~0.3 dB)
};

/** Takes the guitar out of the vocal mic, offline, after recording.
    The guitar's own track (pickup, DI or its mic) is the reference: SpasiX learns how loud each frequency of the
    guitar arrives in the vocal mic during the guitar-only moments, then
      1. lowers that estimated guitar sound in every moment (a gentle spectral subtraction, smoothed so nothing warbles),
      2. turns the vocal mic down by 12 dB between phrases (breaths and word starts are kept with 0.4 s of padding).
    While you sing the voice is never cut deeper than -12 dB in any band, so it keeps its body.
    vocal and guitar must be the same length and sample rate; the vocal is changed in place. */
BleedRemovalReport removeGuitarBleed (std::vector<float>& vocal, const std::vector<float>& guitar, double sampleRate);

} // namespace spasix
