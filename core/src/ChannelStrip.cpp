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
    stL.assign ((size_t) maxBlockSize, 0.0f);
    stR.assign ((size_t) maxBlockSize, 0.0f);
    gainRamp.assign ((size_t) maxBlockSize, 0.0f);
    oldL.assign ((size_t) maxBlockSize, 0.0f);
    oldR.assign ((size_t) maxBlockSize, 0.0f);
    fadeLen = std::max (1, (int) (sampleRate * 0.04));
    fadeLeft = 0;
    lastGain = -1.0f;
    maxBlock = maxBlockSize;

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

std::vector<ModuleSettings> ChannelStrip::extrasFor (const ChannelSettings& s)
{
    std::vector<ModuleSettings> ex;
    if (s.exciter > 0.0f)
    {
        ModuleSettings m; m.type = ModuleType::Exciter; m.drive = s.exciter * 0.5f; m.freqHz = 3200.0f;
        ex.push_back (m);
    }
    if (s.doubler > 0.0f)
    {
        ModuleSettings m; m.type = ModuleType::Doubler; m.mix = s.doubler * 0.6f;
        ex.push_back (m);
    }
    return ex;
}

ChannelStrip::Prepared ChannelStrip::prepareChains (const ChannelSettings& s) const
{
    Prepared p;
    if (! chain.matches (s.inserts)) { p.chain.set (s.inserts, fs, maxBlock); p.newChain = true; }
    const auto ex = extrasFor (s);
    if (! extras.matches (ex)) { p.extras.set (ex, fs, maxBlock); p.newExtras = true; }
    return p;
}

void ChannelStrip::applySettings (const ChannelSettings& s, Prepared&& p)
{
    const bool hadRack = ! settings.inserts.empty();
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
    if (p.newChain)
    {
        // the old effects fade out while the new ones fade in
        oldChain = std::move (chain);
        chain = std::move (p.chain);
        fadeLeft = (hadRack && ! s.inserts.empty() && ! oldChain.empty()) ? fadeLen : 0;
        if (fadeLeft == 0) oldChain.clear();
    }
    else chain.update (s.inserts);
    if (p.newExtras) extras = std::move (p.extras);
    else extras.update (extrasFor (s));
}

