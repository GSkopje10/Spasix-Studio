#include "spasix/Instruments.h"

#include <algorithm>
#include <cmath>

namespace spasix
{
namespace
{
    constexpr double twoPi = 6.283185307179586;
    double mtof (int note) { return 440.0 * std::pow (2.0, (note - 69) / 12.0); }

    /** Naive saw with a polyBLEP correction at the wrap (no harsh aliasing). */
    float polySaw (double& phase, double inc) noexcept
    {
        phase += inc;
        if (phase >= 1.0) phase -= 1.0;
        float v = (float) (2.0 * phase - 1.0);
        if (phase < inc)            { const double t = phase / inc; v -= (float) (t + t - t * t - 1.0); }
        else if (phase > 1.0 - inc) { const double t = (phase - 1.0) / inc; v -= (float) (t * t + t + t + 1.0); }
        return v;
    }

    /** One-pole low-pass coefficient for a cutoff. */
    float lpCoeff (double hz, double fs) { return (float) (1.0 - std::exp (-twoPi * std::min (hz, fs * 0.45) / fs)); }
}

const char* toString (InstrumentPatch p)
{
    switch (p)
    {
        case InstrumentPatch::GrandPiano:    return "Grand Piano";
        case InstrumentPatch::ElectricPiano: return "Electric Piano";
        case InstrumentPatch::Organ:         return "Organ";
        case InstrumentPatch::WarmPad:       return "Warm Pad";
        case InstrumentPatch::Strings:       return "Strings";
        case InstrumentPatch::SynthBass:     return "Synth Bass";
        case InstrumentPatch::FingerBass:    return "Finger Bass";
        case InstrumentPatch::DrumKit:       return "Drum Kit";
    }
    return "";
}

void InstrumentSynth::prepare (double sampleRate)
{
    fs = sampleRate;
    allNotesOff();
    for (auto& v : voices) v.active = false;
}

void InstrumentSynth::setPatch (InstrumentPatch p)
{
    if (p == patch) return;
    patch = p;
    for (auto& v : voices) v.active = false;
}

void InstrumentSynth::allNotesOff()
{
    sustain = false;
    for (auto& v : voices) if (v.active && ! v.released) { v.released = true; v.relT = 0; v.held = false; }
}

void InstrumentSynth::sustainPedal (bool down)
{
    sustain = down;
    if (! down)
        for (auto& v : voices)
            if (v.active && v.held && ! v.released) { v.released = true; v.relT = 0; v.held = false; }
}

void InstrumentSynth::noteOn (int note, float vel)
{
    if (note < 0 || note > 127) return;
    vel = std::clamp (vel, 0.05f, 1.0f);
    // the same key again: re-strike that voice; otherwise a free one, or steal the oldest
    Voice* pick = nullptr;
    for (auto& v : voices) if (v.active && v.note == note && patch != InstrumentPatch::DrumKit) { pick = &v; break; }
    if (pick == nullptr) for (auto& v : voices) if (! v.active) { pick = &v; break; }
    if (pick == nullptr)
    {
        pick = &voices[0];
        for (auto& v : voices) if (v.age > pick->age || (v.released && ! pick->released)) pick = &v;
    }
    startVoice (*pick, note, vel);
}

void InstrumentSynth::noteOff (int note)
{
    for (auto& v : voices)
        if (v.active && v.note == note && ! v.released)
        {
            if (patch == InstrumentPatch::DrumKit) continue;          // drums ring out by themselves
            if (sustain) { v.held = true; continue; }
            v.released = true; v.relT = 0;
        }
}

void InstrumentSynth::startVoice (Voice& v, int note, float vel)
{
    v = Voice();
    v.active = true; v.note = note; v.vel = vel;
    v.age = ++counter;
    const double f = mtof (note);
    v.pan = std::clamp ((note - 60) / 40.0f, -0.6f, 0.6f);   // low notes left, high notes right, like sitting at the instrument

    auto setPartial = [&] (int k, double hz, float amp, float decayPerSec)
    {
        if (hz >= fs * 0.45 || k >= 12) return;
        const double w = twoPi * hz / fs;
        v.c[(size_t) k] = 1.0; v.s[(size_t) k] = 0.0;
        v.dc[(size_t) k] = std::cos (w); v.ds[(size_t) k] = std::sin (w);
        v.amp[(size_t) k] = amp;
        v.decay[(size_t) k] = (float) std::exp (-decayPerSec / fs);
        v.partials = std::max (v.partials, k + 1);
    };

    switch (patch)
    {
        case InstrumentPatch::GrandPiano:
        {
            // stretched (inharmonic) partials, higher ones fading faster; harder playing = brighter
            const double B = 0.00035 * std::pow (f / 261.6, 0.5);
            const double keyDecay = 0.55 * std::pow (f / 261.6, 0.55);
            for (int k = 1; k <= 10; ++k)
            {
                const double hz = f * k * std::sqrt (1.0 + B * k * k);
                const float amp = (float) (std::pow (k, -1.25) * std::pow (vel, 0.3 + 0.12 * k) * (k == 1 ? 1.0 : 0.75));
                setPartial (k - 1, hz * (k % 2 == 0 ? 1.0007 : 0.9996), amp, (float) (keyDecay * (0.8 + 0.45 * k)));
            }
            break;
        }
        case InstrumentPatch::Organ:
        {
            const float bars[5] = { 1.0f, 0.7f, 0.45f, 0.35f, 0.2f };   // 8', 4', 2 2/3', 2', 1 3/5'
            const double mult[5] = { 1.0, 2.0, 3.0, 4.0, 5.0 };
            for (int k = 0; k < 5; ++k) setPartial (k, f * mult[k], bars[k] * 0.55f, 0.0f);
            setPartial (5, f * 0.5, 0.35f, 0.0f);   // 16' sub
            break;
        }
        case InstrumentPatch::ElectricPiano:
            v.inc[0] = f / fs;            // carrier
            v.inc[1] = f * 14.0 / fs;     // tine (high, fast decaying)
            v.inc[2] = f / fs;            // modulator
            break;
        case InstrumentPatch::WarmPad:
        case InstrumentPatch::Strings:
        {
            const double det[5] = { -0.11, -0.04, 0.0, 0.05, 0.12 };
            for (int k = 0; k < 5; ++k) { v.inc[k] = f * std::pow (2.0, det[k] / 12.0) / fs; v.phase[k] = (k * 0.37) - std::floor (k * 0.37); }
            break;
        }
        case InstrumentPatch::SynthBass:
            v.inc[0] = f / fs; v.inc[1] = f * 1.004 / fs; v.inc[2] = f * 0.5 / fs;
            break;
        case InstrumentPatch::FingerBass:
            setPartial (0, f, 1.0f, 1.2f);
            setPartial (1, f * 2.0, 0.45f * vel, 3.5f);
            setPartial (2, f * 3.0, 0.22f * vel, 6.0f);
            setPartial (3, f * 4.0, 0.10f * vel, 9.0f);
            break;
        case InstrumentPatch::DrumKit:
            v.pan = note == Drum::ClosedHat || note == Drum::OpenHat ? 0.3f : note == Drum::Ride ? -0.35f : note == Drum::Crash ? 0.4f
                  : note == Drum::HighTom ? 0.25f : note == Drum::LowTom ? -0.25f : 0.0f;
            break;
    }
}

float InstrumentSynth::renderVoice (Voice& v, float& outR) noexcept
{
    const double t = v.t;
    v.t += 1.0 / fs;
    float out = 0.0f, env = 1.0f;
    const double f = mtof (v.note);
    bool finished = false;

    auto partialSum = [&] () -> float
    {
        float sum = 0.0f;
        for (int k = 0; k < v.partials; ++k)
        {
            auto& c = v.c[(size_t) k]; auto& s = v.s[(size_t) k];
            const double nc = c * v.dc[(size_t) k] - s * v.ds[(size_t) k];
            const double ns = c * v.ds[(size_t) k] + s * v.dc[(size_t) k];
            c = nc; s = ns;
            sum += v.amp[(size_t) k] * (float) s;
            v.amp[(size_t) k] *= v.decay[(size_t) k];
        }
        // keep the phasors on the unit circle (rounding drift over long notes)
        if ((v.age + (uint32_t) (t * fs)) % 4096 == 0)
            for (int k = 0; k < v.partials; ++k)
            {
                const double m = std::sqrt (v.c[(size_t) k] * v.c[(size_t) k] + v.s[(size_t) k] * v.s[(size_t) k]);
                if (m > 0) { v.c[(size_t) k] /= m; v.s[(size_t) k] /= m; }
            }
        return sum;
    };
    auto release = [&] (double seconds)
    {
        if (! v.released) return 1.0f;
        v.relT += 1.0 / fs;
        const float e = (float) std::exp (-v.relT / seconds);
        if (e < 0.0005f) finished = true;
        return e;
    };

    switch (patch)
    {
        case InstrumentPatch::GrandPiano:
        {
            out = 0.2f * partialSum();
            // hammer: a tiny filtered noise thump at the start
            if (t < 0.012) { v.noiseLp += 0.3f * (noise() - v.noiseLp); out += 0.25f * v.vel * v.noiseLp * (float) (1.0 - t / 0.012); }
            env = release (0.12) * (float) std::min (1.0, t / 0.002);
            if (v.amp[0] < 0.0008f) finished = true;
            break;
        }
        case InstrumentPatch::Organ:
            out = 0.16f * partialSum();
            env = (float) std::min (1.0, t / 0.008) * release (0.06);
            if (t < 0.01) out += 0.05f * noise() * (float) (1.0 - t / 0.01);   // key click
            break;
        case InstrumentPatch::ElectricPiano:
        {
            // 2-operator FM: the bell-like tine fades fast, the warm body sustains
            v.phase[2] += v.inc[2]; if (v.phase[2] >= 1.0) v.phase[2] -= 1.0;
            v.phase[0] += v.inc[0]; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
            v.phase[1] += v.inc[1]; if (v.phase[1] >= 1.0) v.phase[1] -= 1.0;
            const double index = (0.4 + 1.8 * v.vel) * std::exp (-t * 2.2);
            const double mod = index * std::sin (twoPi * v.phase[2]);
            const float body = (float) std::sin (twoPi * v.phase[0] + mod);
            const float tine = (float) (std::sin (twoPi * v.phase[1]) * std::exp (-t * 18.0) * 0.25 * v.vel);
            const float decay = (float) std::exp (-t * 0.6 * std::pow (f / 261.6, 0.4));
            out = 0.22f * (body + tine) * decay;
            env = (float) std::min (1.0, t / 0.002) * release (0.18);
            if (decay < 0.001f) finished = true;
            break;
        }
        case InstrumentPatch::WarmPad:
        case InstrumentPatch::Strings:
        {
            const bool pad = patch == InstrumentPatch::WarmPad;
            float l = 0.0f, r = 0.0f;
            for (int k = 0; k < 5; ++k)
            {
                const float sv = polySaw (v.phase[k], v.inc[k]);
                (k % 2 == 0 ? l : r) += sv;
                if (k == 2) { l += 0.5f * sv; r += 0.5f * sv; }
            }
            const float a = lpCoeff (pad ? 1300.0 + 400.0 * v.vel : 2600.0 + 1500.0 * v.vel, fs);
            v.lp1 += a * (l - v.lp1); v.lp2 += a * (v.lp1 - v.lp2);
            v.lpR1 += a * (r - v.lpR1); v.lpR2 += a * (v.lpR1 - v.lpR2);
            const double attack = pad ? 0.6 : 0.22;
            env = (float) std::min (1.0, t / attack) * release (pad ? 0.6 : 0.4);
            const float g = 0.11f * (0.6f + 0.4f * v.vel) * env;
            out = v.lp2 * g;
            outR = v.lpR2 * g;
            if (finished) v.active = false;
            return out;
        }
        case InstrumentPatch::SynthBass:
        {
            const float sv = 0.5f * (polySaw (v.phase[0], v.inc[0]) + polySaw (v.phase[1], v.inc[1]));
            v.phase[2] += v.inc[2]; if (v.phase[2] >= 1.0) v.phase[2] -= 1.0;
            const float sub = (float) std::sin (twoPi * v.phase[2]);
            const double cut = 180.0 + (900.0 + 1800.0 * v.vel) * std::exp (-t * 7.0);
            const float a = lpCoeff (cut, fs);
            v.lp1 += a * (sv - v.lp1); v.lp2 += a * (v.lp1 - v.lp2);
            out = 0.26f * v.lp2 + 0.2f * sub;
            env = (float) std::min (1.0, t / 0.003) * release (0.08);
            break;
        }
        case InstrumentPatch::FingerBass:
        {
            out = 0.32f * partialSum();
            if (t < 0.006) out += 0.12f * v.vel * noise() * (float) (1.0 - t / 0.006);   // the finger on the string
            env = (float) std::min (1.0, t / 0.002) * release (0.09);
            if (v.amp[0] < 0.0008f) finished = true;
            break;
        }
        case InstrumentPatch::DrumKit:
        {
            const float n = noise();
            const float vel = v.vel;
            switch (v.note)
            {
                case Drum::Kick:
                {
                    const double fk = 48.0 + 95.0 * std::exp (-t * 38.0);
                    v.phase[0] += fk / fs; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
                    out = 0.95f * vel * (float) (std::sin (twoPi * v.phase[0]) * std::exp (-t * 7.5));
                    if (t < 0.004) out += 0.3f * vel * n;
                    if (t > 0.7) finished = true;
                    break;
                }
                case Drum::Snare:
                {
                    v.phase[0] += 185.0 / fs; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
                    v.noiseHp = 0.85f * (v.noiseHp + n - v.noisePrev); v.noisePrev = n;
                    out = vel * (0.45f * (float) (std::sin (twoPi * v.phase[0]) * std::exp (-t * 22.0)) + 0.5f * v.noiseHp * (float) std::exp (-t * 13.0));
                    if (t > 0.45) finished = true;
                    break;
                }
                case Drum::Rim:
                    v.phase[0] += 1700.0 / fs; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
                    out = vel * 0.5f * (float) (std::sin (twoPi * v.phase[0]) * std::exp (-t * 90.0)) + 0.2f * vel * n * (float) std::exp (-t * 200.0);
                    if (t > 0.08) finished = true;
                    break;
                case Drum::Clap:
                {
                    const double tt = std::fmod (t, 0.011);
                    const float burst = t < 0.033 ? (float) std::exp (-tt * 300.0) : (float) std::exp (-(t - 0.033) * 18.0);
                    v.noiseHp = 0.7f * (v.noiseHp + n - v.noisePrev); v.noisePrev = n;
                    out = 0.55f * vel * v.noiseHp * burst;
                    if (t > 0.35) finished = true;
                    break;
                }
                case Drum::ClosedHat:
                case Drum::OpenHat:
                case Drum::Shaker:
                {
                    v.noiseHp = 0.45f * (v.noiseHp + n - v.noisePrev); v.noisePrev = n;   // very bright
                    const double d = v.note == Drum::OpenHat ? 5.5 : v.note == Drum::Shaker ? 30.0 : 45.0;
                    out = (v.note == Drum::Shaker ? 0.22f : 0.3f) * vel * v.noiseHp * (float) std::exp (-t * d);
                    if (t > (v.note == Drum::OpenHat ? 0.9 : 0.15)) finished = true;
                    break;
                }
                case Drum::LowTom:
                case Drum::MidTom:
                case Drum::HighTom:
                {
                    const double base = v.note == Drum::LowTom ? 95.0 : v.note == Drum::MidTom ? 130.0 : 170.0;
                    v.phase[0] += (base * (1.0 + 0.6 * std::exp (-t * 25.0))) / fs; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
                    out = 0.75f * vel * (float) (std::sin (twoPi * v.phase[0]) * std::exp (-t * 6.0));
                    if (t < 0.005) out += 0.15f * vel * n;
                    if (t > 0.9) finished = true;
                    break;
                }
                case Drum::Crash:
                case Drum::Ride:
                {
                    // metallic: inharmonic square partials plus bright noise
                    const double ratios[6] = { 1.0, 1.342, 1.2312, 1.6532, 1.9523, 2.1523 };
                    float m = 0.0f;
                    for (int k = 0; k < 6; ++k)
                    {
                        v.phase[k] += (v.note == Drum::Ride ? 520.0 : 410.0) * ratios[k] * 2.0 / fs;
                        if (v.phase[k] >= 1.0) v.phase[k] -= 1.0;
                        m += v.phase[k] < 0.5 ? 1.0f : -1.0f;
                    }
                    v.noiseHp = 0.5f * (v.noiseHp + (m / 6.0f + n) - v.noisePrev); v.noisePrev = m / 6.0f + n;
                    const double d = v.note == Drum::Crash ? 1.6 : 3.2;
                    out = (v.note == Drum::Crash ? 0.3f : 0.18f) * vel * v.noiseHp * (float) std::exp (-t * d);
                    if (t > (v.note == Drum::Crash ? 3.0 : 1.6)) finished = true;
                    break;
                }
                default:   // any other key: a short percussion hit tuned to the key
                    v.phase[0] += f / fs; if (v.phase[0] >= 1.0) v.phase[0] -= 1.0;
                    out = 0.4f * vel * (float) (std::sin (twoPi * v.phase[0]) * std::exp (-t * 15.0));
                    if (t > 0.4) finished = true;
                    break;
            }
            env = 0.7f;
            break;
        }
    }

    out *= env;
    if (finished) v.active = false;
    // equal-power pan
    const float ang = (v.pan + 1.0f) * 0.785398f;
    outR = out * std::sin (ang) * 1.414f;
    return out * std::cos (ang) * 1.414f;
}

void InstrumentSynth::render (float* l, float* r, int n) noexcept
{
    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        float sl = 0.0f, sr = 0.0f;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            float vr = 0.0f;
            const float vl = renderVoice (v, vr);
            if (patch == InstrumentPatch::WarmPad || patch == InstrumentPatch::Strings) { sl += vl; sr += vr; }
            else { sl += vl; sr += vr; }
        }
        // a soft ceiling so a big chord never clips
        sl = std::tanh (sl * 0.9f) / 0.9f;
        sr = std::tanh (sr * 0.9f) / 0.9f;
        l[i] += sl;
        if (r != nullptr) r[i] += sr;
        peak = std::max (peak, std::max (std::abs (sl), std::abs (sr)));
    }
    level = std::max (peak, level * 0.9f);
}

} // namespace spasix
