#pragma once

#include "Dynamics.h"
#include "PitchCorrect.h"
#include "Effects.h"

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace spasix
{

/** Insert effects that can be chained freely (like a Cubase insert rack). */
enum class ModuleType { EQ, Compressor, DeEsser, Reverb, Delay, Chorus, Saturation, Exciter, Doubler, Bitcrusher, Filter, DynamicEQ, PitchCorrect,
                        Phaser, Flanger, Widener, Drive, Gate, Limiter, Multiband };

const char* toString (ModuleType t);

struct EqBand
{
    enum Kind { LowCut, LowShelf, Peak, HighShelf, HighCut, Notch };
    bool  on = false;
    Kind  kind = Peak;
    float freq = 1000.0f, gainDb = 0.0f, q = 1.0f;
    int   slope = 1;   // cuts: 1 = 12 dB/oct, 2 = 24, 4 = 48 (stages of 12 dB)
};

inline constexpr int maxEqBands = 8;

/** One band's filter (one 12 dB stage for the cuts). */
BiquadCoeffs eqBandCoeffs (const EqBand& b, double fs);
/** The whole EQ's gain at a frequency (dB) - what the Pro EQ draws. */
double eqResponseDb (const std::array<EqBand, maxEqBands>& bands, double fs, double hz);

/** All settings of one insert. Only the fields of its type are used. */
struct ModuleSettings
{
    ModuleType type = ModuleType::EQ;
    bool  bypass = false;
    float mix = 1.0f;                 // 0..1 wet amount (parallel processing)
    float outputDb = 0.0f;

    std::array<EqBand, maxEqBands> bands {};   // EQ (Pro EQ: up to 8 bands)
    CompressorParams comp;            // Compressor
    DeEsserParams deEss;              // DeEsser
    ReverbParams reverb;              // Reverb
    float delayMs = 375.0f;           // Delay
    float delayBeats = 0.0f;          //   > 0: tempo synced (in quarter notes)
    float feedback = 0.3f;
    float lowCutHz = 200.0f, highCutHz = 6000.0f;
    bool  pingPong = true;
    float duckDb = 0.0f;              //   > 0: the echo dips this far while you sing and opens in the gaps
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
    bool  listen = false;             // De-esser: hear only the 's' sounds it works on

    // Multiband compressor: three bands split at mbLowHz / mbHighHz, each with its own compressor and level
    float mbLowHz = 200.0f, mbHighHz = 3000.0f;
    std::array<CompressorParams, 3> mb { CompressorParams { -24.0f, 2.5f, 6.0f, 20.0f, 160.0f, 0.0f },
                                         CompressorParams { -22.0f, 2.0f, 6.0f, 12.0f, 120.0f, 0.0f },
                                         CompressorParams { -26.0f, 2.0f, 6.0f, 5.0f, 90.0f, 0.0f } };
    std::array<float, 3> mbGainDb { 0.0f, 0.0f, 0.0f };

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
    /** New knob values on the running effect - no reset, the reverb / echo tails keep ringing. */
    void update (const ModuleSettings& s) { settings = s; configure(); }
    /** How much it is holding down right now (dB) - compressors, limiter, de-esser; band = multiband band 0..2. */
    float getMeterDb (int band = -1) const noexcept { return band >= 0 && band < 3 ? meterBand[(size_t) band].load() : meter.load(); }

private:
    std::atomic<float> meter { 0.0f };
    std::array<std::atomic<float>, 3> meterBand {};
    // multiband: Linkwitz-Riley crossovers [stage][channel] and one compressor per band
    std::array<std::array<Biquad, 2>, 2> xLowLp, xLowHp, xHighLp, xHighHp, xLowAp1, xLowAp2;
    std::array<Compressor, 3> mbComp;
    std::vector<float> bandL[3], bandR[3];
    Biquad listenBp[2];
    void configure();

    ModuleSettings settings;
    double fs = 48000.0;
    std::vector<float> dryL, dryR, monoIn, wetL, wetR;

    std::array<std::array<std::array<Biquad, 2>, 4>, maxEqBands> eq;   // [band][stage][channel]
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
    float duckEnv = 0.0f;   // the voice's level that ducks the echo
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
    /** Same effects in the same order (only their settings differ)? Then update() is enough - no rebuild. */
    bool matches (const std::vector<ModuleSettings>& list) const
    {
        if (list.size() != modules.size()) return false;
        for (size_t i = 0; i < list.size(); ++i) if (modules[i]->getSettings().type != list[i].type) return false;
        return true;
    }
    void update (const std::vector<ModuleSettings>& list) { for (size_t i = 0; i < list.size() && i < modules.size(); ++i) modules[i]->update (list[i]); }
    void clear() { modules.clear(); }
    void process (float* l, float* r, int n, double bpm) noexcept;
    bool empty() const { return modules.empty(); }
    int size() const { return (int) modules.size(); }
    float getMeterDb (int module, int band = -1) const noexcept
    {
        return module >= 0 && module < (int) modules.size() ? modules[(size_t) module]->getMeterDb (band) : 0.0f;
    }

private:
    std::vector<std::unique_ptr<FxModule>> modules;
};

} // namespace spasix
