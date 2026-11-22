#include "spasix/Mastering.h"
#include "spasix/Loudness.h"

#include <cmath>

namespace spasix
{

const char* toString (MasterTarget t)
{
    switch (t)
    {
        case MasterTarget::Spotify:     return "Spotify / Streaming (-14 LUFS)";
        case MasterTarget::AppleMusic:  return "Apple Music (-16 LUFS)";
        case MasterTarget::YouTube:     return "YouTube (-14 LUFS)";
        case MasterTarget::SocialMedia: return "Instagram / TikTok (-12 LUFS)";
        case MasterTarget::Loud:        return "Loud / Club (-9 LUFS)";
        case MasterTarget::Custom:      return "Custom";
    }
    return "";
}

float targetLufs (MasterTarget t)
{
    switch (t)
    {
        case MasterTarget::Spotify:     return -14.0f;
        case MasterTarget::AppleMusic:  return -16.0f;
        case MasterTarget::YouTube:     return -14.0f;
        case MasterTarget::SocialMedia: return -12.0f;
        case MasterTarget::Loud:        return -9.0f;
        case MasterTarget::Custom:      return -14.0f;
    }
    return -14.0f;
}

void MasteringChain::prepare (double sampleRate, int)
{
    fs = sampleRate;
    glueComp.prepare (fs);
    satL.prepare (fs); satR.prepare (fs);
    limiter.prepare (fs, 2, 5.0f);
    setSettings (settings);
    reset();
}

void MasteringChain::reset()
{
    for (auto* b : { &lowL, &lowR, &highL, &highR, &subL, &subR, &mudL, &mudR, &presL, &presR }) b->reset();
    for (auto* arr : { &sLoLp, &sLoHp, &sHiLp, &sHiHp, &sApLp, &sApHp }) for (auto& b : *arr) b.reset();
    glueComp.reset(); satL.reset(); satR.reset(); limiter.reset();
}

void MasteringChain::setSettings (const MasterSettings& s)
{
    settings = s;
    const double lowDb  = 3.0 * std::clamp (s.lowEnd, -1.0f, 1.0f);
    const double highDb = 3.0 * std::clamp (s.brightness, -1.0f, 1.0f);
    for (auto* b : { &lowL, &lowR })   b->setCoeffs (BiquadCoeffs::lowShelf (fs, 110.0, 0.7, lowDb));
    for (auto* b : { &highL, &highR }) b->setCoeffs (BiquadCoeffs::highShelf (fs, 7000.0, 0.6, highDb));
    for (auto* b : { &subL, &subR })   b->setCoeffs (BiquadCoeffs::highPass (fs, 25.0, 0.707));
    for (auto* b : { &mudL, &mudR })   b->setCoeffs (BiquadCoeffs::peak (fs, 300.0, 0.9, 3.0 * std::clamp (s.lowMid, -1.0f, 1.0f)));
    for (auto* b : { &presL, &presR }) b->setCoeffs (BiquadCoeffs::peak (fs, 3000.0, 0.8, 3.0 * std::clamp (s.presence, -1.0f, 1.0f)));
    for (auto& b : sLoLp) b.setCoeffs (BiquadCoeffs::lowPass (fs, 200.0, 0.7071));
    for (auto& b : sLoHp) b.setCoeffs (BiquadCoeffs::highPass (fs, 200.0, 0.7071));
    for (auto& b : sHiLp) b.setCoeffs (BiquadCoeffs::lowPass (fs, 4000.0, 0.7071));
    for (auto& b : sHiHp) b.setCoeffs (BiquadCoeffs::highPass (fs, 4000.0, 0.7071));
    for (auto& b : sApLp) b.setCoeffs (BiquadCoeffs::lowPass (fs, 4000.0, 0.7071));
    for (auto& b : sApHp) b.setCoeffs (BiquadCoeffs::highPass (fs, 4000.0, 0.7071));
    bandWidthOn = std::abs (s.bandWidth[0] - 1.0f) > 0.001f || std::abs (s.bandWidth[1] - 1.0f) > 0.001f || std::abs (s.bandWidth[2] - 1.0f) > 0.001f;

    const float g = std::clamp (s.glue, 0.0f, 1.0f);
    glueComp.setParams ({ -10.0f - 10.0f * g, 1.5f + 1.5f * g, 6.0f, 30.0f, 200.0f, 0.0f });
    satL.setAmount (s.warmth * 0.5f);
    satR.setAmount (s.warmth * 0.5f);
    limiter.setCeilingDb (s.ceilingDb);
    limiter.setReleaseMs (60.0f);
}

void MasteringChain::process (float* l, float* r, int n) noexcept
{
    const float w = std::clamp (settings.width, 0.0f, 2.0f);
    for (int i = 0; i < n; ++i)
    {
        float a = subL.process (l[i] * inputGain);
        float b = subR.process (r[i] * inputGain);
        a = presL.process (mudL.process (highL.process (lowL.process (a))));
        b = presR.process (mudR.process (highR.process (lowR.process (b))));
        l[i] = a; r[i] = b;
    }
    glueComp.processStereo (l, r, n);
    for (int i = 0; i < n; ++i)
    {
        float a = satL.processSample (l[i]);
        float b = satR.processSample (r[i]);
        const float mid = 0.5f * (a + b);
        float side = 0.5f * (a - b) * w;
        if (bandWidthOn)
        {
            // lows / mids / highs of the side signal, each as wide as you set it (tight mono bass, open highs)
            float lo = sLoLp[1].process (sLoLp[0].process (side));
            const float rest = sLoHp[1].process (sLoHp[0].process (side));
            const float md = sHiLp[1].process (sHiLp[0].process (rest));
            const float hi = sHiHp[1].process (sHiHp[0].process (rest));
            lo = sApLp[1].process (sApLp[0].process (lo)) + sApHp[1].process (sApHp[0].process (lo));
            side = lo * settings.bandWidth[0] + md * settings.bandWidth[1] + hi * settings.bandWidth[2];
        }
        l[i] = mid + side;
        r[i] = mid - side;
    }
    limiter.process (l, r, n);
}

MasterResult masterOffline (std::vector<float>& l, std::vector<float>& r, double fs, const MasterSettings& settings)
{
    MasterResult res;
    const int n = (int) std::min (l.size(), r.size());
    if (n == 0) return res;

    {
        const float* ch[2] = { l.data(), r.data() };
        res.lufsBefore = measureLoudness (ch, 2, n, fs).integratedLufs;
    }

    const float target = settings.target == MasterTarget::Custom ? settings.customLufs : targetLufs (settings.target);
    float gainDb = std::clamp (target - res.lufsBefore, -20.0f, 24.0f);
    const int block = 1024;
    std::vector<float> outL, outR;

    // the limiter works on samples: lower its ceiling by any measured inter-sample overshoot
    MasterSettings chainSettings = settings;

    for (int pass = 0; pass < 6; ++pass)
    {
        MasteringChain chain;
        chain.prepare (fs, block);
        chain.setSettings (chainSettings);
        chain.setInputGainDb (gainDb);

        const int latency = chain.getLatencySamples();
        outL.assign ((size_t) (n + latency), 0.0f);
        outR.assign ((size_t) (n + latency), 0.0f);
        std::copy (l.begin(), l.begin() + n, outL.begin());
        std::copy (r.begin(), r.begin() + n, outR.begin());
        for (int pos = 0; pos < n + latency; pos += block)
            chain.process (outL.data() + pos, outR.data() + pos, std::min (block, n + latency - pos));
        outL.erase (outL.begin(), outL.begin() + latency);
        outR.erase (outR.begin(), outR.begin() + latency);

        const float* ch[2] = { outL.data(), outR.data() };
        const auto ld = measureLoudness (ch, 2, n, fs);
        res.lufsAfter = ld.integratedLufs;
        res.truePeakAfter = ld.truePeakDb;
        res.loudnessRangeLu = ld.loudnessRangeLu;
        res.gainAppliedDb = gainDb;
        res.passes = pass + 1;

        const float err = target - res.lufsAfter;
        const float overshoot = res.truePeakAfter - settings.ceilingDb;
        if ((std::abs (err) < 0.3f && overshoot <= 0.0f) || res.lufsAfter <= -69.0f) break;
        gainDb = std::clamp (gainDb + err, -20.0f, 30.0f);
        if (overshoot > 0.0f) chainSettings.ceilingDb = std::max (chainSettings.ceilingDb - overshoot - 0.05f, settings.ceilingDb - 4.0f);
    }

    // last resort: trim any remaining inter-sample overshoot so lossy encoders don't clip
    const float ceiling = settings.ceilingDb - 0.05f;
    if (res.truePeakAfter > ceiling)
    {
        const float trimDb = ceiling - res.truePeakAfter;
        const float g = dbToGain (trimDb);
        for (auto& v : outL) v *= g;
        for (auto& v : outR) v *= g;
        res.truePeakAfter += trimDb;
        res.lufsAfter += trimDb;
        res.gainAppliedDb += trimDb;
    }

    l.swap (outL);
    r.swap (outR);
    return res;
}

} // namespace spasix