void ChannelStrip::setSettings (const ChannelSettings& s)
{
    applySettings (s, prepareChains (s));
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
    const bool rack = ! s.inserts.empty();
    float blockPeak = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        float x = in[i] * inGain;
        if (! bypassed)
        {
            if (s.hpfOn)  x = hpf2.process (hpf1.process (x));
            if (s.gateOn) x = gate.processSample (x);
            if (s.amp != AmpModel::Off) x = ampSim.processSample (x);
            if (s.acousticBody > 0.0f)  x = acoustic.processSample (x);
            if (! rack)
            {
                x = air.process (presence.process (mud.process (low.process (x))));
                if (s.deEssOn) x = deEsser.processSample (x);
                if (s.compOn)  x = comp.processSample (x);
                if (s.comp2On) x = comp2.processSample (x);
                x = saturator.processSample (x);
            }
        }
        dry[(size_t) i] = x;
    }

    // fader (+ automation), gliding from where the last block ended so moves never click
    const float target = (s.mute || autoDb <= -40.0f) ? 0.0f : dbToGain (s.faderDb + autoDb);
    const float panNow = std::clamp (std::isnan (autoPan) ? s.pan : autoPan, -1.0f, 1.0f);
    const float roomNow = std::isnan (autoRoom) ? s.roomSend : std::clamp (autoRoom, 0.0f, 1.0f);
    if (lastGain < 0.0f) { lastGain = target; lastPan = panNow; lastRoom = roomNow; }
    const int rampN = std::min (n, (int) gainRamp.size());
    for (int i = 0; i < rampN; ++i) gainRamp[(size_t) i] = lastGain + (target - lastGain) * (float) (i + 1) / (float) n;
    const float roomFrom = lastRoom;
    const bool panMoves = std::abs (panNow - lastPan) > 1.0e-4f;
    const float panFrom = lastPan;
    lastGain = target; lastPan = panNow; lastRoom = roomNow;

    // constant-power pan law
    const float angle = (panNow + 1.0f) * 0.25f * (float) kPi;
    const float gl = std::cos (angle) * 1.41421356f;
    const float gr = std::sin (angle) * 1.41421356f;

    // stereo stage: inserts (imported chains), exciter, doubler
    if (panMoves)
        for (int i = 0; i < n; ++i)
        {
            const float a = (panFrom + (panNow - panFrom) * (float) (i + 1) / (float) n + 1.0f) * 0.25f * (float) kPi;
            stL[(size_t) i] = dry[(size_t) i] * std::cos (a) * 1.41421356f;
            stR[(size_t) i] = dry[(size_t) i] * std::sin (a) * 1.41421356f;
        }
    else
        for (int i = 0; i < n; ++i) { stL[(size_t) i] = dry[(size_t) i] * gl; stR[(size_t) i] = dry[(size_t) i] * gr; }
    if (! bypassed)
    {
        if (rack && fadeLeft > 0 && (int) oldL.size() >= n)
        {
            // just changed: the old effects keep playing and fade out under the new ones (no click, no gap)
            std::copy (stL.begin(), stL.begin() + n, oldL.begin());
            std::copy (stR.begin(), stR.begin() + n, oldR.begin());
            oldChain.process (oldL.data(), oldR.data(), n, bpm);
            chain.process (stL.data(), stR.data(), n, bpm);
            for (int i = 0; i < n; ++i)
            {
                const float a = 1.0f - (float) std::max (0, fadeLeft - i) / (float) fadeLen;   // 0 -> 1
                stL[(size_t) i] = stL[(size_t) i] * a + oldL[(size_t) i] * (1.0f - a);
                stR[(size_t) i] = stR[(size_t) i] * a + oldR[(size_t) i] * (1.0f - a);
            }
            fadeLeft = std::max (0, fadeLeft - n);
        }
        else if (rack) chain.process (stL.data(), stR.data(), n, bpm);
        extras.process (stL.data(), stR.data(), n, bpm);
    }

    std::fill (wetL.begin(), wetL.begin() + n, 0.0f);
    std::fill (wetR.begin(), wetR.begin() + n, 0.0f);

    // sends are post-fader, fed from the processed signal
    if (! bypassed && s.delaySend > 0.0f)
    {
        for (int i = 0; i < n; ++i) send[(size_t) i] = 0.5f * (stL[(size_t) i] + stR[(size_t) i]) * s.delaySend * gainRamp[(size_t) i];
        delay.process (send.data(), wetL.data(), wetR.data(), n);
    }
    if (! bypassed && s.reverbSend > 0.0f)
    {
        for (int i = 0; i < n; ++i) send[(size_t) i] = 0.5f * (stL[(size_t) i] + stR[(size_t) i]) * s.reverbSend * gainRamp[(size_t) i];
        reverb.process (send.data(), wetL.data(), wetR.data(), n);
    }

    if (roomBus != nullptr && ! bypassed && (roomNow > 0.0f || roomFrom > 0.0f))
        for (int i = 0; i < n; ++i)
        {
            const float rs = roomFrom + (roomNow - roomFrom) * (float) (i + 1) / (float) n;
            roomBus[i] += 0.5f * (stL[(size_t) i] + stR[(size_t) i]) * rs * gainRamp[(size_t) i];
        }

    for (int i = 0; i < n; ++i)
    {
        const float l = stL[(size_t) i] * gainRamp[(size_t) i] + wetL[(size_t) i];
        const float r = stR[(size_t) i] * gainRamp[(size_t) i] + wetR[(size_t) i];
        outL[i] += l;
        outR[i] += r;
        blockPeak = std::max (blockPeak, std::max (std::abs (l), std::abs (r)));
    }

    peak = blockPeak;
    grDb = rack ? 0.0f : (s.compOn ? comp.getGainReductionDb() : 0.0f) + (s.comp2On ? comp2.getGainReductionDb() : 0.0f);
}

} // namespace spasix
