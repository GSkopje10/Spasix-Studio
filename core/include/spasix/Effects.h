#pragma once

#include "Biquad.h"

#include <array>
#include <cmath>
#include <vector>

namespace spasix
{

/** Analog-style warmth: soft tube-like saturation with a touch of even harmonics. */
class Saturator
{
public:
    void prepare (double sampleRate) { dcBlockCoeff = 1.0f - (float) (2.0 * kPi * 10.0 / sampleRate); reset(); }
    void reset()                     { dcX = dcY = 0; }
    void setAmount (float warmth01)  { amount = std::clamp (warmth01, 0.0f, 1.0f); drive = 1.0f + 5.0f * amount; }

    float processSample (float x) noexcept
    {
        if (amount <= 0.0f) return x;
        const float sat = std::tanh (drive * x) / drive;
        const float even = 0.25f * amount * sat * sat;
        const float wet = sat + even;
        // DC blocker removes the offset the even harmonics introduce
        const float y = wet - dcX + dcBlockCoeff * dcY;
        dcX = wet; dcY = y;
        const float mix = 0.65f * amount;
        return (1.0f - mix) * x + mix * y;
    }

private:
    float amount = 0, drive = 1, dcBlockCoeff = 0.999f, dcX = 0, dcY = 0;
};

struct DelayParams
{
    float timeMs     = 375.0f;
    float feedback   = 0.3f;
    float highCutHz  = 5000.0f;
    float lowCutHz   = 250.0f;
    bool  pingPong   = true;
};

/** Stereo (ping-pong) delay producing a 100% wet signal for use as a send effect. */
class StereoDelay
{
public:
    void prepare (double sampleRate, double maxSeconds = 2.5)
    {
        fs = sampleRate;
        const size_t len = (size_t) (maxSeconds * fs) + 2;
        bufL.assign (len, 0.0f);
        bufR.assign (len, 0.0f);
        setParams (p);
        reset();
    }

    void reset()
    {
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        for (auto* f : { &hcL, &hcR, &lcL, &lcR }) f->reset();
        writePos = 0;
    }

    void setParams (const DelayParams& np)
    {
        p = np;
        hcL.setCoeffs (BiquadCoeffs::lowPass (fs, p.highCutHz, 0.707));  hcR.setCoeffs (BiquadCoeffs::lowPass (fs, p.highCutHz, 0.707));
        lcL.setCoeffs (BiquadCoeffs::highPass (fs, p.lowCutHz, 0.707));  lcR.setCoeffs (BiquadCoeffs::highPass (fs, p.lowCutHz, 0.707));
        if (! bufL.empty())
            delaySamples = std::clamp ((int) (p.timeMs * 0.001 * fs), 1, (int) bufL.size() - 1);
    }

    /** Mono input in, wet stereo added into outL/outR. */
    void process (const float* in, float* outL, float* outR, int n) noexcept
    {
        if (bufL.empty()) return;
        const int len = (int) bufL.size();
        const float fb = std::clamp (p.feedback, 0.0f, 0.95f);

        for (int i = 0; i < n; ++i)
        {
            int readPos = writePos - delaySamples;
            if (readPos < 0) readPos += len;

            const float dl = bufL[(size_t) readPos];
            const float dr = bufR[(size_t) readPos];
            const float x = lcL.process (in[i]);

            float nl, nr;
            if (p.pingPong) { nl = x + fb * hcR.process (dr); nr = fb * hcL.process (dl); }
            else            { nl = x + fb * hcL.process (dl); nr = x + fb * hcR.process (dr); }

            bufL[(size_t) writePos] = undenormal (nl);
            bufR[(size_t) writePos] = undenormal (nr);
            outL[i] += dl;
            outR[i] += dr;
            if (++writePos >= len) writePos = 0;
        }
    }

private:
    static float undenormal (float v) { return std::abs (v) < 1.0e-15f ? 0.0f : v; }

