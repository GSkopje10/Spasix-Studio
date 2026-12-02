#pragma once

#include <string>
#include <vector>

namespace spasix
{

/** What kind of sound a track carries - drives presets, analysis targets and advice. */
enum class SourceType
{
    Vocal,              // dedicated vocal mic (e.g. SM7B, SM58, condenser)
    ElectricGuitarDI,   // electric guitar straight into an instrument input
    AcousticGuitarDI,   // acoustic guitar with a pickup into an instrument input
    AcousticGuitarMic,  // acoustic guitar captured with a microphone
    OneMicCombined,     // vocals + guitar captured together through one mic
    PhoneOrLaptopMic,   // quick sketch through a built-in mic
    Generic,            // any other instrument
    // added for multi-instrument sessions (new values go at the end: takes store them as numbers)
    Bass,               // bass guitar (DI or amp mic) or synth bass
    Drums,              // drum kit / percussion (overheads, a kick mic, a cajon)
    Keys,               // piano, keyboard, synth (line in or SpasiX's own instruments)
    Horns,              // sax, trumpet, any wind or brass on a mic
    BackingVocal,       // harmonies and doubles behind the lead
    ElectricGuitarMic   // electric guitar amp with a mic in front
};

/** Every kind of track, in the order a menu shows them. */
inline constexpr SourceType allSourceTypes[] = {
    SourceType::Vocal, SourceType::BackingVocal, SourceType::AcousticGuitarDI, SourceType::AcousticGuitarMic,
    SourceType::ElectricGuitarDI, SourceType::ElectricGuitarMic, SourceType::Bass, SourceType::Keys,
    SourceType::Drums, SourceType::Horns, SourceType::OneMicCombined, SourceType::PhoneOrLaptopMic, SourceType::Generic };

const char* toString (SourceType t);
bool isVocal (SourceType t);
bool isGuitar (SourceType t);

/** The ways of working in SpasiX Studio. */
enum class RecordingMode
{
    SplitRig,     // Mic for vocals + guitar on its own line input. Separate tracks, bleed cancelling.
    OneMic,       // One studio mic captures the whole performance (vocal + guitar together).
    QuickSketch,  // Phone / laptop mic, for capturing ideas fast.
    VocalOnly,    // Just the voice (e.g. over a backing / karaoke track)
    GuitarOnly,   // Just the guitar
    Band,         // Full studio: any instruments, as many tracks as you need (record together, then add parts)
    GuitarFirst   // Step 1: the guitar on the studio mic AND the pickup (two dry lanes); step 2: the vocal on the mic alone
};

/** One-word sound style that picks a matching preset for every track. */
enum class SoundStyle { Pop, Ballad, Rock, Acoustic, LoFi };
const char* toString (SoundStyle s);
const char* describe (SoundStyle s);

const char* toString (RecordingMode m);
const char* describe (RecordingMode m);

struct TrackSetup
{
    std::string name;
    int         inputChannel = 0;     // physical input index on the interface (0-based)
    SourceType  source = SourceType::Vocal;
    bool        isBleedReference = false;   // the guitar line used to clean the vocal mic
    unsigned int colour = 0;           // your own lane colour (ARGB); 0 = the instrument's colour
    bool        armed = true;          // false: this line is switched off - it is not recorded
};

struct SessionSetup
{
    RecordingMode mode = RecordingMode::SplitRig;
    std::vector<TrackSetup> tracks;
    std::string backingTrack;   // optional audio file played while recording (karaoke)
    float  backingGainDb = -6.0f;
    double bpm = 0.0;           // 0 = free time (no click)
    int    beatsPerBar = 4;
    bool   bleedCancel = false;  // Split Rig only

    /** Sensible defaults per mode, assuming a 2+ input interface such as a Scarlett 4i4.
        vocalInput: which input the vocal mic is in (0 = input 1, 1 = input 2); the guitar takes the other one. */
    static SessionSetup defaultsFor (RecordingMode mode, SourceType guitarType = SourceType::AcousticGuitarDI, int vocalInput = 0);
};

} // namespace spasix
