#pragma once

#include <JuceHeader.h>
#include "RecordingLog.h"

#include "spasix/Analysis.h"
#include "spasix/BleedCanceller.h"
#include "Balancer.h"
#include "SystemCapture.h"

#include <map>
#include "spasix/ChannelStrip.h"
#include "spasix/Loudness.h"
#include "spasix/Mastering.h"
#include "spasix/Session.h"
#include "spasix/SongPolish.h"
#include "spasix/Instruments.h"
#include "spasix/Detect.h"
#include "spasix/Groups.h"
#include "spasix/Spectrum.h"

#include "OutputBridge.h"

#include <array>
#include <atomic>
#include <optional>

/** An extra audio layer of a take: AI backing vocals, AI band instruments or an imported beat. */
struct Stem
{
    juce::String name;
    juce::File file;
    juce::String group;      // "vocals", "band", "import"
    float gainDb = 0.0f, pan = 0.0f;
    bool mute = false, solo = false, isVocal = false;
    std::vector<spasix::ModuleSettings> rack;   // effects on a stereo stem (an imported song); empty = untouched
    juce::String rackName;
};

/** Audio handed to the engine to become stems. Mono when `right` is empty. */
struct StemAudio
{
    juce::String name;
    std::vector<float> left, right;
    float gainDb = 0.0f, pan = 0.0f;
    bool isVocal = false;
};

/** One edit on the timeline. Never changes the recorded files: it's applied when the take is played or exported.
    Times are in seconds on the timeline as it was when the edit was made (edits apply in order). */
/** Automation: a parameter that changes over the song - points in time, joined by straight lines. */
struct AutoPoint { double t = 0; float v = 0; };
enum class AutoParam { Volume, Pan, Room };   // volume: dB on top of the fader (-40 = silent); pan -1..1; room send 0..1
inline constexpr int numAutoParams = 3;
/** The value at time t (holds before the first and after the last point); def when there are no points. */
inline float automationAt (const std::vector<AutoPoint>& pts, double t, float def)
{
    if (pts.empty()) return def;
    if (t <= pts.front().t) return pts.front().v;
    if (t >= pts.back().t) return pts.back().v;
    auto it = std::upper_bound (pts.begin(), pts.end(), t, [] (double x, const AutoPoint& p) { return x < p.t; });
    const auto& b = *it; const auto& a = *(it - 1);
    const double f = (t - a.t) / juce::jmax (1.0e-9, b.t - a.t);
    return (float) (a.v + (b.v - a.v) * f);
}

struct TimelineEdit
{
    enum Type { Cut, Silence, KeepOnly, FadeIn, FadeOut, Move, Copy };
    Type type = Cut;
    double start = 0, end = 0;
    int track = -1;   // Silence / Move / Copy: one track (-1 = every track and part)
    double shift = 0; // Move / Copy: how far the part goes (seconds, + later, - earlier)
};

/** One recording pass: a folder holding one dry mono WAV per track. */
struct Take
{
    int number = 0;
    juce::File folder;
    juce::StringArray trackNames;
    juce::Array<juce::File> trackFiles;
    double lengthSec = 0;
    double bpm = 0;
    bool clickUsed = false;      // recorded to the click: bpm is exact and the first beat is at 0
    juce::Time recorded;
    juce::File backing;          // backing / karaoke track used for this take (may not exist)
    juce::File video;            // the video this take's sound came from (exports can put the new sound back in)
    float backingGainDb = -6.0f;
    juce::String mode;
    juce::Array<int> sources;
    std::vector<Stem> stems;
    std::vector<TimelineEdit> edits;   // cut / silence / keep / fades, applied on load and export
    juce::Array<int> colours;          // per track: your own colour (ARGB), 0 = the instrument's colour
    juce::Array<int> inputs;           // per track: the interface input it was recorded from (-1 = not known)
    juce::String title, session, artist;   // your name for the take, the session it was recorded in, who recorded it
    juce::StringArray notes;           // per track: your notes (how it's played, the idea) - shown in the Mix, sent to Claude
    juce::String songNotes;            // about the whole take / song
    bool chainApplied = false, bandDone = false, exported = false;

    std::vector<std::optional<spasix::TakeReport>> reports;   // per track, filled by the AI coach
};