    DelayParams p;
    double fs = 48000.0;
    std::vector<float> bufL, bufR;
    Biquad hcL, hcR, lcL, lcR;
    int writePos = 0, delaySamples = 1;
};

struct ReverbParams
{
    float roomSize   = 0.7f;   // 0..1
    float damping    = 0.45f;  // 0..1
    float width      = 1.0f;   // 0..1
    float preDelayMs = 25.0f;
    float lowCutHz   = 220.0f; // keeps the low end of the mix clean
    float highCutHz  = 9000.0f;
    // SpasiX Hall extras (the classic reverb ignores them)
    float bassDecay  = 0.8f;   // 0.3..1.5: how long the low body lasts vs the mids (<1 = cleaner, less boom)
    float distance   = 0.4f;   // 0..1: close (more early reflections, upfront) .. far (only the tail, behind you)
    float movement   = 0.5f;   // 0..1: how much the tail moves (chorus) - more = lusher, less = still
};

/** The original Schroeder/Moorer ("Freeverb") reverb - kept for comparisons. */
class ClassicReverb
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        const double scale = fs / 44100.0;
        static constexpr int combTunings[8]    = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
        static constexpr int allpassTunings[4] = { 556, 441, 341, 225 };
        constexpr int spread = 23;

        for (int i = 0; i < 8; ++i)
        {
            combL[(size_t) i].init ((int) (combTunings[i] * scale));
            combR[(size_t) i].init ((int) ((combTunings[i] + spread) * scale));
        }
        for (int i = 0; i < 4; ++i)
        {
            apL[(size_t) i].init ((int) (allpassTunings[i] * scale));
            apR[(size_t) i].init ((int) ((allpassTunings[i] + spread) * scale));
        }
        preDelay.assign ((size_t) (0.25 * fs) + 2, 0.0f);
        setParams (p);
        reset();
    }

    void reset()
    {
        for (auto& c : combL) c.clear();
        for (auto& c : combR) c.clear();
        for (auto& a : apL) a.clear();
        for (auto& a : apR) a.clear();
        std::fill (preDelay.begin(), preDelay.end(), 0.0f);
        lowCut.reset(); highCut.reset();
        preWrite = 0;
    }

    void setParams (const ReverbParams& np)
    {
        p = np;
        const float feedback = 0.7f + 0.28f * std::clamp (p.roomSize, 0.0f, 1.0f);
        const float damp     = 0.4f * std::clamp (p.damping, 0.0f, 1.0f);
        for (auto& c : combL) c.set (feedback, damp);
        for (auto& c : combR) c.set (feedback, damp);
        lowCut.setCoeffs (BiquadCoeffs::highPass (fs, p.lowCutHz, 0.707));
        highCut.setCoeffs (BiquadCoeffs::lowPass (fs, p.highCutHz, 0.707));
        if (! preDelay.empty())
            preDelaySamples = std::clamp ((int) (p.preDelayMs * 0.001 * fs), 0, (int) preDelay.size() - 1);
        wet1 = 0.5f * (p.width * 0.5f + 0.5f);
        wet2 = 0.5f * ((1.0f - p.width) * 0.5f);
    }

    /** Mono input in, wet stereo added into outL/outR. */
    void process (const float* in, float* outL, float* outR, int n) noexcept
    {
        if (preDelay.empty()) return;
        const int len = (int) preDelay.size();

        for (int i = 0; i < n; ++i)
        {
            preDelay[(size_t) preWrite] = in[i];
            int rp = preWrite - preDelaySamples;
            if (rp < 0) rp += len;
            if (++preWrite >= len) preWrite = 0;

            const float x = highCut.process (lowCut.process (preDelay[(size_t) rp])) * 0.015f;

            float l = 0, r = 0;
            for (auto& c : combL) l += c.process (x);
            for (auto& c : combR) r += c.process (x);
            for (auto& a : apL) l = a.process (l);
            for (auto& a : apR) r = a.process (r);

            outL[i] += l * wet1 + r * wet2;
            outR[i] += r * wet1 + l * wet2;
        }
    }

private:
    struct Comb
    {
        std::vector<float> buf; int idx = 0; float feedback = 0.8f, damp1 = 0.2f, damp2 = 0.8f, store = 0;
        void init (int size) { buf.assign ((size_t) std::max (size, 1), 0.0f); idx = 0; }
        void clear()         { std::fill (buf.begin(), buf.end(), 0.0f); store = 0; }
        void set (float fb, float d) { feedback = fb; damp1 = d; damp2 = 1.0f - d; }
        float process (float x) noexcept
        {
            const float out = buf[(size_t) idx];
            store = out * damp2 + store * damp1;
            if (std::abs (store) < 1.0e-15f) store = 0;
            buf[(size_t) idx] = x + store * feedback;
            if (++idx >= (int) buf.size()) idx = 0;
            return out;
        }
    };

    struct Allpass
    {
        std::vector<float> buf; int idx = 0;
        void init (int size) { buf.assign ((size_t) std::max (size, 1), 0.0f); idx = 0; }
        void clear()         { std::fill (buf.begin(), buf.end(), 0.0f); }
        float process (float x) noexcept
        {
            const float b = buf[(size_t) idx];
            buf[(size_t) idx] = std::abs (b) < 1.0e-15f ? x : x + b * 0.5f;
            if (++idx >= (int) buf.size()) idx = 0;
            return b - x;
        }
    };

    ReverbParams p;
    double fs = 48000.0;
    std::array<Comb, 8> combL, combR;
    std::array<Allpass, 4> apL, apR;
    std::vector<float> preDelay;
    Biquad lowCut, highCut;
    int preWrite = 0, preDelaySamples = 0;
    float wet1 = 0.5f, wet2 = 0.0f;
};

