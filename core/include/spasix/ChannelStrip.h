#pragma once

#include "Dynamics.h"
#include "Effects.h"
#include "Session.h"

#include <string>
#include <vector>

namespace spasix
{

/** Every parameter of one track's processing chain. Plain data: copy it, store it in presets. */
struct ChannelSettings
{
    float inputGainDb = 0.0f;

    bool  hpfOn = true;
    float hpfHz = 80.0f;

    bool       gateOn = false;
    GateParams gate;

    AmpModel amp = AmpModel::Off;
    float    ampDrive = 0.4f;
    float    ampTone  = 0.5f;
    float    acousticBody = 0.0f;   // 0..1, for pickup acoustic guitars

    // Musical 4-band EQ
    float lowDb = 0.0f;      float lowHz = 120.0f;      // low shelf: weight / body
    float mudDb = 0.0f;      float mudHz = 300.0f;      // bell: boxiness / mud
    float presenceDb = 0.0f; float presenceHz = 3500.0f; // bell: clarity / intelligibility
    float airDb = 0.0f;      float airHz = 11000.0f;    // high shelf: sparkle / air

    bool          deEssOn = false;
    DeEsserParams deEss;

    bool             compOn = true;
    CompressorParams comp;
    bool             comp2On = false;      // second, faster "peak catcher" stage for vocals
    CompressorParams comp2 { -8.0f, 6.0f, 2.0f, 1.0f, 60.0f, 0.0f };

    float warmth = 0.0f;   // 0..1 saturation

    float       delaySend = 0.0f;   // 0..1
    DelayParams delay;
    float       reverbSend = 0.0f;  // 0..1
    ReverbParams reverb;

    float pan = 0.0f;       // -1..1
    float faderDb = 0.0f;
    bool  mute = false;
};

struct Preset
{
    std::string     name;
    std::string     description;
    SourceType      source;
    ChannelSettings settings;
};

/** Built-in preset library ("Radio Pop Lead", "Warm Plate Ballad", ...). */
const std::vector<Preset>& presetLibrary();
std::vector<const Preset*> presetsFor (SourceType source);
ChannelSettings defaultSettingsFor (SourceType source);

/** The preset that best matches a sound style for this kind of track. */
const Preset* presetForStyle (SourceType source, SoundStyle style);

/** One track's complete chain: mono in -> stereo out, with built-in delay and reverb sends. */
class ChannelStrip
{
public:
    void prepare (double sampleRate, int maxBlockSize);
    void reset();
    void setSettings (const ChannelSettings& s);
    const ChannelSettings& getSettings() const { return settings; }

    /** Processes `in` (mono, untouched) and ADDS the stereo result into outL/outR. */
    void process (const float* in, float* outL, float* outR, int n) noexcept;

    float getPeak() const noexcept               { return peak; }
    float getGainReductionDb() const noexcept    { return grDb; }
    float getDeEssReductionDb() const noexcept   { return deEsser.getReductionDb(); }

private:
    void updateFilters();

    ChannelSettings settings;
    double fs = 48000.0;
    std::vector<float> dry, wetL, wetR, send;

    Biquad hpf1, hpf2, low, mud, presence, air;
    NoiseGate gate;
    AmpSim ampSim;
    AcousticBody acoustic;
    DeEsser deEsser;
    Compressor comp, comp2;
    Saturator saturator;
    StereoDelay delay;
    Reverb reverb;

    float peak = 0.0f, grDb = 0.0f;
};

} // namespace spasix