/** Everything that touches audio: devices, monitoring, recording, playback, rendering. */
class AudioEngine : private juce::AudioIODeviceCallback,
                    public juce::ChangeBroadcaster
{
public:
    static constexpr int maxTracks = 32;   // per song: vocals, guitars, bass, drums, keys... (each REC adds up to 8 inputs)

    enum class State { Stopped, CountIn, Recording, Playing, SoundCheck, Calibrating };

    AudioEngine();
    ~AudioEngine() override;

    juce::AudioDeviceManager& getDeviceManager() { return deviceManager; }
    /** Recording log: collect what the audio thread reported (call often from the message thread). */
    void pollRecordingLog();
    /** After a take: "Recording check: 1 cut..." once (empty when the recording was clean). */
    juce::String consumeRecordingCheck() { auto c = recordingCheck; recordingCheck.clear(); return c; }
    /** Plays the click on its own (stopped only) so you can hear the tempo before recording. */
    /** "Find my tempo": listens to what you play (every input, mixed) while stopped, up to 60 s. */
    void setTempoListen (bool on)
    {
        if (on) { const juce::ScopedLock sl (lock); tempoAudio.assign ((size_t) (sampleRate * 60.0), 0.0f); tempoFill = 0; }
        tempoListen = on;
    }
    bool isTempoListening() const { return tempoListen.load(); }
    std::vector<float> getTempoAudio() const
    {
        const juce::ScopedLock sl (lock);
        return std::vector<float> (tempoAudio.begin(), tempoAudio.begin() + (long) juce::jmin ((size_t) tempoFill.load(), tempoAudio.size()));
    }
    std::atomic<bool> tempoListen { false };
    std::vector<float> tempoAudio;
    std::atomic<long long> tempoFill { 0 };
    void setClickPreview (bool on)   { if (on) clickPreviewPos = 0; clickPreview = on; }
    bool isClickPreview() const      { return clickPreview.load(); }
    /** After a take: "Sync: your new part was 23 ms late - lined up..." once (empty when nothing had to move). */
    juce::String consumeSyncNote() { auto c = syncNote; syncNote.clear(); return c; }
    /** Lines new recordings (parts) up with what was heard while recording them (tracks, a backing track or the click):
        rewrites them in place, keeps each as recorded in "Before sync", learns the delay. Returns what it did ("" = nothing). */
    juce::String lineUp (const juce::Array<juce::File>& parts, const juce::Array<juce::File>& heard, const juce::File& backing, double clickBpm, long long startSample);
    /** What the automatic sync learned about this computer's real recording delay (saved with the settings). */
    float getLearnedSyncMs() const       { return learnedSyncMs.load(); }
    void setLearnedSyncMs (float ms)     { learnedSyncMs = juce::jlimit (-60.0f, 250.0f, ms); }

    /** Picks the best available driver and device (Focusrite/Scarlett, ASIO first), 48 kHz, low latency. */
    juce::String autoSetup();
    juce::String getDeviceSummary() const;
    void restoreDeviceState (const juce::XmlElement* state);
    /** Lists every input device the computer has, across drivers, for diagnostics. */
    juce::StringArray getAllInputDevices();
    bool isFocusriteConnected();
    bool isUsingFocusrite() const;
    bool isOutputBridged() const { return bridge.isOpen(); }
    /** True when the input is a built-in mic and the output is speakers - monitoring would howl. */
    bool isFeedbackRisk() const;

    // ------------------------------------------------ headphones / outputs
    /** Output devices usable next to the interface's inputs (Windows Audio), e.g. Bluetooth headphones. */
    juce::StringArray getOutputDeviceNames();
    juce::String getOutputDeviceName() const;
    juce::String setOutputDevice (const juce::String& name);   // returns an error, empty when ok
    static bool isBluetoothName (const juce::String& name);
    /** Bluetooth headsets have a phone-call mode ("Hands-Free"): mono, telephone quality, choppy. Never for music. */
    static bool isHandsFreeName (const juce::String& name);
    /** Look for devices again right now (headphones switched on, Scarlett plugged in). */
    void rescanDevicesNow()                   { lastScanMs.clear(); }
    /** A Focusrite / Scarlett (or a USB interface Windows names generically). */
    static bool isFocusriteName (const juce::String& name);
    bool isBluetoothOutput() const { return isBluetoothName (getOutputDeviceName()); }

    /** Headphone delay test: plays clicks, the user taps along, we measure how late the headphones are. */
    void startLatencyTest (int clicks = 10, double intervalSec = 0.8);

    /** The recording-delay test (wired interfaces): plays short bursts and listens on every input (a mic held to the
        headphones, or the Scarlett's Loopback) - the real delay, measured, instead of what the driver claims. */
    void startDelayCheck();
    bool isDelayChecking() const           { return delayCheck.load() && state.load() == State::Calibrating; }
    /** The last delay test: > 0 = measured ms; -2 = nothing heard; -1 = not run. */
    float getDelayCheckResultMs() const    { return delayCheckResultMs.load(); }
    juce::String getDelayCheckInput() const { return delayCheckInput; }
    /** The measured delay for this exact driver / device / buffer; < 0 = not measured for it. */
    float getRoundTripMs() const           { return roundTripKey == deviceKey() ? roundTripMs.load() : -1.0f; }
    float getStoredRoundTripMs() const     { return roundTripMs.load(); }
    juce::String getRoundTripKey() const   { return roundTripKey; }
    void setRoundTripMs (float ms, const juce::String& key) { roundTripMs = ms; roundTripKey = key; }
    /** Which driver, devices, rate and buffer are in use: a measured delay only holds for this combination. */
    juce::String deviceKey() const;
    /** One interface's two ends ("Analogue 1 + 2 (Focusrite USB Audio)" / "Speakers (Focusrite USB Audio)"). */
    static bool sameHardware (const juce::String& a, const juce::String& b);
    /** Recording from one device while listening on another, opened as one pair: two clocks - cracks in the takes. */
    bool outputOnOtherClock() const;
    /** The Focusrite's own ASIO driver (exact delay, lowest latency - what Cubase uses), when it is installed and you
        listen through the interface. "" = now on ASIO; otherwise why not (nothing changes then). */
    juce::String switchToAsio();
    /** True when the interface runs on Windows Audio (not ASIO): its reported delay is often 50-200 ms short. */
    bool delayIsUncertain() const;
    void registerTap();
    int  getLatencyTestClicksPlayed() const;
    int  getLatencyTestTaps() const        { return (int) taps.size(); }
    float getMeasuredLatencyMs() const     { return measuredLatencyMs.load(); }   // < 0: not measured
    void setMeasuredLatencyMs (float ms)   { measuredLatencyMs = ms; }
    /** Result of the last tap test (< 0: none yet, -2: too few taps). Only becomes the delay when the user accepts it. */
    float getLatencyTestResultMs() const   { return testResultMs.load(); }
    juce::StringArray getInputChannelNames() const;

    /** All input devices the current driver can see (interface, laptop mic, headset mic...). */
    juce::StringArray getInputDeviceNames();
    juce::String getInputDeviceName() const { return deviceManager.getAudioDeviceSetup().inputDeviceName; }
    juce::String setInputDevice (const juce::String& name);
    static bool isHeadsetMicName (const juce::String& name);
    static juce::String describeInputDevice (const juce::String& name);
    /** A real audio interface / USB mic is recording (not the laptop's own mic, a headset or Bluetooth). */
    bool hasProInterface() const
    {
        if (juce::SystemStats::getEnvironmentVariable ("SPASIX_TEST_INTERFACE", {}) == "1") return true;   // UI tests without hardware
        const auto n = getInputDeviceName();
        if (n.isEmpty() || deviceManager.getCurrentAudioDevice() == nullptr) return false;
        const auto d = describeInputDevice (n);
        const auto l = n.toLowerCase();
        const bool builtIn = l.contains ("high definition audio") || l.contains ("smart sound") || l.contains ("sound mapper") || l.contains ("primary sound");
        return ! d.startsWith ("Laptop") && ! d.startsWith ("Headset") && ! builtIn;
    }

    // ------------------------------------------------ session
    /** keepTrackSettings: the effects on the song's tracks stay as they are (used when the inputs change for layering). */
    void setSession (const spasix::SessionSetup& s, bool keepTrackSettings = false);
    const spasix::SessionSetup& getSession() const { return session; }
    void setSongName (const juce::String& name);
    /** Colab: the song lives in a shared (Dropbox / Drive / OneDrive) folder; `person` names everything they record
        and keeps their own mix. leaveColab() goes back to your own song. */
    void setColab (const juce::File& sharedSongFolder, const juce::String& person);
    void leaveColab();
    bool isColab() const                      { return colabFolder != juce::File(); }
    juce::String getColabPerson() const       { return colabPerson; }
    juce::String getSongName() const { return songName; }
    juce::File getSongFolder() const;

    void setTrackSettings (int track, const spasix::ChannelSettings& s);
    spasix::ChannelSettings getTrackSettings (int track) const;
    void setMasterSettings (const spasix::MasterSettings& s);

    // ------------------------------------------------ backing / karaoke track
    juce::String loadBackingTrack (const juce::File& f);   // returns an error message, empty when ok
    void clearBackingTrack();
    bool hasBackingTrack() const        { return backingFile.existsAsFile(); }
    juce::String getBackingName() const { return backingFile.getFileNameWithoutExtension(); }
    void setBackingGainDb (float db)    { backingGain = juce::Decibels::decibelsToGain (db); session.backingGainDb = db; }
    float getBackingGainDb() const      { return session.backingGainDb; }
    spasix::MasterSettings getMasterSettings() const { return masterSettings; }
    float getMasterGlueDb() const    { return master.getGlueDb(); }
    float getMasterLimiterDb() const { return master.getLimiterDb(); }
    /** Level of the file playing in SpasiX's player (the reference song is matched to your master). */
    void setPreviewGainDb (float db) { previewGain = juce::Decibels::decibelsToGain (db); }

    void setMonitoring (bool on)        { monitorOn = on; }
    void setMonitorFx (bool on)         { monitorFx = on; }
    /** "Studio sound while recording": the sound you hear in the headphones for a live track (the recording stays dry). */
    void setMonitorSettings (int track, const spasix::ChannelSettings& s);
    void setClick (bool on)             { clickOn = on; }
    void setCountIn (bool on)           { countInOn = on; }
    /** Count-in length before REC: 1 or 2 bars. */
    void setCountInBars (int bars)      { countInBars = juce::jlimit (1, 2, bars); }
    int  getCountInBars() const         { return countInBars.load(); }
    /** The click: volume in dB and its sound (0 beep, 1 wood block, 2 hi-hat, 3 rim / side-stick). */
    void setClickVolumeDb (float db)    { clickGain = juce::Decibels::decibelsToGain (juce::jlimit (-40.0f, 6.0f, db)); }
    float getClickVolumeDb() const      { return juce::Decibels::gainToDecibels (clickGain.load()); }
    void setClickSound (int kind)       { clickSound = juce::jlimit (0, 3, kind); }
    int  getClickSound() const          { return clickSound.load(); }
    /** Layering: start the new part where the playhead is (punch in) instead of at the top of the song. */
    void setPunchFromPlayhead (bool on) { punchFromPlayhead = on; }
    bool isPunchFromPlayhead() const    { return punchFromPlayhead.load(); }
    void setMasterPreview (bool on)     { masterPreview = on; if (on) updatePreviewLoudness(); }
    /** Works out (in the background) the same loudness push the export applies, so the mastered preview is as loud as the file. */
    void updatePreviewLoudness();
    bool isMonitoring() const           { return monitorOn; }
    bool isMonitorFx() const            { return monitorFx; }
    bool isClickOn() const              { return clickOn; }
    bool isCountInOn() const            { return countInOn; }
    bool isMasterPreview() const        { return masterPreview; }

    // ------------------------------------------------ transport
    void setPositionSec (double sec);
    double getLengthSec() const               { return (double) loadedLength / sampleRate; }
    void setFxBypass (bool b);                // dry A/B listening
    bool isFxBypassed() const                 { return fxBypass.load(); }
    void setTrackSolo (int track, bool on)    { if (track >= 0 && track < maxTracks) trackSolo[(size_t) track] = on; }
    bool getTrackSolo (int track) const       { return track >= 0 && track < maxTracks && trackSolo[(size_t) track].load(); }

    // ------------------------------------------------ stems (selected take)
    juce::String addStems (int takeIndex, const std::vector<StemAudio>& stems, const juce::String& group);
    void removeStems (int takeIndex, const juce::String& group);

    /** Deletes one recorded track (its file) from a take; the take goes when its last track goes. */
    void deleteTrack (int takeIndex, int track);
    /** Deletes one stem (AI part / imported file) from a take. */
    void deleteStem (int takeIndex, int stem);
    /** After a take where only one input had sound: keep that track as `name` / `source`, drop the silent ones. */
    void keepOnlyTrack (int takeIndex, int track, spasix::SourceType source, const juce::String& name);
    /** The vocal and guitar tracks of a take came out the wrong way round: swap their names, kinds and chains
        (the audio stays) and record the right way from now on. Returns the vocal's input (0-based), or -1. */
    int swapVocalGuitar (int takeIndex);

    /** Set after a recording when some inputs were silent and others weren't (the UI asks what was plugged in). */
    struct InputCheck { bool pending = false; int take = -1; std::vector<int> silent, active, thin, quiet; };
    InputCheck takeInputCheck() { auto c = inputCheck; inputCheck = {}; return c; }
    /** Goes up by one every time a take is saved. */
    int getFinishedTakeCount() const { return finishedTakes; }

    /** What you hear: output volume (dB) with a safety limiter so speakers never get a harsh, clipped sound. */
    void setOutputVolumeDb (float db)   { outputGain = juce::Decibels::decibelsToGain (db); }
    float getOutputVolumeDb() const     { return juce::Decibels::gainToDecibels (outputGain.load()); }
    std::vector<Stem> getStems() const;
    void setStem (int stemIndex, const Stem& s);
    const juce::AudioBuffer<float>* getLoadedStem (int stemIndex) const;
    void saveTakeMeta (int takeIndex);
    /** Your own colour for a track of a take (0 = back to the instrument's colour). */
    void setTrackColour (int takeIndex, int track, juce::Colour c);
    void setTrackNotes (int takeIndex, int track, const juce::String& text);
    /** Moves a track's recording later by `samples` (the file as recorded is kept in 'Before sync'). */
    bool delayTrack (int takeIndex, int track, int samples);
    /** Your name for a take ("Final vocal", "Warm-up"...), shown next to its number. */
    void renameTake (int takeIndex, const juce::String& title);
    /** Who is recording and in which session: stamped on every new take, shown in the Library. */
    void setArtist (const juce::String& a);
    juce::String getArtist() const          { return artist; }
    void setSessionName (const juce::String& s) { sessionName = s.trim(); }
    juce::String getSessionName() const     { return sessionName; }
    /** The artist saved with a song (song.json), for the Library's song list. */
    static juce::String artistOf (const juce::File& songFolder);   // track -1: the notes of the whole take

    // ---- groups (buses) and the shared room: like a console, every track plays through its group
    /** The group a track of a take plays through (its own choice, or by its kind). */
    int groupOfTrack (int takeIndex, int track) const;
    spasix::GroupSettings getGroupSettings (int g) const;
    void setGroupSettings (int g, const spasix::GroupSettings& s);
    spasix::RoomSettings getRoomSettings() const;
    void setRoomSettings (const spasix::RoomSettings& s);
    float getGroupGainReduction (int g) const { return g >= 0 && g < spasix::numGroups ? groupGr[(size_t) g].load() : 0.0f; }
    float getGroupPeak (int g) const          { return g >= 0 && g < spasix::numGroups ? groupPeak[(size_t) g].load() : 0.0f; }
    /** AI: groups by kind, glue per group, the shared room on with the right amount for each track, group colours.
        Returns what it did, in plain words. */
    juce::String organiseSession (int takeIndex);
    /** Put a track in another group (-1 = by its kind). */
    void setTrackGroup (int track, int group);
    void refreshLiveGroups();
    /** Audio blocks the computer couldn't process in time since the last REC (0 = a clean recording). */
    int getDroppedBlocks() const { return droppedBlocks.load(); }
    int getRescuedBlocks() const { return rescuedBlocks.load(); }

    // ---- automation (per take: volume / pan / room of each track, changing over the song)
    using AutoLanes = std::array<std::array<std::vector<AutoPoint>, numAutoParams>, maxTracks>;
    std::vector<AutoPoint> getAutomation (int track, AutoParam p) const;
    /** Replaces a lane (sorted by time) and saves it with the take. */
    void setAutomation (int track, AutoParam p, std::vector<AutoPoint> pts);
    bool hasAutomation (int track, AutoParam p) const { return ! getAutomation (track, p).empty(); }
    void setAutomationOn (bool on) { automationOn = on; }
    bool isAutomationOn() const { return automationOn.load(); }

    // ---- analysers (Pro EQ / dynamics graphs / clash detection)
    /** Which track the live analyser listens to (-1 = none). */
    void setAnalyserTrack (int track) { analyserTrack = track; }
    int getAnalyserTrack() const { return analyserTrack.load(); }
    /** The last n samples of that track before (post = false) / after its effects. */
    void copyAnalyser (bool post, std::vector<float>& out, int n) const;
    /** A rack effect's meter on a track, in dB held down (band: multiband 0..2). */
    float getModuleMeterDb (int track, int module, int band = -1) const;
    /** The long-term spectrum of a recorded track (dry file, cached). */
    spasix::Spectrum trackSpectrum (int takeIndex, int track);
    /** All the other tracks of the take together (what a track has to fit around). */
    spasix::Spectrum othersSpectrum (int takeIndex, int track);

    // ---------------------------------------------------------- plugins (VST3: FabFilter, Ozone, Waves...)
    /** Every installed VST3 plugin SpasiX has found (scanned once, remembered). */
    juce::KnownPluginList& getKnownPlugins()              { return knownPlugins; }
    juce::AudioPluginFormatManager& getPluginFormats()    { return pluginFormats; }
    void saveKnownPlugins();
    /** Loads a plugin onto a track (track -1 = the master). Message thread. Returns an error message or "". */
    juce::String addPlugin (int track, const juce::PluginDescription& d);
    void removePlugin (int track, int index);
    void movePlugin (int track, int index, int delta);   // up / down in the chain
    int getNumPlugins (int track) const;
    juce::AudioPluginInstance* getPlugin (int track, int index) const;
    bool isPluginBypassed (int track, int index) const;
    void setPluginBypassed (int track, int index, bool bypassed);
    /** The side-by-side comparison: false = SpasiX's presets (plugins rest),
        true = the dry tracks through ONLY your plugins (SpasiX's effects rest on those tracks; Ozone replaces the SpasiX master). */
    void setPluginSound (bool on);
    bool isPluginSound() const { return pluginSound.load(); }
    juce::StringArray pluginsMissing;   // plugins a song uses that aren't installed on this computer
    /** A plugin is about to be deleted (its window must close first). */
    std::function<void (juce::AudioPluginInstance*)> onPluginRemoving;
    void renameTrack (int takeIndex, int track, const juce::String& name);
    void setTrackSource (int takeIndex, int track, spasix::SourceType src);   // what the instrument is (the AI picks its preset by it)
    void markTake (int takeIndex, bool chainApplied, bool bandDone, bool exported);

    // ------------------------------------------------ import / persistence
    /** Creates a take from audio files; roles: "Lead Vocal", "Guitar", "Instrument", "Backing / beat". */
    juce::String importAudioAsTake (const juce::Array<juce::File>& files, const juce::StringArray& roles, int preferNumber = 0);
    void saveMix();                  // Save: writes the song (mix.json) - like Cubase's Save
    void loadMix();                  // opens the song; picks up unsaved changes left by a crash
    void autosaveMix();              // every couple of seconds: a safety copy, the song isn't "saved" yet
    void discardUnsaved();           // "Don't save": back to the last saved state next time
    bool hasUnsavedChanges() const   { return unsavedChanges; }
    /** Compares the mix with the one last saved (opening songs and tabs never counts as a change). */
    bool refreshUnsaved();
    juce::String mixJson();
    bool consumeMixDirty()                    { return mixDirty.exchange (false); }
    bool isMixDirty() const                   { return mixDirty.load(); }

    // ---- karaoke over YouTube: record what the computer plays as a backing track next to your vocal
    void setCaptureComputer (bool on)         { captureComputer = on; }
    bool isCaptureComputer() const            { return captureComputer.load(); }
    bool isCapturingComputerNow() const       { return computerCapture.isCapturing(); }
    float getComputerLevel() const            { return computerCapture.getLevel(); }
    bool computerCaptureExcludesSpasiX() const { return computerCapture.excludesSpasiX(); }
    /** What happened with the computer's sound on the last take (shown once), empty if nothing to say. */
    juce::String takeCaptureNote()            { auto n = captureNote; captureNote.clear(); return n; }

    /** The last n samples a track's input heard (for the live placement coach). Any thread, approximate. */
    void copyRecentInput (int track, std::vector<float>& out, int n) const;

    // ---- listen to any file inside SpasiX (Pool: recordings, exports) - play / pause / seek
    juce::String previewFile (const juce::File& f);           // blocking load (call from a background thread)
    void playPreview (bool on);
    bool isPreviewPlaying() const             { return previewPlaying.load(); }
    double getPreviewPosSec() const           { return (double) previewPos.load() / sampleRate; }
    double getPreviewLengthSec() const        { return (double) previewLen.load() / sampleRate; }
    void seekPreview (double sec)             { previewPos = (long long) (juce::jlimit (0.0, getPreviewLengthSec(), sec) * sampleRate); }
    juce::String getPreviewName() const       { const juce::ScopedLock sl (lock); return previewName; }

    // ---- compare versions (Pool): up to 4 files, switch A / B / C / D at the same moment in the song
    static constexpr int compareSlots = 4;
    juce::String setCompareFile (int slot, const juce::File& f, const juce::String& name);   // error text, empty when ok
    void clearCompare (int slot);
    void setCompareActive (int slot)          { compareActive = juce::jlimit (0, compareSlots - 1, slot); }
    int  getCompareActive() const             { return compareActive.load(); }
    void playCompare (bool on);
    bool isComparePlaying() const             { return comparePlaying.load(); }
    double getComparePosSec() const           { return (double) comparePos.load() / sampleRate; }
    double getCompareLengthSec() const;
    void seekCompare (double sec)             { comparePos = (long long) (juce::jmax (0.0, sec) * sampleRate); }
    void setCompareLevelMatch (bool on)       { compareLevelMatch = on; }
    bool isCompareLevelMatch() const          { return compareLevelMatch.load(); }
    juce::String getCompareName (int slot) const { return slot >= 0 && slot < compareSlots ? compareNames[(size_t) slot] : juce::String(); }
    /** AI balance: vocal rider + the guitar dips a little while you sing (on by default, saved with the song). */
    void setBalanceOn (bool on)               { balanceOn = on; mixDirty = true; }
    bool isBalanceOn() const                  { return balanceOn.load(); }
    /** Clean the guitar out of the vocal mic (and the voice out of a mic'd guitar). Playback / export only - recordings stay as they are. */
    void setBleedCancel (bool on)             { { const juce::ScopedLock sl (lock); session.bleedCancel = on; bleed.reset(); bleed2.reset(); } mixDirty = true; sendChangeMessage(); }
    static spasix::ChannelSettings backingVocalSettings (float gainDb, float pan);

    // ---- SpasiX instruments: keys, bass, drums played on a MIDI keyboard, the computer keyboard or the screen
    /** A track whose input is this records the instrument you play in SpasiX instead of a Scarlett input. */
    static constexpr int instrumentInput = 1000;
    juce::MidiKeyboardState& getKeyboardState()       { return keyboardState; }
    void setInstrumentPatch (spasix::InstrumentPatch p) { pendingPatch = (int) p; }
    spasix::InstrumentPatch getInstrumentPatch() const { return (spasix::InstrumentPatch) currentPatch.load(); }
    void setInstrumentActive (bool on);
    bool isInstrumentActive() const                   { return instrumentOn.load(); }
    void setInstrumentVolumeDb (float db)             { instrumentGain = juce::Decibels::decibelsToGain (db); }
    float getInstrumentLevel() const                  { return instrumentLevel.load(); }
    /** Turns on every MIDI keyboard plugged in (call again after plugging one in). Returns their names. */
    juce::StringArray enableMidiInputs();

    /** Live timing while recording to the click: average distance of your last notes / strums from the beat grid
        (8th notes), in ms (negative = ahead / rushing, positive = behind / dragging). hits = notes heard so far. */
    float getTimingOffsetMs() const           { return timingAvgMs.load(); }
    int   getTimingHits() const               { return timingHits.load(); }

    bool startRecording();
    /** Layering: the next REC adds its tracks to the selected take (you hear that take while you play) instead of
        starting a new take - bass over the guitar, harmonies over the lead, drums over all of it. */
    void setLayerMode (bool on)               { layerMode = on; sendChangeMessage(); }
    bool isLayerMode() const                  { return layerMode.load(); }
    /** True while the REC running right now is adding parts to an existing take. */
    bool isLayering() const                   { return overdubTake >= 0; }
    /** How many tracks the selected take has (recorded parts, not AI parts / stems). */
    int getLoadedTrackCount() const           { return loadedTracks; }
    void startPlayback();
    void stop();
    /** Playback stops where it is; Play carries on from there. */
    void pause();
    State getState() const              { return state.load(); }
    double getPositionSec() const;
    double getCountInRemainingBeats() const;

    /** Records a few seconds from every track input and runs the analyser on it. */
    void startSoundCheck (double seconds = 6.0);
    std::vector<spasix::TakeReport> getSoundCheckResults() const;
    /** Listens to EVERY input of the interface (2, 4, 8, 18...) and names what is plugged into each one. */
    void startInputScan (double seconds = 8.0);
    bool isInputScanReady() const       { return scanReady.load(); }
    /** One entry per input: (input number, 0-based, as the interface counts them; what SpasiX heard there). */
    std::vector<std::pair<int, spasix::InputGuess>> getInputScan() const { const juce::ScopedLock sl (lock); return scanResults; }
    bool hasSoundCheckResults() const   { return soundCheckReady.load(); }

    // ------------------------------------------------ takes
    juce::Array<Take>& getTakes()       { return takes; }
    int  getSelectedTake() const        { return selectedTake; }
    bool selectTake (int index);        // loads it for playback

    // ---- editing the selected take (non-destructive: the recordings stay as they are)
    void addEdit (const TimelineEdit& e);
    bool canUndoEdit() const;
    bool canRedoEdit() const                  { return ! redoEdits.empty(); }
    void undoEdit();
    /** Deleting is never final: a take / track moves to the song's "Recently deleted"; undoDelete() puts the last one back. */
    void deleteTake (int takeIndex);
    bool undoDelete();
    bool canUndoDelete() const { return ! trash.empty(); }
    /** Ctrl+Z: undoes the last thing - a deletion or a timeline edit. */
    bool undoLast();
    juce::File trashFolder() const;
    void redoEdit();
    /** Applies a take's edits to one buffer (trackIndex -1 = an AI part / stem). */
    static void applyEdits (juce::AudioBuffer<float>& b, double fs, const std::vector<TimelineEdit>& edits, int trackIndex);
    /** Nothing loaded: an empty arrange, ready for a new recording. */
    void deselectTake();
    /** The Record tab shows what you recorded in this session; older takes live in the Pool. */
    bool isSessionTake (int index) const      { return index >= 0 && index < takes.size() && sessionTakes.contains (takes[index].number); }
    void addToSession (int index)             { if (index >= 0 && index < takes.size()) sessionTakes.addIfNotAlreadyThere (takes[index].number); sendChangeMessage(); }
    void removeFromSession (int index)        { if (index >= 0 && index < takes.size()) sessionTakes.removeFirstMatchingValue (takes[index].number); if (index == selectedTake) deselectTake(); sendChangeMessage(); }
    const juce::AudioBuffer<float>* getLoadedTrack (int track) const;
    void scanTakesOnDisk();

    /** Mixes the take through the track chains (+ bleed cancelling), offline. */
    /** raw: no effects, no AI balance, no bleed cleaning - the recording as it is (volumes / pan / mute kept).
        onlyTrack >= 0: just that recorded track (no AI parts, no backing). */
    juce::AudioBuffer<float> renderMix (int takeIndex, std::function<bool (float)> progress = {},
                                       const std::array<spasix::ChannelSettings, maxTracks>* trackSettings = nullptr,
                                       bool raw = false, int onlyTrack = -1, bool withPlugins = false);

    /** What to export and as what. */
    struct ExportOptions
    {
        enum class What { Master, Mix, Dry, TracksDry, TracksFx };
        What what = What::Master;
        bool wav = true, flac = false, mp3 = true;
        juce::String name;
    };
    struct ExportResult;
    /** Writes the chosen export into the song's Exports folder. progress returns false to cancel (it may block to pause). */
    ExportResult exportTake (int takeIndex, const ExportOptions& options, std::function<bool (float, const juce::String&)> progress);
    /** Clean up a take's recordings: clicks, short dropouts, background hiss. The untouched originals are kept
        in "Original recordings" next to them and can be put back any time. Returns a plain-words summary. */
    /** Fixes cuts and clicks; removeGuitarBleed also takes the guitar out of the vocal mic (cleaner but thinner - optional). */
    juce::String repairTake (int takeIndex, float strength, std::function<bool (float, const juce::String&)> progress, bool removeGuitarBleed = false);
    bool hasOriginalsBackup (int takeIndex) const;
    /** Reads a take's files from disk again (message thread) and selects it. */
    void reloadTake (int number);
    void restoreOriginals (int takeIndex);
    /** The dry recordings of a take, as recorded (the backed-up originals if the take was cleaned). */
    juce::Array<juce::File> dryOriginals (int takeIndex) const;
    /** The song's "Dry Original Recordings" folder: every recorded take exactly as recorded ("Take 3 - Lead Vocal.wav"),
        kept apart from the Exports so you always know which files are untouched. Filled automatically. */
    juce::File getDryFolder() const;
    void syncDryFolder();
    /** One zip for Claude to find out what happened: the take's tracks exactly as recorded (FLAC), the files as they were
        before the automatic sync, the recording + timing logs, and a report of the setup (driver, delays, tempo, lines).
        Lands in Exports / For Claude; returns the zip (or a non-existent file, with `info` saying why). */
    juce::File writeClaudePack (int takeIndex, juce::String& info);

    /** Same take, same sound, same choice already exported? (the Export button greys out) */
    bool alreadyExported (int takeIndex, const ExportOptions& options) const;
    juce::String exportKey (int takeIndex, const ExportOptions& options) const;

    // ---- versions: every sound you try on a take is kept (the recording itself never changes)
    struct Version { juce::File file; juce::String name; juce::Time saved; bool favourite = false; bool original = false; };
    std::vector<Version> getVersions (int takeIndex) const;            // "Original (dry)" first, then newest first
    juce::File saveVersion (int takeIndex, const juce::String& name, bool autoName = false);   // the current sound of every track
    bool loadVersion (int takeIndex, const Version& v);                  // puts that sound back on the tracks
    void renameVersion (const Version& v, const juce::String& name);
    void setVersionFavourite (const Version& v, bool fav);
    juce::String describeCurrentSound() const;                           // "Soul Ballad Vocal + Warm Acoustic Body"
    std::array<spasix::ChannelSettings, maxTracks> settingsOfVersion (const Version& v) const;

    /** Renders, masters and writes WAV + FLAC files into <song>/Exports. */
    struct ExportResult { bool ok = false; juce::String message; juce::File wav, flac; spasix::MasterResult master; juce::Array<juce::File> files; bool mastered = false; };
    ExportResult masterAndExport (int takeIndex, std::function<bool (float)> progress = {}, const juce::String& fileName = {});
    /** Masters any stereo file (e.g. a finished mix from another studio). */
    ExportResult masterExternalFile (const juce::File& file, std::function<bool (float)> progress = {});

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

   #if SPASIX_ENGINE_TEST
    /** Headless engine tests: no sound card, the test feeds the callback itself. */
    void testPrepare (double fs, int block, int inputs)
    {
        const juce::ScopedLock sl (lock);
        sampleRate = fs; blockSize = block;
        activeInputs.clear();
        for (int i = 0; i < inputs; ++i) activeInputs.push_back (i);
        prepareProcessors();
    }
    void testProcess (const float* const* in, int numIn, float* const* out, int numOut, int n)
    {
        audioDeviceIOCallbackWithContext (in, numIn, out, numOut, n, {});
    }
   #endif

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
    OutputBridge bridge;   // second output device (e.g. Bluetooth headphones) with its own clock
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
    std::array<spasix::ChannelStrip, maxTracks> monitorStrips;   // headphone sound while recording (never recorded)

    // plugins: after each track's own SpasiX effects, and after the master
    struct PluginSlot { std::unique_ptr<juce::AudioPluginInstance> instance; std::atomic<bool> bypass { false }; };
    juce::AudioPluginFormatManager pluginFormats;
    juce::KnownPluginList knownPlugins;
    std::array<std::vector<std::unique_ptr<PluginSlot>>, maxTracks> trackPlugins;
    std::vector<std::unique_ptr<PluginSlot>> masterPlugins;
    juce::AudioBuffer<float> pluginTmp;
    juce::MidiBuffer pluginMidi;
    std::atomic<bool> pluginsOffline { false };
    std::atomic<bool> pluginSound { false };
    void applyStripBypass();   // FX bypass, or a track whose plugins play instead of SpasiX    // an export is using the plugins: the live sound skips them
    juce::CriticalSection pluginLock;              // export <-> adding / removing a plugin
    std::vector<std::unique_ptr<PluginSlot>>* pluginChain (int track);
    const std::vector<std::unique_ptr<PluginSlot>>* pluginChain (int track) const;
    void runPlugins (std::vector<std::unique_ptr<PluginSlot>>& chain, float* l, float* r, int n, juce::MidiBuffer& midi, juce::AudioBuffer<float>& work);
    void preparePlugins (double fs, int block);
    void preparePluginsLive();
    juce::File pluginListFile() const;
    juce::var pluginsToVar();
    void pluginsFromVar (const juce::var& v);
    /** Runs the master plugins over a finished stereo master (exports). */
    void masterPluginsOffline (std::vector<float>& l, std::vector<float>& r, double fs);
    spasix::BleedCanceller bleed, bleed2;   // guitar out of the vocal mic; voice out of a mic'd guitar
    bool liveGuitarMic = false;
    spasix::MasteringChain master;
    spasix::Limiter safety;
    std::atomic<float> outputGain { 0.5f };   // -6 dB: comfortable on laptop speakers
    InputCheck inputCheck;
    int finishedTakes = 0;
    juce::Array<int> sessionTakes;
    std::vector<TimelineEdit> redoEdits;
    std::vector<AutoLanes> autoUndo, autoRedo;   // the automation before each edit (a cut moves the points with the music)
    void moveAutomationFor (const TimelineEdit& e);
    void saveEdits (const Take& t);
    /** Scanning devices can block for seconds while Windows is busy (Bluetooth headphones sleeping / waking):
        never more than once every few seconds per device type. */
    void scanDevices (juce::AudioIODeviceType* type, double minGapMs = 3000.0);
    std::map<juce::AudioIODeviceType*, double> lastScanMs;
    SystemCapture computerCapture;
    std::atomic<bool> captureComputer { false };
    std::atomic<double> recordStartWallMs { 0.0 };
    juce::File captureRaw;
    juce::String captureNote;
    void finishComputerCapture (int takeIndex);
    std::atomic<bool> balanceOn { true };
    std::array<int, maxTracks> liveRoles {};
    Balancer balancer;
    std::array<int, maxTracks> rolesFor (const Take& t) const;
    std::array<int, maxTracks> groupsFor (const Take& t, const std::array<spasix::ChannelSettings, maxTracks>& cs) const;
    std::array<spasix::GroupBus, spasix::numGroups> groupBus;
    std::array<spasix::GroupSettings, spasix::numGroups> groupSettings {};
    spasix::RoomSettings roomSettings;
    spasix::SharedRoom sharedRoom;
    juce::AudioBuffer<float> groupBuf;                 // 2 channels per group
    std::array<int, maxTracks> liveGroups {};
    AutoLanes autoLanes;                 // the selected take's automation
    std::atomic<bool> automationOn { true };
    AutoLanes loadAutomation (const Take& t) const;
    void saveAutomation();
    void applyAutomation (std::array<spasix::ChannelStrip, maxTracks>& strips, const AutoLanes& lanes, int numTracks, double timeSec);
    std::atomic<int> analyserTrack { -1 };
    // a busy moment (the lock held by the message thread) must never cut a recording: the inputs are kept and written next block
    juce::AudioBuffer<float> missedInput;   // raw device inputs [channel][sample]
    int missedLen = 0, missedChannels = 0;
    std::atomic<int> droppedBlocks { 0 }, rescuedBlocks { 0 };
    void writeMissedInput();
    static constexpr int analyserSize = 8192;
    std::vector<float> anaPre = std::vector<float> ((size_t) analyserSize, 0.0f), anaPost = std::vector<float> ((size_t) analyserSize, 0.0f);
    std::atomic<int> anaPos { 0 };
    void writeAnalyser (const float* pre, const float* postL, const float* postR, int n) noexcept;
    juce::CriticalSection spectrumLock;
    std::map<juce::String, spasix::Spectrum> spectrumCache;
    std::array<std::atomic<float>, spasix::numGroups> groupGr {}, groupPeak {};
    bool unsavedChanges = false;
    juce::String savedMix;   // the mix as last saved / opened
    void writeMix (const juce::File& f);
    spasix::MasterSettings masterSettings;
    spasix::MomentaryLoudness meterLufs;

    // instruments
    spasix::InstrumentSynth synth;
    juce::MidiKeyboardState keyboardState;
    juce::MidiMessageCollector midiCollector;
    juce::MidiBuffer midiBlock;
    juce::AudioBuffer<float> instBuf;
    std::atomic<int> pendingPatch { -1 }, currentPatch { 0 };
    std::atomic<bool> instrumentOn { false };
    std::atomic<float> instrumentGain { 1.0f }, instrumentLevel { 0.0f };
    void renderInstrument (int numSamples);

    juce::AudioBuffer<float> scratch, mixBuffer, inputBuf;   // scratch: what goes through the strips; inputBuf: the live inputs
    std::atomic<bool> layerMode { false };
    int overdubTake = -1, overdubBase = 0;   // layering: the take and its first new track
    int loadedTracks = 0;

    std::atomic<State> state { State::Stopped };
    std::atomic<bool> monitorOn { false }, monitorFx { false }, clickOn { false }, countInOn { true }, masterPreview { false };
    std::atomic<long long> position { 0 }, countInSamples { 0 };
    long long countInTotal = 0;
    long long recordSkip = 0;                       // round-trip latency compensation
    long long recordStart = 0;                      // layering from the playhead: the new part starts here on the timeline
    std::atomic<int> countInBars { 1 }, clickSound { 1 };
    std::atomic<float> clickGain { 1.0f };
    std::atomic<bool> punchFromPlayhead { false };
    // live timing: one onset detector per input
    std::array<float, maxTracks> onsetFast {}, onsetSlow {};
    std::array<long long, maxTracks> lastOnset {};
    std::atomic<float> timingAvgMs { 0.0f };
    std::atomic<int> timingHits { 0 };
    void detectTiming (int numTracks, int numSamples, long long pos);
    juce::Random clickNoise;
    std::atomic<float> measuredLatencyMs { -1.0f }, testResultMs { -1.0f };
    std::atomic<bool> delayCheck { false };
    juce::String timingInfo, lastSyncInfo;
    juce::String artist, sessionName;   // for each take's 'Timing log.txt'
    std::atomic<float> delayCheckResultMs { -1.0f }, roundTripMs { -1.0f };
    juce::String roundTripKey, delayCheckInput;
    std::vector<float> delaySignal;
    std::vector<std::vector<float>> delayHeard;
    void finishDelayCheck();
    std::atomic<double> lastCallbackMs { 0.0 };
    long long testInterval = 0, testStart = 0;
    int testClicks = 0;
    std::vector<long long> taps;
    void finishLatencyTest();
    std::atomic<long long> recordedSamples { 0 };
    long long clickPhaseSample = 0;

    // recording
    std::array<std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter>, maxTracks> writers;
    struct Deleted { juce::File from, to; int takeNumber = 0, track = 0, source = 0; juce::String name; bool wholeTake = false; double atMs = 0; };
    std::vector<Deleted> trash;
    double lastEditMs = 0;
    std::atomic<bool> clickPreview { false };
    long long clickPreviewPos = 0;
    juce::String syncNote;
    std::atomic<float> learnedSyncMs { 0.0f };
    juce::File colabFolder;
    juce::String colabPerson, soloSongName;
    juce::String mixFileName (bool autosave) const;
    RecordingLog recLog;
    juce::String recordingCheck;
    std::array<long long, maxTracks> lastClipPos {};
    Take pendingTake;

    // backing track (stereo, resampled to the device rate)
    juce::AudioBuffer<float> backing;
    juce::File backingFile;
    std::atomic<float> backingGain { 0.5f };
    void addBacking (float* l, float* r, int n, long long pos);
    juce::AudioBuffer<float> loadResampled (const juce::File& f, double targetRate);

    struct LoadedStem
    {
        juce::AudioBuffer<float> buffer;          // mono for vocals, stereo for instruments
        std::unique_ptr<spasix::ChannelStrip> strip;
        spasix::FxChain chain;                    // stereo stems: the song polish inserts
        bool hasChain = false;
        Stem info;
    };
    std::vector<std::unique_ptr<LoadedStem>> loadedStems;
    std::atomic<bool> fxBypass { false }, mixDirty { false };
    std::array<std::atomic<bool>, maxTracks> trackSolo {};
    void loadStemsForTake (const Take& t);
    std::vector<float> stemTmpL, stemTmpR;
    void writeTakeMeta (const Take& t);
    ExportResult writeMaster (std::vector<float>& l, std::vector<float>& r, double fs, const juce::String& baseName, std::function<bool (float)> progress);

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
    bool scanning = false;
    std::vector<std::vector<float>> scanBuffers;
    std::vector<std::pair<int, spasix::InputGuess>> scanResults;
    std::atomic<bool> scanReady { false };
    std::atomic<bool> soundCheckReady { false };

    // meters
    std::array<std::atomic<float>, maxTracks> inputPeak {}, trackPeak {}, trackGr {};
    std::atomic<float> masterPeakL { 0 }, masterPeakR { 0 }, masterLufs { -70 }, bleedReduction { 0 };
    static constexpr int historySize = 600;
    std::array<std::array<std::atomic<float>, historySize>, maxTracks> history {};
    std::array<std::atomic<int>, maxTracks> historyPos {};
    std::array<float, maxTracks> historyAccum {};
    int historyCounter = 0;

    std::array<juce::AudioBuffer<float>, compareSlots> compareBuf;
    std::array<juce::String, compareSlots> compareNames;
    std::array<float, compareSlots> compareGain { 1, 1, 1, 1 };
    std::atomic<int> compareActive { 0 };
    std::atomic<long long> comparePos { 0 };
    std::atomic<bool> comparePlaying { false }, compareLevelMatch { true };

    static constexpr int ringTracks = 2;
    std::array<std::vector<float>, ringTracks> liveRing;
    std::atomic<int> ringPos { 0 };

    juce::AudioBuffer<float> previewBuf;
    juce::String previewName;
    std::atomic<long long> previewPos { 0 }, previewLen { 0 };
    std::atomic<bool> previewPlaying { false };
    std::atomic<float> previewGain { 1.0f };

    std::atomic<int> previewGen { 0 };
    juce::ThreadPool previewPool { 1 };   // last member: its jobs stop before anything else goes away

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