/** SpasiX Hall: the premium reverb. A 16-line feedback delay network (the design behind high-end studio reverbs):
      - 4 diffusers smear the voice into a dense, smooth wash (no "metallic" ringing, no flutter on consonants),
      - 16 delay lines of prime lengths, mixed by a Householder matrix: every echo feeds every other one,
      - slowly moving delay times (chorused tail) so long notes bloom instead of ringing at one pitch,
      - frequency-dependent decay: the highs fade faster than the body, like a real hall (Darkness),
      - a few early reflections give the size of the room before the tail arrives.
    Same controls as before (size, darkness, width, pre-delay, low / high cut), so every preset just sounds better.
    Output is 100% wet, mono in -> stereo added into outL / outR. */
class Reverb
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        const double sc = fs / 48000.0;
        static constexpr int lens[N] = { 1009, 1123, 1237, 1361, 1489, 1601, 1733, 1867, 1999, 2131, 2267, 2399, 2539, 2677, 2819, 2953 };
        for (int i = 0; i < N; ++i)
        {
            baseLen[(size_t) i] = (float) (lens[i] * sc);
            line[(size_t) i].assign ((size_t) (lens[i] * sc * 1.03 + 16), 0.0f);
            lfoPhase[(size_t) i] = (float) i * 0.39f;
        }
        static constexpr int diff[4] = { 142, 107, 379, 277 };
        for (int i = 0; i < 4; ++i) diffuser[(size_t) i].init ((int) (diff[i] * sc));
        static constexpr int erTaps[6] = { 389, 701, 1033, 1361, 1789, 2251 };   // early reflections (ms-ish spread)
        for (int i = 0; i < 6; ++i) erTap[(size_t) i] = (int) (erTaps[i] * sc);
        er.assign ((size_t) (2400 * sc + 4), 0.0f);
        preDelay.assign ((size_t) (0.25 * fs) + 2, 0.0f);
        setParams (p);
        reset();
    }

    void reset()
    {
        for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
        for (auto& d : diffuser) d.clear();
        std::fill (er.begin(), er.end(), 0.0f);
        std::fill (preDelay.begin(), preDelay.end(), 0.0f);
        damp.fill (0.0f);
        low.fill (0.0f);
        lowCut.reset(); highCut.reset();
        preWrite = 0; erWrite = 0; writePos = 0;
    }

    void setParams (const ReverbParams& np)
    {
        p = np;
        // the same decay feel as the classic reverb at the same Size (presets keep their character)
        const double fb = 0.7 + 0.28 * std::clamp ((double) p.roomSize, 0.0, 1.0);
        rt60 = std::clamp (-3.0 * 0.0312 / std::log10 (fb), 0.25, 9.0);
        const double rtLow = rt60 * std::clamp ((double) p.bassDecay, 0.3, 1.5);
        for (int i = 0; i < N; ++i)
        {
            gain[(size_t) i]    = (float) std::pow (10.0, -3.0 * baseLen[(size_t) i] / (rt60 * fs));
            lowGain[(size_t) i] = (float) std::pow (10.0, -3.0 * baseLen[(size_t) i] / (rtLow * fs));
        }
        lowCoef = (float) (1.0 - std::exp (-2.0 * 3.14159265358979 * 250.0 / fs));
        erLevel = 0.15f + 0.9f * (1.0f - std::clamp (p.distance, 0.0f, 1.0f));
        tailLevel = 0.75f + 0.5f * std::clamp (p.distance, 0.0f, 1.0f);
        modDepth = (float) (fs * 0.0022 * std::clamp (p.movement, 0.0f, 1.0f));
        // Darkness: how much faster the highs die than the body
        dampCoef = 0.05f + 0.6f * std::clamp (p.damping, 0.0f, 1.0f);
        lowCut.setCoeffs (BiquadCoeffs::highPass (fs, p.lowCutHz, 0.707));
        highCut.setCoeffs (BiquadCoeffs::lowPass (fs, p.highCutHz, 0.707));
        if (! preDelay.empty())
            preDelaySamples = std::clamp ((int) (p.preDelayMs * 0.001 * fs), 0, (int) preDelay.size() - 1);
        width = std::clamp (p.width, 0.0f, 1.0f);
    }

    void process (const float* in, float* outL, float* outR, int n) noexcept
    {
        if (preDelay.empty() || line[0].empty()) return;
        const int pdLen = (int) preDelay.size(), erLen = (int) er.size();
        const float lfoStep = (float) (2.0 * 3.14159265358979 * 0.31 / fs);
        const float depth = modDepth;   // up to ~2 ms of movement
        for (int i = 0; i < n; ++i)
        {
            preDelay[(size_t) preWrite] = in[i];
            int rp = preWrite - preDelaySamples;
            if (rp < 0) rp += pdLen;
            if (++preWrite >= pdLen) preWrite = 0;
            float x = highCut.process (lowCut.process (preDelay[(size_t) rp]));

            // early reflections
            er[(size_t) erWrite] = x;
            float erL = 0, erR = 0;
            for (int t = 0; t < 6; ++t)
            {
                int q = erWrite - erTap[(size_t) t];
                if (q < 0) q += erLen;
                const float v = er[(size_t) q] * (0.55f - 0.07f * (float) t);
                ((t & 1) ? erR : erL) += v;
            }
            if (++erWrite >= erLen) erWrite = 0;

            // diffusion
            for (auto& d : diffuser) x = d.process (x);

            // read every line (the moving ones with a fractional tap)
            std::array<float, N> o {};
            for (int k = 0; k < N; ++k)
            {
                auto& L = line[(size_t) k];
                const int len = (int) L.size();
                float delay = baseLen[(size_t) k];
                if (k % 4 == 0)
                {
                    lfoPhase[(size_t) k] += lfoStep * (1.0f + 0.13f * (float) k);
                    if (lfoPhase[(size_t) k] > 6.2831853f) lfoPhase[(size_t) k] -= 6.2831853f;
                    delay += depth * std::sin (lfoPhase[(size_t) k]);
                }
                // the position inside THIS line (always small): a float of the ever-growing counter loses precision after
                // 2^24 samples (5:49 at 48 kHz) and the reverb tails turned glassy / metallic from there to the end
                float rpos = (float) (writePos % len) - delay;
                while (rpos < 0) rpos += (float) len;
                const int i0 = (int) rpos % len, i1 = (i0 + 1) % len;
                const float fr = rpos - std::floor (rpos);
                o[(size_t) k] = L[(size_t) i0] + (L[(size_t) i1] - L[(size_t) i0]) * fr;
            }
            // Householder mix: y_k = o_k - 2/N * sum(o)
            float sum = 0;
            for (auto v : o) sum += v;
            const float h = sum * (2.0f / (float) N);
            float wl = 0, wr = 0;
            for (int k = 0; k < N; ++k)
            {
                float y = o[(size_t) k] - h;
                // frequency-dependent decay (one-pole low-pass in the loop)
                damp[(size_t) k] += (y - damp[(size_t) k]) * (1.0f - dampCoef);
                // the body below ~250 Hz decays on its own clock (Bass decay)
                low[(size_t) k] += (damp[(size_t) k] - low[(size_t) k]) * lowCoef;
                y = (damp[(size_t) k] - low[(size_t) k]) * gain[(size_t) k] + low[(size_t) k] * lowGain[(size_t) k];
                auto& L = line[(size_t) k];
                L[(size_t) (writePos % (int) L.size())] = y + x * inGain[(size_t) k];
                (k < N / 2 ? wl : wr) += o[(size_t) k] * ((k & 1) ? -1.0f : 1.0f);
            }
            ++writePos;
            if (writePos >= (1 << 30)) writePos = 0;

            const float l = (wl * tailLevel + erL * erLevel * 0.6f) * outScale, r = (wr * tailLevel + erR * erLevel * 0.6f) * outScale;
            const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * width;
            outL[i] += mid + side;
            outR[i] += mid - side;
        }
    }

