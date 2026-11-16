#pragma once

#include <array>

#include "Biquad.h"

#include <cmath>

namespace spasix
{

struct CompressorParams
{
    float thresholdDb = -18.0f;
    float ratio       = 3.0f;
    float kneeDb      = 6.0f;
    float attackMs    = 10.0f;
    float releaseMs   = 120.0f;
    float makeupDb    = 0.0f;
};

/** Feed-forward log-domain compressor (Giannoulis/Massberg/Reiss topology). */
class Compressor
{
public:
    void prepare (double sampleRate) { fs = sampleRate; setParams (p); reset(); }
    void reset()                     { envDb = 0.0f; }

    void setParams (const CompressorParams& np)
    {
        p = np;
        attack  = timeCoeff (fs, p.attackMs);
        release = timeCoeff (fs, p.releaseMs);
        makeup  = dbToGain (p.makeupDb);
    }

    const CompressorParams& getParams() const { return p; }

    /** Static curve: how many dB of reduction for an input level. */
    static float reductionFor (float levelDb, const CompressorParams& p)
    {
        const float over = levelDb - p.thresholdDb;
        const float w    = std::max (p.kneeDb, 0.0f);
        const float slope = 1.0f / std::max (p.ratio, 1.0f) - 1.0f;   // <= 0

        float outDb;
        if (2.0f * over < -w)                outDb = levelDb;
        else if (w > 0.0f && 2.0f * std::abs (over) <= w)
            outDb = levelDb + slope * (over + w * 0.5f) * (over + w * 0.5f) / (2.0f * w);
        else                                  outDb = p.thresholdDb + over / std::max (p.ratio, 1.0f);

        return levelDb - outDb;
    }

    /** Returns the gain to apply for a given detector sample. */
    float computeGain (float detector) noexcept
    {
        const float levelDb = gainToDb (std::abs (detector));
        const float target  = reductionFor (levelDb, p);
        const float c       = target > envDb ? attack : release;
        envDb = c * envDb + (1.0f - c) * target;
        return dbToGain (-envDb) * makeup;
    }

    float processSample (float x) noexcept { return x * computeGain (x); }

    /** Stereo-linked processing in place. */
    void processStereo (float* l, float* r, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = computeGain (std::max (std::abs (l[i]), std::abs (r[i])));
            l[i] *= g;
            r[i] *= g;
        }
    }

    float getGainReductionDb() const noexcept { return envDb; }

private:
    CompressorParams p;
    double fs = 48000.0;
    float attack = 0, release = 0, makeup = 1, envDb = 0;
};

struct GateParams
{
    float thresholdDb = -50.0f;
    float rangeDb     = 18.0f;    // attenuation when closed
    float attackMs    = 1.0f;
    float holdMs      = 60.0f;
    float releaseMs   = 180.0f;
    float hysteresisDb = 4.0f;
};

/** Downward expander/gate with hold and hysteresis - keeps room noise out between phrases. */
class NoiseGate
{
public:
    void prepare (double sampleRate) { fs = sampleRate; setParams (p); reset(); }
    void reset()                     { env = 0; gain = 1; holdCounter = 0; open = true; }

    void setParams (const GateParams& np)
    {
        p = np;
        envRelease = timeCoeff (fs, 20.0);
        attackC    = timeCoeff (fs, p.attackMs);
        releaseC   = timeCoeff (fs, p.releaseMs);
        holdSamples = (int) (p.holdMs * 0.001 * fs);
        closedGain = dbToGain (-p.rangeDb);
    }

    float processSample (float x) noexcept
    {
        const float a = std::abs (x);
        env = a > env ? a : envRelease * env + (1.0f - envRelease) * a;
        const float lvl = gainToDb (env);

        if (lvl > p.thresholdDb)                         { open = true; holdCounter = holdSamples; }
        else if (lvl < p.thresholdDb - p.hysteresisDb)   { if (holdCounter > 0) --holdCounter; else open = false; }

        const float target = open ? 1.0f : closedGain;
        const float c = target > gain ? attackC : releaseC;
        gain = c * gain + (1.0f - c) * target;
        return x * gain;
    }

