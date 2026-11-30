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
        case SourceType::Bass:              return "Bass";
        case SourceType::Drums:             return "Drums / Percussion";
        case SourceType::Keys:              return "Keys / Piano / Synth";
        case SourceType::Horns:             return "Sax / Horns";
        case SourceType::BackingVocal:      return "Backing Vocal";
        case SourceType::ElectricGuitarMic: return "Electric Guitar (Amp Mic)";
    }
    return "Instrument";
}

bool isVocal (SourceType t)  { return t == SourceType::Vocal || t == SourceType::BackingVocal; }

bool isGuitar (SourceType t)
{
    return t == SourceType::ElectricGuitarDI || t == SourceType::AcousticGuitarDI || t == SourceType::AcousticGuitarMic
        || t == SourceType::ElectricGuitarMic;
}

const char* toString (RecordingMode m)
{
    switch (m)
    {
        case RecordingMode::SplitRig:    return "Split Rig";
        case RecordingMode::OneMic:      return "One Mic";
        case RecordingMode::QuickSketch: return "Quick Sketch";
        case RecordingMode::VocalOnly:   return "Vocal Only";
        case RecordingMode::GuitarOnly:  return "Guitar Only";
        case RecordingMode::GuitarFirst: return "Guitar first, then vocal";
        case RecordingMode::Band:        return "Full Studio";
    }
    return "";
}

const char* describe (RecordingMode m)
{
    switch (m)
    {
        case RecordingMode::SplitRig:
            return "Vocal mic and guitar on separate inputs. Two clean tracks, each with its own chain. "
                   "Optionally, SpasiX can use the guitar line to clean guitar bleed out of the vocal mic.";
        case RecordingMode::OneMic:
            return "One studio mic captures voice and guitar together - the classic live-in-the-room take. "
                   "Mic placement coaching and a performance chain tuned for both sources.";
        case RecordingMode::QuickSketch:
            return "Phone or laptop mic for catching ideas. Heavier cleanup (noise, room, tone) so sketches still sound good.";
        case RecordingMode::VocalOnly:
            return "Just your voice - sing over your own guitar later, or over a backing / karaoke track.";
        case RecordingMode::GuitarOnly:
            return "Just the guitar - lay down the music first, add vocals in the next take.";
        case RecordingMode::Band:
            return "The full studio: any instruments on any inputs, as many tracks as you need. Record what's plugged in together, "
                   "then add more parts on top (bass, keys, drums, harmonies) - each one its own track.";
    }
    return "";
}

SessionSetup SessionSetup::defaultsFor (RecordingMode mode, SourceType guitarType, int vocalInput)
{
    SessionSetup s;
    s.mode = mode;
    const int vocalIn = vocalInput == 1 ? 1 : 0, guitarIn = 1 - vocalIn;
    switch (mode)
    {
        case RecordingMode::SplitRig:
            s.tracks.push_back ({ "Lead Vocal", vocalIn, SourceType::Vocal, false });
            s.tracks.push_back ({ "Guitar", guitarIn, guitarType, true });
            break;
        case RecordingMode::OneMic:
            s.tracks.push_back ({ "Performance", 0, SourceType::OneMicCombined, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::QuickSketch:
            s.tracks.push_back ({ "Sketch", 0, SourceType::PhoneOrLaptopMic, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::VocalOnly:
            s.tracks.push_back ({ "Lead Vocal", vocalIn, SourceType::Vocal, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::GuitarOnly:
            s.tracks.push_back ({ "Guitar", 0, guitarType, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::GuitarFirst:
            // the studio mic on the guitar (its wood and air) + the pickup (its clarity) - two dry lanes of one guitar;
            // the vocal comes next, on the mic alone, with no guitar in it
            s.tracks.push_back ({ "Guitar - mic", vocalIn, SourceType::AcousticGuitarMic, false });
            s.tracks.push_back ({ "Guitar - pickup", guitarIn, SourceType::AcousticGuitarDI, false });
            s.bleedCancel = false;
            break;
        case RecordingMode::Band:
            s.tracks.push_back ({ "Lead Vocal", vocalIn, SourceType::Vocal, false });
            s.tracks.push_back ({ "Guitar", guitarIn, guitarType, false });
            s.bleedCancel = false;
            break;
    }
    return s;
}

const char* toString (SoundStyle s)
{
    switch (s)
    {
        case SoundStyle::Pop:      return "Pop";
        case SoundStyle::Ballad:   return "Ballad";
        case SoundStyle::Rock:     return "Rock";
        case SoundStyle::Acoustic: return "Acoustic";
        case SoundStyle::LoFi:     return "Lo-fi";
    }
    return "";
}

const char* describe (SoundStyle s)
{
    switch (s)
    {
        case SoundStyle::Pop:      return "Bright, upfront, radio-ready";
        case SoundStyle::Ballad:   return "Warm, emotional, lush space";
        case SoundStyle::Rock:     return "Gritty, punchy, driven";
        case SoundStyle::Acoustic: return "Natural, honest, unplugged";
        case SoundStyle::LoFi:     return "Vintage, warm, intimate";
    }
    return "";
}

} // namespace spasix