private:
    static constexpr int N = 16;
    struct Diffuser
    {
        std::vector<float> buf; int idx = 0;
        void init (int size) { buf.assign ((size_t) std::max (size, 1), 0.0f); idx = 0; }
        void clear()         { std::fill (buf.begin(), buf.end(), 0.0f); }
        float process (float x) noexcept
        {
            const float b = buf[(size_t) idx];
            const float v = x + b * 0.62f;
            buf[(size_t) idx] = std::abs (v) < 1.0e-15f ? 0.0f : v;
            if (++idx >= (int) buf.size()) idx = 0;
            return b - v * 0.62f;
        }
    };
    ReverbParams p;
    double fs = 48000.0, rt60 = 2.0;
    std::array<std::vector<float>, N> line;
    std::array<float, N> baseLen {}, gain {}, damp {}, lfoPhase {}, low {}, lowGain {};
    float lowCoef = 0.03f, erLevel = 0.6f, tailLevel = 1.0f, modDepth = 50.0f;
    static constexpr std::array<float, N> inGain { 1,-1,1,-1, 1,1,-1,-1, 1,-1,-1,1, -1,1,1,-1 };
    std::array<Diffuser, 4> diffuser;
    std::array<int, 6> erTap {};
    std::vector<float> er, preDelay;
    Biquad lowCut, highCut;
    float dampCoef = 0.3f, width = 1.0f;
    static constexpr float outScale = 0.0475f;   // matched to the classic reverb's level (see CoreTests)
    int preWrite = 0, preDelaySamples = 0, erWrite = 0, writePos = 0;
};