    bool isOpen() const noexcept { return open; }

private:
    GateParams p;
    double fs = 48000.0;
    float env = 0, gain = 1, envRelease = 0, attackC = 0, releaseC = 0, closedGain = 0.1f;
    int holdSamples = 0, holdCounter = 0;
    bool open = true;
};

struct DeEsserParams
{
    float frequencyHz  = 6500.0f;
    float thresholdDb  = -30.0f;
    float maxReductionDb = 8.0f;
};

/** Dynamic high-shelf de-esser: only the sibilant band is turned down, only while "s" sounds happen. */
class DeEsser
{
public:
    void prepare (double sampleRate) { fs = sampleRate; setParams (p); reset(); }
    void reset()                     { env = 0; reductionDb = 0; shelf.reset(); detector.reset(); counter = 0; }

    void setParams (const DeEsserParams& np)
    {
        p = np;
        detector.setCoeffs (BiquadCoeffs::highPass (fs, p.frequencyHz, 0.707));
        attack  = timeCoeff (fs, 1.5);
        release = timeCoeff (fs, 70.0);
        updateShelf();
    }

    float processSample (float x) noexcept
    {
        const float s = std::abs (detector.process (x));
        const float c = s > env ? attack : release;
        env = c * env + (1.0f - c) * s;

        if (++counter >= 16)
        {
            counter = 0;
            const float over = gainToDb (env) - p.thresholdDb;
            const float target = std::clamp (over * 0.7f, 0.0f, p.maxReductionDb);
            if (std::abs (target - reductionDb) > 0.05f)
            {
                reductionDb = target;
                updateShelf();
            }
        }
        return shelf.process (x);
    }

    float getReductionDb() const noexcept { return reductionDb; }

private:
    void updateShelf() { shelf.setCoeffs (BiquadCoeffs::highShelf (fs, p.frequencyHz * 0.85, 0.7, -reductionDb)); }

    DeEsserParams p;
    double fs = 48000.0;
    Biquad detector, shelf;
    float env = 0, attack = 0, release = 0, reductionDb = 0;
    int counter = 0;
};

/** Dynamic EQ band: a bell that only dips when its frequency range gets loud - e.g. the nasal "honk"
    that comes up on high notes, while the low notes keep their body. Stereo-linked. */
class DynamicEq
{
public:
    void prepare (double sampleRate) { fs = sampleRate; configure (freq, q, thr, maxCut); reset(); }
    void reset()                     { env = 0; reductionDb = 0; for (auto& b : bell) b.reset(); detector.reset(); counter = 0; updateBell(); }
    void configure (float freqHz, float qIn, float thresholdDb, float maxCutDb)
    {
        freq = std::clamp (freqHz, 40.0f, 18000.0f); q = std::clamp (qIn, 0.3f, 8.0f); thr = thresholdDb; maxCut = std::max (0.0f, maxCutDb);
        detector.setCoeffs (BiquadCoeffs::bandPass (fs, freq, q));
        attack = timeCoeff (fs, 5.0);
        release = timeCoeff (fs, 120.0);
        updateBell();
    }
    void processStereo (float* l, float* r, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const float sdet = std::abs (detector.process (0.5f * (l[i] + r[i])));
            const float c = sdet > env ? attack : release;
            env = c * env + (1.0f - c) * sdet;
            if (++counter >= 16)
            {
                counter = 0;
                const float target = std::clamp ((gainToDb (env) - thr) * 0.8f, 0.0f, maxCut);
                if (std::abs (target - reductionDb) > 0.05f) { reductionDb = target; updateBell(); }
            }
            l[i] = bell[0].process (l[i]);
            r[i] = bell[1].process (r[i]);
        }
    }
    float getReductionDb() const noexcept { return reductionDb; }

private:
    void updateBell() { const auto c = BiquadCoeffs::peak (fs, freq, q, -reductionDb); bell[0].setCoeffs (c); bell[1].setCoeffs (c); }
    double fs = 48000.0;
    float freq = 1300.0f, q = 1.4f, thr = -30.0f, maxCut = 4.0f;
    Biquad detector;
    std::array<Biquad, 2> bell;
    float env = 0, attack = 0, release = 0, reductionDb = 0;
    int counter = 0;
};

} // namespace spasix
