#include "spasix/ChannelStrip.h"

#include <cmath>

namespace spasix
{

void ChannelStrip::prepare (double sampleRate, int maxBlockSize)
{
    fs = sampleRate;
    dry.assign ((size_t) maxBlockSize, 0.0f);
    wetL.assign ((size_t) maxBlockSize, 0.0f);
    wetR.assign ((size_t) maxBlockSize, 0.0f);
    send.assign ((size_t) maxBlockSize, 0.0f);

    gate.prepare (fs);
    ampSim.prepare (fs);
    acoustic.prepare (fs);
    deEsser.prepare (fs);
    comp.prepare (fs);
    comp2.prepare (fs);
    saturator.prepare (fs);
    delay.prepare (fs);
    reverb.prepare (fs);
    setSettings (settings);
    reset();
}

void ChannelStrip::reset()
{
    for (auto* b : { &hpf1, &hpf2, &low, &mud, &presence, &air }) b->reset();
    gate.reset(); ampSim.reset(); acoustic.reset(); deEsser.reset();
    comp.reset(); comp2.reset(); saturator.reset(); delay.reset(); reverb.reset();
    peak = 0; grDb = 0;
}

void ChannelStrip::setSettings (const ChannelSettings& s)
{
    settings = s;
    updateFilters();
    gate.setParams (s.gate);
    ampSim.setModel (s.amp, s.ampDrive, s.ampTone);
    acoustic.setAmount (s.acousticBody);
    deEsser.setParams (s.deEss);
    comp.setParams (s.comp);
    comp2.setParams (s.comp2);
    saturator.setAmount (s.warmth);
    delay.setParams (s.delay);
    reverb.setParams (s.reverb);
}

void ChannelStrip::updateFilters()
{
    // 4th-order Butterworth high-pass (two stages)
    hpf1.setCoeffs (BiquadCoeffs::highPass (fs, settings.hpfHz, 0.5412));
    hpf2.setCoeffs (BiquadCoeffs::highPass (fs, settings.hpfHz, 1.3066));
    low.setCoeffs (BiquadCoeffs::lowShelf (fs, settings.lowHz, 0.7, settings.lowDb));
    mud.setCoeffs (BiquadCoeffs::peak (fs, settings.mudHz, 1.2, settings.mudDb));
    presence.setCoeffs (BiquadCoeffs::peak (fs, settings.presenceHz, 0.9, settings.presenceDb));
    air.setCoeffs (BiquadCoeffs::highShelf (fs, settings.airHz, 0.7, settings.airDb));
}

void ChannelStrip::process (const float* in, float* outL, float* outR, int n) noexcept
{
    if (n > (int) dry.size()) n = (int) dry.size();

    const ChannelSettings& s = settings;
    const float inGain = dbToGain (s.inputGainDb);
    float blockPeak = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        float x = in[i] * inGain;
        if (s.hpfOn)  x = hpf2.process (hpf1.process (x));
        if (s.gateOn) x = gate.processSample (x);
        if (s.amp != AmpModel::Off) x = ampSim.processSample (x);
        if (s.acousticBody > 0.0f)  x = acoustic.processSample (x);
        x = air.process (presence.process (mud.process (low.process (x))));
        if (s.deEssOn) x = deEsser.processSample (x);
        if (s.compOn)  x = comp.processSample (x);
        if (s.comp2On) x = comp2.processSample (x);
        x = saturator.processSample (x);
        dry[(size_t) i] = x;
    }

    const float fader = s.mute ? 0.0f : dbToGain (s.faderDb);
    // constant-power pan law
    const float angle = (std::clamp (s.pan, -1.0f, 1.0f) + 1.0f) * 0.25f * (float) kPi;
    const float gl = std::cos (angle) * fader * 1.41421356f;
    const float gr = std::sin (angle) * fader * 1.41421356f;

    std::fill (wetL.begin(), wetL.begin() + n, 0.0f);
    std::fill (wetR.begin(), wetR.begin() + n, 0.0f);

    // sends are post-fader
    if (s.delaySend > 0.0f)
    {
        for (int i = 0; i < n; ++i) send[(size_t) i] = dry[(size_t) i] * s.delaySend * fader;
        delay.process (send.data(), wetL.data(), wetR.data(), n);
    }
    if (s.reverbSend > 0.0f)
    {
        for (int i = 0; i < n; ++i) send[(size_t) i] = dry[(size_t) i] * s.reverbSend * fader;
        reverb.process (send.data(), wetL.data(), wetR.data(), n);
    }

    for (int i = 0; i < n; ++i)
    {
        const float l = dry[(size_t) i] * gl + wetL[(size_t) i];
        const float r = dry[(size_t) i] * gr + wetR[(size_t) i];
        outL[i] += l;
        outR[i] += r;
        blockPeak = std::max (blockPeak, std::max (std::abs (l), std::abs (r)));
    }

    peak = blockPeak;
    grDb = (s.compOn ? comp.getGainReductionDb() : 0.0f) + (s.comp2On ? comp2.getGainReductionDb() : 0.0f);
}

} // namespace spasix
