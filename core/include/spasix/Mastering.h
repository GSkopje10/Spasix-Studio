#pragma once

#include "Dynamics.h"
#include "Effects.h"

#include <vector>

namespace spasix
{

enum class MasterTarget { Spotify, AppleMusic, YouTube, SocialMedia, Loud, Custom };

const char* toString (MasterTarget t);
float targetLufs (MasterTarget t);

struct MasterSettings
{
    MasterTarget target = MasterTarget::Spotify;
    float customLufs = -14.0f;
    float ceilingDb  = -1.0f;   // true-peak-safe ceiling for streaming encoders
    float glue       = 0.5f;    // 0..1 bus compression amount
    float warmth     = 0.2f;    // 0..1 tape-style saturation
    float brightness = 0.0f;    // -1..1 tilt EQ
    float lowEnd     = 0.0f;    // -1..1 low shelf
    float width      = 1.1f;    // 0..2 stereo width (1 = unchanged)
};

/** Stereo master bus: tone -> glue compression -> saturation -> width -> limiter. */
class MasteringChain
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    void setSettings (const MasterSettings& s);
    void setInputGainDb (float db) { inputGain = dbToGain (db); }
    void process (float* l, float* r, int n) noexcept;
    int  getLatencySamples() const { return limiter.getLatencySamples(); }
    float getGainReductionDb() const { return glueComp.getGainReductionDb() + limiter.getGainReductionDb(); }

private:
    MasterSettings settings;
    double fs = 48000.0;
    float inputGain = 1.0f;
    Biquad lowL, lowR, highL, highR, subL, subR;
    Compressor glueComp;
    Saturator satL, satR;
    Limiter limiter;
};

struct MasterResult
{
    float lufsBefore = -70, lufsAfter = -70;
    float truePeakAfter = -120;
    float gainAppliedDb = 0;
    float loudnessRangeLu = 0;
    int   passes = 0;
};

/** Offline mastering: renders the mix through the chain, iterating the input gain until the
    integrated loudness hits the platform target (within 0.3 LU). l/r are replaced with the master. */
MasterResult masterOffline (std::vector<float>& l, std::vector<float>& r, double fs, const MasterSettings& settings);

} // namespace spasix