/** Look-ahead peak limiter that guarantees the output never exceeds the ceiling.
    Gain = moving average of (sliding minimum of required gain), which reaches the
    required gain before each peak leaves the look-ahead delay line. */
class Limiter
{
public:
    void prepare (double sampleRate, int numChannels = 2, float lookAheadMs = 5.0f)
    {
        fs = sampleRate;
        look = std::max (1, (int) (lookAheadMs * 0.001 * fs));
        window = look + 1;
        channels = std::clamp (numChannels, 1, 2);
        for (auto& d : delay) d.assign ((size_t) look, 0.0f);
        reqRing.assign ((size_t) window, 1.0f);
        avgRing.assign ((size_t) look, 1.0f);
        setReleaseMs (releaseMs);
        reset();
    }

    void reset()
    {
        for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (reqRing.begin(), reqRing.end(), 1.0f);
        std::fill (avgRing.begin(), avgRing.end(), 1.0f);
        avgSum = (double) look;
        smoothed = 1.0f; pos = 0; reqPos = 0; avgPos = 0; lastGain = 1.0f;
    }

    void setCeilingDb (float db)   { ceiling = dbToGain (db); }
    void setReleaseMs (float ms)   { releaseMs = ms; releaseC = timeCoeff (fs, ms); }

    void process (float* l, float* r, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float pk = std::max (std::abs (l[i]), r != nullptr ? std::abs (r[i]) : 0.0f);
            const float req = pk > ceiling ? ceiling / pk : 1.0f;

            reqRing[(size_t) reqPos] = req;
            if (++reqPos >= window) reqPos = 0;
            float m = 1.0f;
            for (float v : reqRing) m = std::min (m, v);

            smoothed = m < smoothed ? m : releaseC * smoothed + (1.0f - releaseC) * m;
            smoothed = std::min (smoothed, m);

            avgSum += (double) smoothed - (double) avgRing[(size_t) avgPos];
            avgRing[(size_t) avgPos] = smoothed;
            if (++avgPos >= look) avgPos = 0;
            const float g = (float) (avgSum / look);

            const float dl = delay[0][(size_t) pos];
            delay[0][(size_t) pos] = l[i];
            l[i] = std::clamp (dl * g, -ceiling, ceiling);   // clamp guards float rounding only
            if (r != nullptr)
            {
                const float dr = delay[1][(size_t) pos];
                delay[1][(size_t) pos] = r[i];
                r[i] = std::clamp (dr * g, -ceiling, ceiling);
            }
            if (++pos >= look) pos = 0;
            lastGain = g;
        }
    }

    int   getLatencySamples() const noexcept { return look; }
    float getGainReductionDb() const noexcept { return -gainToDb (lastGain); }

private:
    double fs = 48000.0;
    int look = 240, window = 241, channels = 2, pos = 0, reqPos = 0, avgPos = 0;
    std::array<std::vector<float>, 2> delay;
    std::vector<float> reqRing, avgRing;
    double avgSum = 0;
    float ceiling = 1.0f, releaseMs = 80.0f, releaseC = 0.99f, smoothed = 1.0f, lastGain = 1.0f;
};

enum class AmpModel { Off, Clean, Crunch, Lead };

