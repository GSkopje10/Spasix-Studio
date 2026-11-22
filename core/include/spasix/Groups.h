#pragma once

#include "Session.h"
#include "Dynamics.h"
#include "Effects.h"

#include <array>
#include <vector>

namespace spasix
{

/** Like a real console: every track goes into a group bus (all vocals together, all drums together...),
    each group has one fader, mute, solo and a gentle "glue" compressor, then into the mix.
    Every track can also send to ONE shared room, so the whole band sounds like it played in the same space. */
enum class Group { Vocals, BackingVocals, Guitars, Bass, Drums, Keys, Horns, Other };
inline constexpr int numGroups = 8;

Group groupOf (SourceType s);
const char* groupName (Group g);

struct GroupSettings
{
    float faderDb = 0.0f;
    bool  mute = false;
    bool  solo = false;
    float glue = 0.0f;   // 0..1: bus compression that makes the parts sound like one section
};

struct RoomSettings
{
    bool  on = false;
    float levelDb = 0.0f;
    ReverbParams params { 0.42f, 0.55f, 1.0f, 12.0f, 250.0f, 7500.0f, 0.75f, 0.35f, 0.3f };   // a natural, medium studio room
};

/** What the AI sets when it organises a session. */
GroupSettings organisedGroupSettings (Group g);
/** How much of each kind of track goes to the shared room (drums and backing vocals more, bass none). */
float organisedRoomSend (SourceType s);

class GroupBus
{
public:
    void prepare (double sampleRate);
    void set (const GroupSettings& s);
    void reset() { comp.reset(); }
    /** In place, stereo: glue, then the group fader / mute. */
    void process (float* l, float* r, int n) noexcept;
    float getGainReductionDb() const noexcept { return settings.glue > 0.0f ? comp.getGainReductionDb() : 0.0f; }
    float getPeak() const noexcept { return peak; }

private:
    GroupSettings settings;
    Compressor comp;
    double fs = 48000.0;
    float peak = 0.0f;
};

class SharedRoom
{
public:
    void prepare (double sampleRate, int maxBlock);
    void set (const RoomSettings& s);
    float* sendBuffer() noexcept { return send.data(); }
    void clearSend (int n) noexcept;
    /** The room's sound for this block, added to the mix. */
    void process (float* outL, float* outR, int n) noexcept;
    void reset() { reverb.reset(); }
    bool isOn() const noexcept { return settings.on; }

private:
    RoomSettings settings;
    Reverb reverb;
    std::vector<float> send, wetL, wetR;
};

} // namespace spasix
