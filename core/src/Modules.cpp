#include "spasix/Modules.h"

#include <cmath>

namespace spasix
{

const char* toString (ModuleType t)
{
    switch (t)
    {
        case ModuleType::EQ:         return "EQ";
        case ModuleType::Compressor: return "Compressor";
        case ModuleType::DeEsser:    return "De-esser";
        case ModuleType::Reverb:     return "Reverb";
        case ModuleType::Delay:      return "Delay";
        case ModuleType::Chorus:     return "Chorus";
        case ModuleType::Saturation: return "Saturation";
        case ModuleType::Exciter:    return "Exciter";
        case ModuleType::Doubler:    return "Doubler";
        case ModuleType::Bitcrusher: return "Bitcrusher";
        case ModuleType::Filter:     return "Filter";
        case ModuleType::DynamicEQ:  return "Dynamic EQ";
        case ModuleType::PitchCorrect: return "Pitch correction";
        case ModuleType::Phaser:     return "Phaser";
        case ModuleType::Flanger:    return "Flanger";
        case ModuleType::Widener:    return "Stereo widener";
        case ModuleType::Drive:      return "Drive";
        case ModuleType::Gate:       return "Gate";
        case ModuleType::Limiter:    return "Limiter";
        case ModuleType::Multiband:  return "Multiband";
    }
    return "";
}

BiquadCoeffs eqBandCoeffs (const EqBand& band, double fs)
{
    switch (band.kind)
    {
        case EqBand::LowCut:    return BiquadCoeffs::highPass (fs, band.freq, std::max (0.3f, std::min (band.q, 2.0f)));
        case EqBand::LowShelf:  return BiquadCoeffs::lowShelf (fs, band.freq, 0.7, band.gainDb);
        case EqBand::Peak:      return BiquadCoeffs::peak (fs, band.freq, std::max (0.1f, band.q), band.gainDb);
        case EqBand::HighShelf: return BiquadCoeffs::highShelf (fs, band.freq, 0.7, band.gainDb);
        case EqBand::HighCut:   return BiquadCoeffs::lowPass (fs, band.freq, std::max (0.3f, std::min (band.q, 2.0f)));
        case EqBand::Notch:     return BiquadCoeffs::notch (fs, band.freq, std::max (0.5f, band.q * 4.0f));
    }
    return {};
}

static int stagesOf (const EqBand& b)
{
    return (b.kind == EqBand::LowCut || b.kind == EqBand::HighCut) ? std::clamp (b.slope, 1, 4) : 1;
}

double eqResponseDb (const std::array<EqBand, maxEqBands>& bands, double fs, double hz)
{
    double db = 0.0;
    for (auto& b : bands)
        if (b.on) db += eqBandCoeffs (b, fs).magnitudeDb (fs, hz) * stagesOf (b);
    return db;
}

void FxModule::prepare (double sampleRate, int maxBlock)
{
    for (int k = 0; k < 3; ++k) { bandL[k].assign ((size_t) maxBlock, 0.0f); bandR[k].assign ((size_t) maxBlock, 0.0f); mbComp[(size_t) k].prepare (sampleRate); }
    fs = sampleRate;
    for (auto* v : { &dryL, &dryR, &monoIn, &wetL, &wetR }) v->assign ((size_t) maxBlock, 0.0f);
    comp.prepare (fs);
    deEssL.prepare (fs); deEssR.prepare (fs);
    reverb.prepare (fs);
    delay.prepare (fs, 3.0);
    satL.prepare (fs); satR.prepare (fs);
    modBufL.assign ((size_t) (0.1 * fs) + 4, 0.0f);
    modBufR.assign ((size_t) (0.1 * fs) + 4, 0.0f);
    modPos = 0; lfoPhase = 0; holdCount = 0;
    gateL.prepare (fs); gateR.prepare (fs);
    limiter.prepare (fs, 2, 3.0f);
    for (auto& st : phaserState) st = { 0.0f, 0.0f };
    flangerFbL = flangerFbR = 0;
    configure();
}

void FxModule::configure()
{
    const auto& s = settings;
    switch (s.type)
    {
        case ModuleType::EQ:
            for (size_t b = 0; b < (size_t) maxEqBands; ++b)
            {
                const auto c = eqBandCoeffs (s.bands[b], fs);
                for (auto& stage : eq[b]) for (auto& ch : stage) ch.setCoeffs (c);
            }
            break;
        case ModuleType::Multiband:
        {
            const double lo = std::clamp ((double) s.mbLowHz, 40.0, 1000.0), hi = std::clamp ((double) s.mbHighHz, lo * 2.0, 12000.0);
            for (auto& st : xLowLp)  for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::lowPass (fs, lo, 0.7071));
            for (auto& st : xLowHp)  for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::highPass (fs, lo, 0.7071));
            for (auto& st : xHighLp) for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::lowPass (fs, hi, 0.7071));
            for (auto& st : xHighHp) for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::highPass (fs, hi, 0.7071));
            // the low band passes the high crossover's all-pass, so the three bands add back up flat
            for (auto& st : xLowAp1) for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::lowPass (fs, hi, 0.7071));
            for (auto& st : xLowAp2) for (auto& ch : st) ch.setCoeffs (BiquadCoeffs::highPass (fs, hi, 0.7071));
            for (int k = 0; k < 3; ++k) mbComp[(size_t) k].setParams (s.mb[(size_t) k]);
            break;
        }
        case ModuleType::Compressor: comp.setParams (s.comp); break;
        case ModuleType::DeEsser:
            deEssL.setParams (s.deEss); deEssR.setParams (s.deEss);
            for (auto& b : listenBp) b.setCoeffs (BiquadCoeffs::highPass (fs, s.deEss.frequencyHz * 0.85, 0.707));
            break;
        case ModuleType::Reverb:     reverb.setParams (s.reverb); break;
        case ModuleType::Delay:
        {
            DelayParams p;
            p.timeMs = s.delayMs; p.feedback = s.feedback; p.lowCutHz = s.lowCutHz; p.highCutHz = s.highCutHz; p.pingPong = s.pingPong;
            delay.setParams (p);
            break;
        }
        case ModuleType::Saturation: satL.setAmount (s.drive); satR.setAmount (s.drive); break;
        case ModuleType::Exciter:
            for (auto& b : exHp1) b.setCoeffs (BiquadCoeffs::highPass (fs, s.freqHz, 0.707));
            for (auto& b : exHp2) b.setCoeffs (BiquadCoeffs::highPass (fs, s.freqHz * 1.6, 0.707));
            break;
        case ModuleType::Filter:
        {
            const auto c = s.filterKind == 0 ? BiquadCoeffs::lowPass (fs, s.freqHz, s.resonance)
                         : s.filterKind == 1 ? BiquadCoeffs::highPass (fs, s.freqHz, s.resonance)
                                             : BiquadCoeffs::bandPass (fs, s.freqHz, s.resonance);
            for (auto& b : filt1) b.setCoeffs (c);
            for (auto& b : filt2) b.setCoeffs (c);
            break;
        }
        case ModuleType::PitchCorrect:
            if (! tunerReady) { tuner.prepare (fs); tunerReady = true; }
            tuner.setParams (s.tuneKey, s.tuneScale, s.tuneSpeed, s.tuneAmount);
            break;
        case ModuleType::DynamicEQ:
            dynEq.prepare (fs);
            dynEq.configure (s.freqHz, s.resonance, s.deEss.thresholdDb, s.deEss.maxReductionDb);
            break;
        case ModuleType::Gate:     gateL.setParams (s.gate); gateR.setParams (s.gate); break;
        case ModuleType::Limiter:  limiter.setCeilingDb (s.ceilingDb); limiter.setReleaseMs (80.0f); break;
        case ModuleType::Drive:    for (auto& b : driveTone) b.setCoeffs (BiquadCoeffs::lowPass (fs, std::clamp (s.freqHz, 1500.0f, 16000.0f), 0.707)); break;
        case ModuleType::Phaser:
        case ModuleType::Flanger:
        case ModuleType::Widener:
        case ModuleType::Chorus:
        case ModuleType::Doubler:
        case ModuleType::Bitcrusher:
            break;
    }
}

