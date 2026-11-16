#pragma once

#include "Dynamics.h"
#include "PitchCorrect.h"
#include "Effects.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace spasix
{

/** Insert effects that can be chained freely (like a Cubase insert rack). */
enum class ModuleType { EQ, Compressor, DeEsser, Reverb, Delay, Chorus, Saturation, Exciter, Doubler, Bitcrusher, Filter, DynamicEQ, PitchCorrect,
                        Phaser, Flanger, Widener, Drive, Gate, Limiter };

const char* toString (ModuleType t);

struct EqBand
{
    enum Kind { LowCut, LowShelf, Peak, HighShelf, HighCut };
    bool  on = false;
    Kind  kind = Peak;
    float freq = 1000.0f, gainDb = 0.0f, q = 1.0f;
};

/** All settings of one insert. Only the fields of its type are used. */
struct ModuleSettings
{
    ModuleType type = ModuleType::EQ;
    bool  bypass = false;
    float mix = 1.0f;                 // 0..1 wet amount (parallel processing)
    float outputDb = 0.0f;

    std::array<EqBand, 4> bands {};   // EQ
    CompressorParams comp;            // Compressor
    DeEsserParams deEss;              // DeEsser
    ReverbParams reverb;              // Reverb
    float delayMs = 375.0f;           // Delay
    float delayBeats = 0.0f;          //   > 0: tempo synced (in quarter notes)
    float feedback = 0.3f;
    float lowCutHz = 200.0f, highCutHz = 6000.0f;
    bool  pingPong = true;
    float rateHz = 0.6f, depthMs = 3.0f, baseDelayMs = 18.0f;   // Chorus / Doubler
    float drive = 0.3f;               // Saturation / Exciter amount 0..1
    float freqHz = 3500.0f, resonance = 0.7f;                  // Exciter / Filter / DynamicEQ (centre, Q)
    int   filterKind = 0;             // 0 low-pass, 1 high-pass, 2 band-pass
    float bits = 8.0f;                // Bitcrusher
    int   downsample = 2;

    int   tuneKey = -1, tuneScale = 0;   // PitchCorrect: -1 any note, else 0 = C..11 = B; 0 major, 1 minor
    float tuneSpeed = 0.6f, tuneAmount = 0.6f;   // 0 instant .. 1 slow & natural; how far notes move
    GateParams gate;                  // Gate
    float ceilingDb = -1.0f;          // Limiter
    float width = 1.5f;               // Widener: 1 = unchanged, 2 = very wide

    std::string label;                // e.g. "StudioEQ" when imported
};

/** Processes one insert on a stereo signal, in place. */
class FxModule
{
public:
    explicit FxModule (const ModuleSettings& s) : settings (s) {}
    void prepare (double sampleRate, int maxBlock);
    void process (float* l, float* r, int n, double bpm) noexcept;
    const ModuleSettings& getSettings() const { return settings; }

private:
    void configure();

    ModuleSettings settings;
    double fs = 48000.0;
    std::vector<float> dryL, dryR, monoIn, wetL, wetR;

    std::array<std::array<Biquad, 2>, 4> eq;   // [band][channel]
    Compressor comp;
    DeEsser deEssL, deEssR;
    DynamicEq dynEq;
    PitchCorrector tuner;
    bool tunerReady = false;
    std::array<std::array<float, 2>, 6> phaserState {};   // all-pass stages [stage][channel]
    float flangerFbL = 0, flangerFbR = 0;
    NoiseGate gateL, gateR;
    Limiter limiter;
    std::array<Biquad, 2> driveTone;
    Reverb reverb;
    StereoDelay delay;
    Saturator satL, satR;
    std::array<Biquad, 2> exHp1, exHp2, filt1, filt2;

    // modulated delay (chorus / doubler)
    std::vector<float> modBufL, modBufR;
    int modPos = 0;
    double lfoPhase = 0.0;

    // bitcrusher
    int holdCount = 0;
    float holdL = 0, holdR = 0;
};

/** An ordered rack of inserts. */
class FxChain
{
public:
    void set (const std::vector<ModuleSettings>& modules, double sampleRate, int maxBlock);
    void process (float* l, float* r, int n, double bpm) noexcept;
    bool empty() const { return modules.empty(); }

private:
    std::vector<std::unique_ptr<FxModule>> modules;
};

} // namespace spasix
