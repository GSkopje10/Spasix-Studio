#pragma once

#include <JuceHeader.h>

#include "spasix/Analysis.h"
#include "spasix/BleedCanceller.h"
#include "spasix/ChannelStrip.h"
#include "spasix/Loudness.h"
#include "spasix/Mastering.h"
#include "spasix/Session.h"

#include <array>
#include <atomic>
#include <optional>

/** One recording pass: a folder holding one dry mono WAV per track. */
struct Take
{
    int number = 0;
    juce::File folder;
    juce::StringArray trackNames;
    juce::Array<juce::File> trackFiles;
    double lengthSec = 0;
    double bpm = 0;
    juce::Time recorded;

    std::vector<std::optional<spasix::TakeReport>> reports;   // per track, filled by the AI coach
};

/** Everything that touches audio: devices, monitoring, recording, playback, rendering. */
class AudioEngine : private juce::AudioIODeviceCallback,
                    public juce::ChangeBroadcaster
{
public:
    static constexpr int maxTracks = 2;

    enum class State { Stopped, CountIn, Recording, Playing, SoundCheck };

    AudioEngine();
    ~AudioEngine() override;

    juce::AudioDeviceManager& getDeviceManager() { return deviceManager; }

    /** Picks the best available driver and device (Focusrite/Scarlett, ASIO first), 48 kHz, low latency. */
    juce::String autoSetup();
    juce::String getDeviceSummary() const;
    juce::StringArray getInputChannelNames() const;

    // ------------------------------------------------ session
    void setSession (const spasix::SessionSetup& s);
    const spasix::SessionSetup& getSession() const { return session; }
    void setSongName (const juce::String& name);
    juce::String getSongName() const { return songName; }
    juce::File getSongFolder() const;

    void setTrackSettings (int track, const spasix::ChannelSettings& s);
    spasix::ChannelSettings getTrackSettings (int track) const;
    void setMasterSettings (const spasix::MasterSettings& s);
    spasix::MasterSettings getMasterSettings() const { return masterSettings; }

    void setMonitoring (bool on)        { monitorOn = on; }
    void setMonitorFx (bool on)         { monitorFx = on; }
    void setClick (bool on)             { clickOn = on; }
    void setCountIn (bool on)           { countInOn = on; }
    void setMasterPreview (bool on)     { masterPreview = on; }
    bool isMonitoring() const           { return monitorOn; }
    bool isMonitorFx() const            { return monitorFx; }
    bool isClickOn() const              { return clickOn; }
    bool isCountInOn() const            { return countInOn; }
    bool isMasterPreview() const        { return masterPreview; }

    // ------------------------------------------------ transport
    bool startRecording();
    void startPlayback();
    void stop();
    State getState() const              { return state.load(); }
    double getPositionSec() const;
    double getCountInRemainingBeats() const;

    /** Records a few seconds from every track input and runs the analyser on it. */
    void startSoundCheck (double seconds = 6.0);
    std::vector<spasix::TakeReport> getSoundCheckResults() const;
    bool hasSoundCheckResults() const   { return soundCheckReady.load(); }

    // ------------------------------------------------ takes
    juce::Array<Take>& getTakes()       { return takes; }
    int  getSelectedTake() const        { return selectedTake; }
    bool selectTake (int index);        // loads it for playback
    const juce::AudioBuffer<float>* getLoadedTrack (int track) const;
    void scanTakesOnDisk();

    /** Mixes the take through the track chains (+ bleed cancelling), offline. */
    juce::AudioBuffer<float> renderMix (int takeIndex, std::function<bool (float)> progress = {});

    /** Renders, masters and writes WAV + FLAC files into <song>/Exports. */
    struct ExportResult { bool ok = false; juce::String message; juce::File wav, flac; spasix::MasterResult master; };
    ExportResult masterAndExport (int takeIndex, std::function<bool (float)> progress = {});

    // ------------------------------------------------ meters (read from the UI thread)
    float getInputPeak (int track) const    { return inputPeak[(size_t) track].load(); }
    float getTrackOutPeak (int track) const { return trackPeak[(size_t) track].load(); }
    float getTrackGr (int track) const      { return trackGr[(size_t) track].load(); }
    float getBleedReductionDb() const       { return bleedReduction.load(); }
    float getMasterPeakL() const            { return masterPeakL.load(); }
    float getMasterPeakR() const            { return masterPeakR.load(); }
    float getMasterLufs() const             { return masterLufs.load(); }
    double getSampleRate() const            { return sampleRate; }

    /** Recent input peaks for the scrolling live waveform (newest last). */
    void getInputHistory (int track, std::vector<float>& out) const;

private:
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                           int numSamples, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

    void prepareProcessors();
    void finishRecording();
    int  activeIndexFor (int physicalChannel) const;
    void writeClick (float* l, float* r, int n, long long startSample);
    void pushHistory (int track, float peak);

    juce::AudioDeviceManager deviceManager;
    juce::AudioFormatManager formats;
    juce::TimeSliceThread writerThread { "SpasiX disk writer" };

    mutable juce::CriticalSection lock;
    spasix::SessionSetup session;
    juce::String songName { "My Song" };
    double sampleRate = 48000.0;
    int blockSize = 512;
    std::vector<int> activeInputs;   // physical channel numbers, in callback order

    std::array<spasix::ChannelStrip, maxTracks> strips;
    std::array<spasix::ChannelSettings, maxTracks> settings;
    spasix::BleedCanceller bleed;
    spasix::MasteringChain master;
    spasix::MasterSettings masterSettings;
    spasix::MomentaryLoudness meterLufs;

    juce::AudioBuffer<float> scratch, mixBuffer;

    std::atomic<State> state { State::Stopped };
    std::atomic<bool> monitorOn { true }, monitorFx { true }, clickOn { false }, countInOn { true }, masterPreview { false };
    std::atomic<long long> position { 0 }, countInSamples { 0 };
    long long countInTotal = 0;
    long long clickPhaseSample = 0;

    // recording
    std::array<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>, maxTracks> writers;
    Take pendingTake;

    // playback
    std::array<juce::AudioBuffer<float>, maxTracks> loaded;
    long long loadedLength = 0;
    juce::Array<Take> takes;
    int selectedTake = -1;

    // sound check
    std::array<std::vector<float>, maxTracks> checkBuffers;
    std::atomic<long long> checkFill { 0 };
    long long checkTarget = 0;
    std::vector<spasix::TakeReport> checkResults;
    std::atomic<bool> soundCheckReady { false };

    // meters
    std::array<std::atomic<float>, maxTracks> inputPeak {}, trackPeak {}, trackGr {};
    std::atomic<float> masterPeakL { 0 }, masterPeakR { 0 }, masterLufs { -70 }, bleedReduction { 0 };
    static constexpr int historySize = 600;
    std::array<std::array<std::atomic<float>, historySize>, maxTracks> history {};
    std::array<std::atomic<int>, maxTracks> historyPos {};
    std::array<float, maxTracks> historyAccum {};
    int historyCounter = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