void FxModule::process (float* l, float* r, int n, double bpm) noexcept
{
    const auto& s = settings;
    if (s.bypass || n > (int) dryL.size()) return;

    const float mix = std::clamp (s.mix, 0.0f, 1.0f);
    std::copy (l, l + n, dryL.begin());
    std::copy (r, r + n, dryR.begin());

    switch (s.type)
    {
        case ModuleType::EQ:
            for (size_t b = 0; b < (size_t) maxEqBands; ++b)
                if (s.bands[b].on)
                    for (int st = 0; st < stagesOf (s.bands[b]); ++st)
                    {
                        auto& f = eq[b][(size_t) st];
                        for (int i = 0; i < n; ++i) { l[i] = f[0].process (l[i]); r[i] = f[1].process (r[i]); }
                    }
            break;

        case ModuleType::Compressor:
            comp.processStereo (l, r, n);
            meter = comp.getGainReductionDb();
            break;

        case ModuleType::DeEsser:
            for (int i = 0; i < n; ++i) { l[i] = deEssL.processSample (l[i]); r[i] = deEssR.processSample (r[i]); }
            meter = std::max (deEssL.getReductionDb(), deEssR.getReductionDb());
            if (s.listen)
            {
                // hear only what it works on: the 's' band of the voice (louder while it is cutting)
                for (int i = 0; i < n; ++i) { l[i] = listenBp[0].process (dryL[(size_t) i]); r[i] = listenBp[1].process (dryR[(size_t) i]); }
                return;
            }
            break;

        case ModuleType::Multiband:
        {
            if ((int) bandL[0].size() < n) return;
            for (int i = 0; i < n; ++i)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    const float x = ch == 0 ? l[i] : r[i];
                    float low = xLowLp[1][(size_t) ch].process (xLowLp[0][(size_t) ch].process (x));
                    const float rest = xLowHp[1][(size_t) ch].process (xLowHp[0][(size_t) ch].process (x));
                    const float mid = xHighLp[1][(size_t) ch].process (xHighLp[0][(size_t) ch].process (rest));
                    const float high = xHighHp[1][(size_t) ch].process (xHighHp[0][(size_t) ch].process (rest));
                    low = xLowAp1[1][(size_t) ch].process (xLowAp1[0][(size_t) ch].process (low)) + xLowAp2[1][(size_t) ch].process (xLowAp2[0][(size_t) ch].process (low));
                    (ch == 0 ? bandL : bandR)[0][(size_t) i] = low;
                    (ch == 0 ? bandL : bandR)[1][(size_t) i] = mid;
                    (ch == 0 ? bandL : bandR)[2][(size_t) i] = high;
                }
            }
            for (int k = 0; k < 3; ++k)
            {
                mbComp[(size_t) k].processStereo (bandL[k].data(), bandR[k].data(), n);
                meterBand[(size_t) k] = mbComp[(size_t) k].getGainReductionDb();
            }
            const float g0 = dbToGain (s.mbGainDb[0]), g1 = dbToGain (s.mbGainDb[1]), g2 = dbToGain (s.mbGainDb[2]);
            for (int i = 0; i < n; ++i)
            {
                // Linkwitz-Riley 4th order: the bands are in phase and add back up flat (an all-pass)
                l[i] = g0 * bandL[0][(size_t) i] + g1 * bandL[1][(size_t) i] + g2 * bandL[2][(size_t) i];
                r[i] = g0 * bandR[0][(size_t) i] + g1 * bandR[1][(size_t) i] + g2 * bandR[2][(size_t) i];
            }
            meter = std::max ({ meterBand[0].load(), meterBand[1].load(), meterBand[2].load() });
            break;
        }

        case ModuleType::DynamicEQ:
            dynEq.processStereo (l, r, n);
            break;

        case ModuleType::PitchCorrect:
            tuner.processStereo (l, r, n);
            break;

        case ModuleType::Phaser:
        {
            // six all-pass stages swept by a slow LFO, with feedback: the classic swirling phaser
            const double inc = 2.0 * kPi * (double) std::clamp (s.rateHz, 0.02f, 5.0f) / fs;
            const float fb = std::clamp (s.feedback, 0.0f, 0.85f);
            for (int i = 0; i < n; ++i)
            {
                lfoPhase += inc; if (lfoPhase > 2.0 * kPi) lfoPhase -= 2.0 * kPi;
                const double sweep = 250.0 * std::pow (8.0, 0.5 + 0.5 * std::sin (lfoPhase));   // 250 Hz - 2 kHz
                const float a = (float) ((std::tan (kPi * sweep / fs) - 1.0) / (std::tan (kPi * sweep / fs) + 1.0));
                for (int ch = 0; ch < 2; ++ch)
                {
                    float x = (ch == 0 ? l[i] : r[i]) + fb * (ch == 0 ? flangerFbL : flangerFbR);
                    for (auto& st : phaserState)
                    {
                        const float y = a * x + st[(size_t) ch];
                        st[(size_t) ch] = x - a * y;
                        x = y;
                    }
                    (ch == 0 ? flangerFbL : flangerFbR) = x;
                    (ch == 0 ? l[i] : r[i]) = 0.5f * ((ch == 0 ? l[i] : r[i]) + x);
                }
            }
            break;
        }

        case ModuleType::Flanger:
        {
            // a very short swept delay with feedback: the jet-plane whoosh
            const int len = (int) modBufL.size();
            const double inc = 2.0 * kPi * (double) std::clamp (s.rateHz, 0.02f, 5.0f) / fs;
            const float base = (float) (std::clamp (s.baseDelayMs, 0.5f, 8.0f) * 0.001 * fs);
            const float depth = (float) (std::clamp (s.depthMs, 0.2f, 5.0f) * 0.001 * fs);
            const float fb = std::clamp (s.feedback, 0.0f, 0.9f);
            auto tap = [&] (const std::vector<float>& buf, float d)
            {
                float rp = (float) modPos - d;
                while (rp < 0) rp += (float) len;
                const int i0 = (int) rp % len, i1 = (i0 + 1) % len;
                const float fr = rp - std::floor (rp);
                return buf[(size_t) i0] * (1.0f - fr) + buf[(size_t) i1] * fr;
            };
            for (int i = 0; i < n; ++i)
            {
                lfoPhase += inc; if (lfoPhase > 2.0 * kPi) lfoPhase -= 2.0 * kPi;
                const float d1 = base + depth * (float) (0.5 + 0.5 * std::sin (lfoPhase));
                const float d2 = base + depth * (float) (0.5 + 0.5 * std::sin (lfoPhase + 0.6));
                const float wl = tap (modBufL, d1), wr = tap (modBufR, d2);
                modBufL[(size_t) modPos] = l[i] + fb * wl;
                modBufR[(size_t) modPos] = r[i] + fb * wr;
                if (++modPos >= len) modPos = 0;
                l[i] = 0.7f * (l[i] + wl);
                r[i] = 0.7f * (r[i] + wr);
            }
            break;
        }

        case ModuleType::Widener:
        {
            // mid / side: more side = wider; a tiny Haas offset gives width even to a mono voice
            const int len = (int) modBufL.size();
            const float w = std::clamp (s.width, 0.0f, 2.5f);
            const int haas = (int) (0.011 * fs);
            for (int i = 0; i < n; ++i)
            {
                modBufL[(size_t) modPos] = 0.5f * (l[i] + r[i]);
                const float delayed = modBufL[(size_t) ((modPos - haas + len) % len)];
                if (++modPos >= len) modPos = 0;
                const float mid = 0.5f * (l[i] + r[i]);
                float side = 0.5f * (l[i] - r[i]) * w + 0.18f * (w - 1.0f) * (mid - delayed);
                l[i] = mid + side;
                r[i] = mid - side;
            }
            break;
        }

        case ModuleType::Drive:
        {
            // warm to gritty distortion, with a tone control so it never gets fizzy
            const float pre = 1.0f + 19.0f * std::clamp (s.drive, 0.0f, 1.0f);
            const float post = 1.0f / std::tanh (pre * 0.5f + 0.5f);
            for (int i = 0; i < n; ++i)
            {
                l[i] = driveTone[0].process (std::tanh (l[i] * pre) * post * 0.7f);
                r[i] = driveTone[1].process (std::tanh (r[i] * pre) * post * 0.7f);
            }
            break;
        }

        case ModuleType::Gate:
            for (int i = 0; i < n; ++i) { l[i] = gateL.processSample (l[i]); r[i] = gateR.processSample (r[i]); }
            break;

        case ModuleType::Limiter:
        {
            limiter.process (l, r, n);
            meter = limiter.getGainReductionDb();
            break;
        }

        case ModuleType::Reverb:
        {
            for (int i = 0; i < n; ++i) monoIn[(size_t) i] = 0.5f * (l[i] + r[i]);
            std::fill (wetL.begin(), wetL.begin() + n, 0.0f);
            std::fill (wetR.begin(), wetR.begin() + n, 0.0f);
            reverb.process (monoIn.data(), wetL.data(), wetR.data(), n);
            const float out = dbToGain (s.outputDb);
            for (int i = 0; i < n; ++i)
            {
                // the reverb's wet output sits ~6 dB below the input; x2 makes mix = 1 roughly unity
                l[i] = ((1.0f - mix) * l[i] + mix * 2.0f * wetL[(size_t) i]) * out;
                r[i] = ((1.0f - mix) * r[i] + mix * 2.0f * wetR[(size_t) i]) * out;
            }
            return;   // mix already applied
        }

        case ModuleType::Delay:
        {
            if (s.delayBeats > 0.0f && bpm > 0.0)
            {
                const float ms = (float) (s.delayBeats * 60000.0 / bpm);
                if (std::abs (ms - s.delayMs) > 0.5f) { settings.delayMs = ms; configure(); }
            }
            for (int i = 0; i < n; ++i) monoIn[(size_t) i] = 0.5f * (l[i] + r[i]);
            std::fill (wetL.begin(), wetL.begin() + n, 0.0f);
            std::fill (wetR.begin(), wetR.begin() + n, 0.0f);
            delay.process (monoIn.data(), wetL.data(), wetR.data(), n);
            const float out = dbToGain (s.outputDb);
            // ducking: while you sing (the input is loud) the echo stays down; it opens in the gaps and at line endings
            const float atk = 1.0f - std::exp (-1.0f / (float) (fs * 0.010)), rel = 1.0f - std::exp (-1.0f / (float) (fs * 0.300));
            for (int i = 0; i < n; ++i)
            {
                float duck = 1.0f;
                if (s.duckDb > 0.0f)
                {
                    const float a = std::abs (monoIn[(size_t) i]);
                    duckEnv += (a > duckEnv ? atk : rel) * (a - duckEnv);
                    const float lev = 20.0f * std::log10 (duckEnv + 1e-9f);
                    duck = dbToGain (-s.duckDb * std::clamp ((lev + 30.0f) / 12.0f, 0.0f, 1.0f));   // open below -30 dBFS (gaps, guitar bleed), full dip from -18 dBFS (singing)
                }
                l[i] = ((1.0f - mix) * l[i] + mix * duck * wetL[(size_t) i]) * out;
                r[i] = ((1.0f - mix) * r[i] + mix * duck * wetR[(size_t) i]) * out;
            }
            return;
        }

        case ModuleType::Chorus:
        case ModuleType::Doubler:
        {
            // two modulated short delays, one per side, LFOs 90 degrees apart
            const bool doubler = s.type == ModuleType::Doubler;
            const int len = (int) modBufL.size();
            const double inc = 2.0 * kPi * (doubler ? 0.35 : (double) s.rateHz) / fs;
            const float base = (float) ((doubler ? 14.0 : (double) s.baseDelayMs) * 0.001 * fs);
            const float depth = (float) ((doubler ? 1.2 : (double) s.depthMs) * 0.001 * fs);
            for (int i = 0; i < n; ++i)
            {
                modBufL[(size_t) modPos] = l[i];
                modBufR[(size_t) modPos] = r[i];
                lfoPhase += inc;
                if (lfoPhase > 2.0 * kPi) lfoPhase -= 2.0 * kPi;
                const float dl = base + depth * (float) (0.5 + 0.5 * std::sin (lfoPhase));
                const float dr = base * (doubler ? 1.45f : 1.0f) + depth * (float) (0.5 + 0.5 * std::cos (lfoPhase));
                auto tap = [&] (const std::vector<float>& buf, float d)
                {
                    float rp = (float) modPos - d;
                    while (rp < 0) rp += (float) len;
                    const int i0 = (int) rp % len, i1 = (i0 + 1) % len;
                    const float fr = rp - std::floor (rp);
                    return buf[(size_t) i0] * (1.0f - fr) + buf[(size_t) i1] * fr;
                };
                const float wl = tap (modBufR, dl);   // cross-fed: widens
                const float wr = tap (modBufL, dr);
                if (++modPos >= len) modPos = 0;
                l[i] = l[i] * (1.0f - 0.5f * mix) + mix * wl * 0.7f;
                r[i] = r[i] * (1.0f - 0.5f * mix) + mix * wr * 0.7f;
            }
            return;
        }

        case ModuleType::Saturation:
            for (int i = 0; i < n; ++i) { l[i] = satL.processSample (l[i]); r[i] = satR.processSample (r[i]); }
            break;

        case ModuleType::Exciter:
        {
            // generate new upper harmonics from the top of the existing spectrum ("air" for dull mics)
            const float k = 1.0f + 6.0f * s.drive;
            for (int i = 0; i < n; ++i)
            {
                const float hl = exHp1[0].process (l[i]), hr = exHp1[1].process (r[i]);
                const float gl = exHp2[0].process (std::tanh (k * hl) / k * 2.0f);
                const float gr = exHp2[1].process (std::tanh (k * hr) / k * 2.0f);
                l[i] += s.drive * gl;
                r[i] += s.drive * gr;
            }
            return;
        }

        case ModuleType::Bitcrusher:
        {
            const float steps = std::pow (2.0f, std::clamp (s.bits, 2.0f, 16.0f) - 1.0f);
            for (int i = 0; i < n; ++i)
            {
                if (holdCount <= 0) { holdL = std::round (l[i] * steps) / steps; holdR = std::round (r[i] * steps) / steps; holdCount = std::max (1, s.downsample); }
                --holdCount;
                l[i] = holdL; r[i] = holdR;
            }
            break;
        }

        case ModuleType::Filter:
            for (int i = 0; i < n; ++i)
            {
                l[i] = filt2[0].process (filt1[0].process (l[i]));
                r[i] = filt2[1].process (filt1[1].process (r[i]));
            }
            break;
    }

    // parallel (dry/wet) mix + output trim for the in-place types
    const float out = dbToGain (s.outputDb);
    if (mix < 0.999f || std::abs (s.outputDb) > 0.01f)
        for (int i = 0; i < n; ++i)
        {
            l[i] = ((1.0f - mix) * dryL[(size_t) i] + mix * l[i]) * out;
            r[i] = ((1.0f - mix) * dryR[(size_t) i] + mix * r[i]) * out;
        }
}

void FxChain::set (const std::vector<ModuleSettings>& list, double sampleRate, int maxBlock)
{
    modules.clear();
    for (const auto& m : list)
    {
        modules.push_back (std::make_unique<FxModule> (m));
        modules.back()->prepare (sampleRate, maxBlock);
    }
}

void FxChain::process (float* l, float* r, int n, double bpm) noexcept
{
    for (auto& m : modules) m->process (l, r, n, bpm);
}

} // namespace spasix
