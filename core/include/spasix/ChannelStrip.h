#pragma once

#include <limits>

#include "Dynamics.h"
#include "Effects.h"
#include "Modules.h"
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

    float exciter = 0.0f;   // 0..1 rebuilds "air" on dull / band-limited recordings
    float doubler = 0.0f;   // 0..1 stereo double for width

    /** Optional insert rack (e.g. an imported Cubase vocal chain). When not empty it replaces the
        built-in EQ / de-esser / compressor / warmth stages. */
    std::vector<ModuleSettings> inserts;
    std::string chainName;

    float pan = 0.0f;       // -1..1
    float faderDb = 0.0f;
    bool  mute = false;

    float roomSend = 0.0f;  // 0..1: into the ONE room the whole band shares (post-fader)
    int   busGroup = -1;    // the group bus it plays through: -1 = by its kind (vocal -> Vocals...)
};

struct Preset
{
    std::string     name;
    std::string     description;
    SourceType      source;
    ChannelSettings settings;
    std::string     family;   // "Your sound" for the presets built around the user's voice and guitar
};

/** The same sound as an explicit effects chain (EQ, de-esser, compressors, tape, exciter, doubler as inserts),
    so every preset can be seen and edited module by module. Low cut, gate and sends stay on the channel. */
ChannelSettings toRack (const ChannelSettings& s);

/** For a stereo song: everything as inserts, including the reverb / delay sends. */
std::vector<ModuleSettings> toStereoRack (const ChannelSettings& s);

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

    /** Changing effects while the song plays, without a click or a gap:
        prepareChains() builds any NEW effects (call it outside the audio lock - it allocates),
        applySettings() then swaps them in (cheap) and crossfades from the old sound over ~40 ms. */
    struct Prepared { FxChain chain, extras; bool newChain = false, newExtras = false; };
    Prepared prepareChains (const ChannelSettings& s) const;
    void applySettings (const ChannelSettings& s, Prepared&& p);
    const ChannelSettings& getSettings() const { return settings; }

    /** Processes `in` (mono, untouched) and ADDS the stereo result into outL/outR. */
    void process (const float* in, float* outL, float* outR, int n) noexcept;

    /** Tempo for synced delays in inserts. */
    void setBpm (double b) { bpm = b; }

    /** Bypass every effect (dry A/B listening): only gain, pan and fader stay. */
    void setBypassed (bool b) { bypassed = b; }
    /** The shared room's send buffer (the engine's), or nullptr: no room send. */
    void setRoomBus (float* buffer) { roomBus = buffer; }

    /** Automation for the next block (set before process): volume change in dB on top of the fader,
        pan and room send that replace the track's own (NaN = not automated). Changes glide over the block - no clicks. */
    void setAutomation (float volumeDb, float pan, float room) noexcept { autoDb = volumeDb; autoPan = pan; autoRoom = room; }
    void clearAutomation() noexcept { autoDb = 0.0f; autoPan = autoRoom = std::numeric_limits<float>::quiet_NaN(); }
    /** A rack effect's meter (dB held down) - for the compressor / limiter / multiband graphs. */
    float getModuleMeterDb (int module, int band = -1) const noexcept { return chain.getMeterDb (module, band); }

    float getPeak() const noexcept               { return peak; }
    float getGainReductionDb() const noexcept    { return grDb; }
    float getDeEssReductionDb() const noexcept   { return deEsser.getReductionDb(); }

private:
    float* roomBus = nullptr;
    float autoDb = 0.0f, autoPan = std::numeric_limits<float>::quiet_NaN(), autoRoom = std::numeric_limits<float>::quiet_NaN();
    float lastGain = -1.0f, lastPan = 0.0f, lastRoom = 0.0f;   // where the previous block ended (for gliding)
    std::vector<float> gainRamp;
    void updateFilters();

    ChannelSettings settings;
    double fs = 48000.0;
    std::vector<float> dry, wetL, wetR, send, stL, stR;
    FxChain chain, extras;   // inserts; exciter + doubler
    FxChain oldChain;        // the previous inserts, fading out after a change
    int fadeLeft = 0, fadeLen = 0;
    std::vector<float> oldL, oldR;
    static std::vector<ModuleSettings> extrasFor (const ChannelSettings& s);
    int maxBlock = 512;
    double bpm = 0.0;
    bool bypassed = false;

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