/** Simple guitar amp + cabinet simulation for a DI (line/instrument) guitar signal. */
class AmpSim
{
public:
    void prepare (double sampleRate) { fs = sampleRate; configure(); reset(); }
    void reset()                     { for (auto* b : filters()) b->reset(); }

    void setModel (AmpModel m, float drive01, float tone01)
    {
        model = m; drive = std::clamp (drive01, 0.0f, 1.0f); tone = std::clamp (tone01, 0.0f, 1.0f);
        configure();
    }

    float processSample (float x) noexcept
    {
        if (model == AmpModel::Off) return x;
        float s = preHp.process (x);
        s = preMid.process (s) * inGain;
        // asymmetric clipping: tube-style even + odd harmonics
        s = s >= 0.0f ? std::tanh (s) : std::tanh (s * 0.8f) * 1.1f;
        s = bass.process (s); s = mid.process (s); s = treble.process (s);
        s = cabHp.process (s); s = cabRes.process (s); s = cabLp1.process (s); s = cabLp2.process (s);
        return s * outGain;
    }

private:
    std::array<Biquad*, 9> filters() { return { &preHp, &preMid, &bass, &mid, &treble, &cabHp, &cabRes, &cabLp1, &cabLp2 }; }

    void configure()
    {
        float gainDb = 0;
        switch (model)
        {
            case AmpModel::Off:    break;
            case AmpModel::Clean:  gainDb = 2.0f + 8.0f * drive;  break;
            case AmpModel::Crunch: gainDb = 14.0f + 14.0f * drive; break;
            case AmpModel::Lead:   gainDb = 26.0f + 16.0f * drive; break;
        }
        inGain  = dbToGain (gainDb);
        outGain = dbToGain (-std::max (0.0f, gainDb * 0.55f)) * 1.4f;

        preHp.setCoeffs  (BiquadCoeffs::highPass (fs, model == AmpModel::Lead ? 140.0 : 90.0, 0.707));
        preMid.setCoeffs (BiquadCoeffs::peak (fs, 800.0, 0.8, model == AmpModel::Clean ? 0.0 : 4.0));
        bass.setCoeffs   (BiquadCoeffs::lowShelf (fs, 120.0, 0.7, 2.0));
        mid.setCoeffs    (BiquadCoeffs::peak (fs, 650.0, 0.9, model == AmpModel::Clean ? -2.0 : -1.0));
        treble.setCoeffs (BiquadCoeffs::highShelf (fs, 2800.0, 0.7, -4.0 + 8.0 * tone));
        // 4x12-ish cabinet voicing
        cabHp.setCoeffs  (BiquadCoeffs::highPass (fs, 75.0, 0.9));
        cabRes.setCoeffs (BiquadCoeffs::peak (fs, 2200.0, 1.2, 3.0));
        cabLp1.setCoeffs (BiquadCoeffs::lowPass (fs, 5200.0, 0.75));
        cabLp2.setCoeffs (BiquadCoeffs::lowPass (fs, 6500.0, 0.6));
    }

    double fs = 48000.0;
    AmpModel model = AmpModel::Off;
    float drive = 0.3f, tone = 0.5f, inGain = 1, outGain = 1;
    Biquad preHp, preMid, bass, mid, treble, cabHp, cabRes, cabLp1, cabLp2;
};

/** Makes a piezo/pickup acoustic DI sound more like a mic'd acoustic: removes "quack", adds body and air. */
class AcousticBody
{
public:
    void prepare (double sampleRate) { fs = sampleRate; configure(); reset(); }
    void reset()                     { body.reset(); quack.reset(); air.reset(); boom.reset(); }
    void setAmount (float a01)       { amount = std::clamp (a01, 0.0f, 1.0f); configure(); }

    float processSample (float x) noexcept
    {
        if (amount <= 0.0f) return x;
        return air.process (quack.process (body.process (boom.process (x))));
    }

private:
    void configure()
    {
        boom.setCoeffs  (BiquadCoeffs::highPass (fs, 70.0, 0.707));
        body.setCoeffs  (BiquadCoeffs::peak (fs, 190.0, 0.9, 3.0 * amount));
        quack.setCoeffs (BiquadCoeffs::peak (fs, 1600.0, 1.4, -5.0 * amount));
        air.setCoeffs   (BiquadCoeffs::highShelf (fs, 9000.0, 0.7, 3.0 * amount));
    }

    double fs = 48000.0;
    float amount = 0;
    Biquad boom, body, quack, air;
};

} // namespace spasix
