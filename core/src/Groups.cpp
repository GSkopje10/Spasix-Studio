#include "spasix/Groups.h"

#include <algorithm>
#include <cmath>

namespace spasix
{

Group groupOf (SourceType s)
{
    switch (s)
    {
        case SourceType::Vocal:             return Group::Vocals;
        case SourceType::OneMicCombined:    return Group::Vocals;
        case SourceType::PhoneOrLaptopMic:  return Group::Vocals;
        case SourceType::BackingVocal:      return Group::BackingVocals;
        case SourceType::ElectricGuitarDI:
        case SourceType::AcousticGuitarDI:
        case SourceType::AcousticGuitarMic:
        case SourceType::ElectricGuitarMic: return Group::Guitars;
        case SourceType::Bass:              return Group::Bass;
        case SourceType::Drums:             return Group::Drums;
        case SourceType::Keys:              return Group::Keys;
        case SourceType::Horns:             return Group::Horns;
        case SourceType::Generic:           break;
    }
    return Group::Other;
}

const char* groupName (Group g)
{
    switch (g)
    {
        case Group::Vocals:        return "Vocals";
        case Group::BackingVocals: return "Backing vocals";
        case Group::Guitars:       return "Guitars";
        case Group::Bass:          return "Bass";
        case Group::Drums:         return "Drums";
        case Group::Keys:          return "Keys";
        case Group::Horns:         return "Horns";
        case Group::Other:         break;
    }
    return "Other";
}

GroupSettings organisedGroupSettings (Group g)
{
    GroupSettings s;
    switch (g)
    {
        case Group::Vocals:        s.glue = 0.25f; break;
        case Group::BackingVocals: s.glue = 0.45f; s.faderDb = -2.0f; break;   // one choir, behind the lead
        case Group::Guitars:       s.glue = 0.25f; break;
        case Group::Bass:          s.glue = 0.35f; break;
        case Group::Drums:         s.glue = 0.5f;  break;                       // the kit as one instrument
        case Group::Keys:          s.glue = 0.25f; break;
        case Group::Horns:         s.glue = 0.3f;  break;
        case Group::Other:         s.glue = 0.2f;  break;
    }
    return s;
}

float organisedRoomSend (SourceType s)
{
    switch (s)
    {
        case SourceType::Vocal:             return 0.10f;
        case SourceType::BackingVocal:      return 0.22f;
        case SourceType::ElectricGuitarDI:
        case SourceType::ElectricGuitarMic: return 0.12f;
        case SourceType::AcousticGuitarDI:
        case SourceType::AcousticGuitarMic: return 0.14f;
        case SourceType::Bass:              return 0.0f;    // the low end stays dry and tight
        case SourceType::Drums:             return 0.16f;
        case SourceType::Keys:              return 0.16f;
        case SourceType::Horns:             return 0.18f;
        case SourceType::OneMicCombined:    return 0.08f;
        case SourceType::PhoneOrLaptopMic:  return 0.05f;
        case SourceType::Generic:           break;
    }
    return 0.12f;
}

// ---------------------------------------------------------------- group bus

void GroupBus::prepare (double sampleRate)
{
    fs = sampleRate;
    comp.prepare (fs);
    set (settings);
}

void GroupBus::set (const GroupSettings& s)
{
    settings = s;
    const float g = std::clamp (s.glue, 0.0f, 1.0f);
    CompressorParams p;
    p.thresholdDb = -6.0f - 10.0f * g;   // more glue: it starts earlier
    p.ratio = 1.5f + 1.5f * g;           // ...and holds more (1.5:1 .. 3:1), always gentle
    p.kneeDb = 8.0f;
    p.attackMs = 30.0f;                  // the hits / consonants pass, the section settles
    p.releaseMs = 220.0f;
    p.makeupDb = 2.0f * g;
    comp.setParams (p);
}

void GroupBus::process (float* l, float* r, int n) noexcept
{
    if (settings.glue > 0.001f) comp.processStereo (l, r, n);
    const float gain = settings.mute ? 0.0f : std::pow (10.0f, settings.faderDb / 20.0f);
    float pk = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        l[i] *= gain;
        r[i] *= gain;
        pk = std::max (pk, std::max (std::abs (l[i]), std::abs (r[i])));
    }
    peak = pk;
}

// ---------------------------------------------------------------- shared room

void SharedRoom::prepare (double sampleRate, int maxBlock)
{
    reverb.prepare (sampleRate);
    send.assign ((size_t) std::max (maxBlock, 1), 0.0f);
    wetL.assign (send.size(), 0.0f);
    wetR.assign (send.size(), 0.0f);
    set (settings);
}

void SharedRoom::set (const RoomSettings& s)
{
    settings = s;
    reverb.setParams (s.params);
}

void SharedRoom::clearSend (int n) noexcept
{
    std::fill (send.begin(), send.begin() + std::min (n, (int) send.size()), 0.0f);
}

void SharedRoom::process (float* outL, float* outR, int n) noexcept
{
    n = std::min (n, (int) send.size());
    if (! settings.on || n <= 0) return;
    std::fill (wetL.begin(), wetL.begin() + n, 0.0f);
    std::fill (wetR.begin(), wetR.begin() + n, 0.0f);
    reverb.process (send.data(), wetL.data(), wetR.data(), n);
    const float g = std::pow (10.0f, settings.levelDb / 20.0f);
    for (int i = 0; i < n; ++i) { outL[i] += wetL[(size_t) i] * g; outR[i] += wetR[(size_t) i] * g; }
}

} // namespace spasix
