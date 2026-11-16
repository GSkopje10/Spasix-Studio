#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace spasix
{

/** SpasiX's own instruments - all synthesised, nothing to download. Play them from a MIDI keyboard,
    the computer keyboard or the screen, and record them as a track. */
enum class InstrumentPatch
{
    GrandPiano, ElectricPiano, Organ, WarmPad, Strings, SynthBass, FingerBass, DrumKit
};

const char* toString (InstrumentPatch p);
inline constexpr InstrumentPatch allInstrumentPatches[] = {
    InstrumentPatch::GrandPiano, InstrumentPatch::ElectricPiano, InstrumentPatch::Organ, InstrumentPatch::WarmPad,
    InstrumentPatch::Strings, InstrumentPatch::SynthBass, InstrumentPatch::FingerBass, InstrumentPatch::DrumKit };

/** Drum kit notes (General MIDI). */
namespace Drum
{
    constexpr int Kick = 36, Rim = 37, Snare = 38, Clap = 39, LowTom = 45, ClosedHat = 42, MidTom = 47, OpenHat = 46, HighTom = 50, Crash = 49, Ride = 51, Shaker = 70;
}

/** A small polyphonic synthesiser (16 voices). Not thread-safe: call everything from the audio thread
    (queue notes from elsewhere and hand them over in render). */
class InstrumentSynth
{
public:
    void prepare (double sampleRate);
    void setPatch (InstrumentPatch p);
    InstrumentPatch getPatch() const { return patch; }
    void noteOn (int note, float velocity01);
    void noteOff (int note);
    void sustainPedal (bool down);
    void allNotesOff();
    /** Adds the instrument into l / r (stereo). */
    void render (float* l, float* r, int n) noexcept;
    float getLevel() const { return level; }

private:
    struct Voice
    {
        bool active = false, released = false, held = false;
        int note = -1;
        float vel = 0.0f;
        double t = 0.0, relT = 0.0;
        float relLevel = 1.0f;
        // oscillators: up to 12 partials as rotating phasors
        std::array<double, 12> c {}, s {}, dc {}, ds {};
        std::array<float, 12> amp {}, decay {};
        int partials = 0;
        double phase[6] {};       // saw / FM oscillators
        double inc[6] {};
        float lp1 = 0, lp2 = 0, lpR1 = 0, lpR2 = 0;   // filter states
        float pan = 0.0f;
        float noiseLp = 0, noiseHp = 0, noisePrev = 0;
        uint32_t age = 0;
    };

    void startVoice (Voice& v, int note, float vel);
    float renderVoice (Voice& v, float& outR) noexcept;
    float noise() noexcept { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed / 2147483648.0f; }

    double fs = 48000.0;
    InstrumentPatch patch = InstrumentPatch::GrandPiano;
    std::array<Voice, 16> voices;
    bool sustain = false;
    uint32_t seed = 12345u, counter = 0;
    float level = 0.0f;
};

} // namespace spasix
