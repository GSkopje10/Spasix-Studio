#include "spasix/Session.h"

namespace spasix
{

const char* toString (SourceType t)
{
    switch (t)
    {
        case SourceType::Vocal:             return "Vocal";
        case SourceType::ElectricGuitarDI:  return "Electric Guitar (DI)";
        case SourceType::AcousticGuitarDI:  return "Acoustic Guitar (Pickup)";
        case SourceType::AcousticGuitarMic: return "Acoustic Guitar (Mic)";
        case SourceType::OneMicCombined:    return "Vocal + Guitar (One Mic)";
        case SourceType::PhoneOrLaptopMic:  return "Phone / Laptop Mic";
        case SourceType::Generic:           return "Instrument";
    }
    return "Instrument";
}

bool isVocal (SourceType t)  { return t == SourceType::Vocal; }

bool isGuitar (SourceType t)
{
    return t == SourceType::ElectricGuitarDI || t == SourceType::AcousticGuitarDI || t == SourceType::AcousticGuitarMic;
}

const char* toString (RecordingMode m)
{
    switch (m)
    {
        case RecordingMode::SplitRig:    return "Split Rig";
        case RecordingMode::OneMic:      return "One Mic";
        case RecordingMode::QuickSketch: return "Quick Sketch";
    }
    return "";
}

const char* describe (RecordingMode m)
{
    switch (m)
    {
        case RecordingMode::SplitRig:
            return "Vocal mic and guitar on separate inputs. Two clean tracks, each with its own chain. "
                   "SpasiX uses the guitar line to cancel guitar bleed from the vocal mic.";
        case RecordingMode::OneMic:
            return "One studio mic captures voice and guitar together - the classic live-in-the-room take. "
                   "Mic placement coaching and a performance chain tuned for both sources.";
        case RecordingMode::QuickSketch:
            return "Phone or laptop mic for catching ideas. Heavier cleanup (noise, room, tone) so sketches still sound good.";
    }
    return "";
}

SessionSetup SessionSetup::defaultsFor (RecordingMode mode, SourceType guitarType)
{
    SessionSetup s;
    s.mode = mode;
    switch (mode)
    {
        case RecordingMode::SplitRig:
            s.tracks.push_back ({ "Lead Vocal", 0, SourceType::Vocal, false });
            s.tracks.push_back ({ "Guitar", 1, guitarType, true });
            break;
        case RecordingMode::OneMic:
            s.tracks.push_back ({ "Performance", 0, SourceType::OneMicCombined, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::QuickSketch:
            s.tracks.push_back ({ "Sketch", 0, SourceType::PhoneOrLaptopMic, false });
            s.bleedCancel = false;
            break;
    }
    return s;
}

} // namespace spasix
