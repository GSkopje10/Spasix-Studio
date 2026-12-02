#pragma once

#include <optional>
#include "InstrumentPanel.h"

#include "TrackMixer.h"
#include "MasterTools.h"
#include "BusyOverlay.h"
#include "PlacementCoach.h"

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "Timeline.h"
#include "PresetLibrary.h"

#include "spasix/Music.h"

// ======================================================================= Setup

class ModeCard : public juce::Component, private juce::Timer
{
public:
    ModeCard (spasix::RecordingMode m);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override       { if (! available) { if (onBlocked) onBlocked(); } else if (onClick) onClick(); }
    void mouseEnter (const juce::MouseEvent&) override    { hover = true; }
    void mouseExit (const juce::MouseEvent&) override     { hover = false; }
    void setSelected (bool s)                             { selected = s; }
    /** Greyed out when the audio interface it needs isn't connected. */
    void setAvailable (bool a)                            { if (a != available) { available = a; repaint(); } }

    std::function<void()> onClick, onBlocked;
    spasix::RecordingMode mode;

private:
    void timerCallback() override;
    bool selected = false, hover = false, available = true;
    float glow = 0, phase = 0;
};

/** Click-and-tap test that measures how late the headphones are (Bluetooth!). */
class LatencyTest : public juce::Component, private juce::Timer
{
public:
    explicit LatencyTest (AudioEngine& e);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    static void launch (AudioEngine& e);

private:
    void timerCallback() override;
    void setCandidate (float ms);
    AudioEngine& engine;
    juce::TextButton start { "Start test" }, tap { "TAP" }, accept { "Use this delay" }, typical { "Typical Bluetooth (220 ms)" }, wired { "Wired (0 ms)" };
    juce::Slider delay { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    float flash = 0, seenResult = -1.0f;
};

/** The recording-delay test for wired interfaces: 6 short hisses out, every input listening - the real delay, measured. */
class DelayCheck : public juce::Component, private juce::Timer
{
public:
    explicit DelayCheck (AudioEngine& e);
    void paint (juce::Graphics&) override;
    void resized() override;
    static void launch (AudioEngine& e);
    /** Before recording over tracks on a driver whose delay isn't known: offers the test once. True = it asked
        (don't record yet; pressing REC again records). */
    static bool askFirst (AudioEngine& e);

private:
    void timerCallback() override;
    AudioEngine& engine;
    juce::TextButton start { "Start (5 seconds)" }, done { "Done" };
    float seenResult = -1.0f;
    bool ran = false;
};

class SetupPage : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit SetupPage (AudioEngine&);
    ~SetupPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void selectMode (spasix::RecordingMode m);
    void syncFromEngine();
    void refreshDevices();
    void rebuildRows();
    void applyRouting();
    void addInstrument();
    void removeTrack (int index);
    void showSoundCheckResults();
    juce::String tipsFor (spasix::RecordingMode m) const;

    struct Row
    {
        juce::Label name;
        juce::ComboBox input, source;
        juce::TextButton remove { "x" };
        std::unique_ptr<LevelMeter> meter;
    };

    AudioEngine& engine;
    juce::OwnedArray<ModeCard> cards;
    juce::TextButton autoButton { "Auto Setup" }, advancedButton { "Advanced" }, latencyButton { "Headphone delay test" },
                     refreshButton { "Refresh devices" };
    juce::Label inputLabel { {}, "RECORD FROM" }, outputLabel { {}, "LISTEN ON" }, inputInfo, outputInfo, deviceStatus;
    juce::ComboBox inputDevice, outputDevice;
    juce::OwnedArray<Row> rows;
    juce::ToggleButton bleedToggle { "Experimental: remove the guitar from the vocal mic (can make the sound thin or swishy)" };
    juce::TextButton swapButton { "Swap: vocal <-> guitar input" }, detectButton { "Find my vocal input" };
    juce::TextButton scanButton { "Detect my instruments (every input)" };
    bool scanWaiting = false;
    void showScanResults();
    PlacementCoach coach { engine };
    bool detecting = false;
    void swapInputs();
    juce::TextButton addButton { "+ Add track" }, soundCheckButton { "Sound Check (6 s)" };
    juce::TextEditor checkResults, tips;
    juce::Rectangle<int> devicePanel, routingPanel, tipsPanel;

    // the Scarlett status panel
    enum class Scarlett { InUse, FoundNotUsed, NotFound };
    void updateScarlett (bool rescan);
    Scarlett scarlett = Scarlett::NotFound;
    juce::StringArray seenInputs;
    juce::TextButton useScarlett { "Use my Scarlett" }, searchAgain { "Search again" }, getDriver { "Get the Focusrite driver" };
    // which mic you use (a mic can't tell the interface its name): its setup, step by step
    juce::ComboBox micModel;
    juce::Label micLabel { {}, "MY VOCAL MIC" };
    void showMicGuide (bool popup);
    // no audio interface: say so, offer to look again or record with the laptop mic anyway
    juce::Label noInterfaceText;
    juce::TextButton findInterface { "Find my interface" }, laptopAnyway { "Record with the laptop mic anyway (one track)" };
    bool proShown = true;
    void showInterfaceState();
    int shownSignature = -1;
    juce::String lastDeviceKey;
};

// ======================================================================= Record

class RecordButton : public juce::Button, private juce::Timer
{
public:
    explicit RecordButton (AudioEngine& e);
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    void timerCallback() override { phase += 0.05f; repaint(); }
    AudioEngine& engine;
    float phase = 0;
};

class TrackLane : public juce::Component, private juce::Timer
{
public:
    TrackLane (AudioEngine& e, int track);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override { repaint(); }
    AudioEngine& engine;
    int track;
    LevelMeter meter;
    std::vector<float> hist;
};

class RecordPage : public juce::Component, private juce::ChangeListener, private juce::ListBoxModel, private juce::Timer
{
public:
    explicit RecordPage (AudioEngine&);
    ~RecordPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    int  getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void rebuildLanes();
    void pushTempo();

    AudioEngine& engine;
    juce::Label songLabel { {}, "SONG" };
    juce::TextEditor songName, artistName, sessionField;   // the song, who records it, which session
    Knob bpm { "Tempo", 40, 220, 90, " bpm", 1 };
    juce::ToggleButton clickToggle { "Click (metronome)" }, countInToggle { "Count-in before REC" }, monitorToggle { "Hear myself" }, monitorFxToggle { "Studio sound in my headphones" },
                       autoPresetToggle { "AI produces every take by itself" },
                       captureToggle { "Also record YouTube / the computer's sound (karaoke)" };
    RecordButton recButton;
    juce::TextButton playButton { "Play" }, stopButton { "Stop" };
    juce::Label timeLabel, stateLabel, timingLabel;
    Timeline timeline { engine };
    juce::TextButton importButton { "Import audio / video..." }, deleteButton { "Remove current recording" }, newRecording { "+ New recording" }, swapTake { "Swap vocal <-> guitar on this take" };
    juce::TextButton layerButton { "+ Add a part to this take" };
    // hands-free: REC once, play, walk away - SpasiX stops after the song and the AI Producer finishes it
    juce::ToggleButton handsFreeToggle { "Hands-free: stops by itself, AI finishes" };
    juce::TextButton produceButton { "AI PRODUCER - finish this take" };
    juce::TextButton vocalStepButton { "STEP 2:  RECORD YOUR VOCAL over this guitar" };
    bool guitarFirstVocal = false;   // the vocal of a 'guitar first' take is being recorded
    bool handsFreeHeard = false, handsFreeDone = false;
    double handsFreeQuietSince = 0;
    // click & tempo
    juce::TextButton tapButton { "Tap tempo" }, resetTempo { "Reset" };
    juce::TextButton findTempo { "Find my tempo" };
    void openTempoFinder();
        juce::TextButton clickListen { juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 Listen to the click")) };
    juce::ComboBox signatureBox, countInBars, clickSound;
    juce::Slider clickVolume;
    juce::Label clickLabel { {}, "CLICK & TEMPO" };
    juce::ToggleButton punchToggle { "Start the new part where the playhead is (punch in)" };
    std::vector<double> taps;
    std::optional<spasix::SessionSetup> sessionBeforeLayer;
    void beginLayerTracks (const std::vector<spasix::TrackSetup>& tracks, const juce::String& what);
public:
    void paintOverChildren (juce::Graphics&) override;
private:
public:
    /** 'Guitar first, then vocal': the selected take has its guitar and waits for the vocal. */
    bool guitarFirstWaitingForVocal() const;
    /** The vocal of a 'guitar first' take was just recorded: back to the guitar session, true once. */
    bool finishGuitarFirstVocal();
private:
    void startLayering();
    void stopLayering();
    void beginLayer (spasix::SourceType kind, int input, const juce::String& name, juce::uint32 colour = 0);
    void recordInstrument (spasix::InstrumentPatch patch);
    InstrumentPanel instruments { engine };
    juce::TextButton instrumentsButton { "Play an instrument (keys, bass, drums)" };
public:
    void importAudio();
    /** Sing over a song: pick the instrumental (audio or video), hear it with your own voice, record. */
    void chooseBackingTrack (bool singOver);
    /** Karaoke straight over YouTube: SpasiX records what the computer plays next to your vocal. */
    void singOverYouTube();
    std::vector<int> recordedTakes() const;
    void visibilityChanged() override;
    void checkInputs();
    std::function<void (const juce::File& wholeSong)> onImported;   // after a successful import; the file when it was one finished song
    std::function<void()> onProduce;                                // the AI Producer on the selected take
    std::function<void()> onGoToSetup;                              // "Find my interface"
private:
    void addTrack();                                                // the "+ Add track" lane
    juce::Label noInterfaceNote;
    juce::TextButton findInterfaceButton { "Find my interface" };
    bool proInterface = true;
    std::unique_ptr<juce::Timer> scanWatcher;
    void followInterface();
    void applyStudioMonitor();   // your Style's sound on each live input, in the headphones only   // no interface: one laptop track; interface back: your own tracks again
public:
    /** True once after a hands-free take stopped by itself (the main window then runs the AI Producer). */
    bool takeHandsFreeDone()                                        { const bool d = handsFreeDone; handsFreeDone = false; return d; }
private:
    void deleteTake();
    juce::ListBox takeList;
    juce::TextButton loadBacking { "Load backing track..." }, clearBacking { "Remove" };
    juce::Label backingLabel;
    juce::Slider backingVolume;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> controlPanel, lanePanel, takePanel, transportArea;
};

// ======================================================================= AI Coach

class TrackReportView : public juce::Component
{
public:
    TrackReportView (AudioEngine& e, int take, int track);
    void paint (juce::Graphics&) override;
    void resized() override;
    void setScoreAnimation (float a) { scoreAnim = a; repaint(); }

private:
    void apply (const spasix::ChannelSettings& s, const juce::String& title, const std::vector<std::string>& changes);
    void findBestChain();
    void refreshButtons();
    const spasix::TakeReport* report() const;

    AudioEngine& engine;
    int take, track;
    juce::TextButton applyButton { "Apply AI Chain" }, bestButton { "Find the best chain for my voice" },
                     beforeButton { "Hear before" }, afterButton { "Hear after" };
    std::array<juce::TextButton, 3> useButtons;
    std::vector<spasix::ChainMatch> matches;
    bool ranking = false;
    juce::TextEditor issuesText;
    juce::String appliedText;
    juce::AudioBuffer<float> wave;
    float scoreAnim = 1.0f;
};

class CoachPage : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit CoachPage (AudioEngine&);
    void analyseNow() { analyse(); }
    ~CoachPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void analyse();
    void rebuildViews();

    AudioEngine& engine;
    juce::TextButton analyseButton { "Analyse selected take" };
    juce::Label takeLabel, hint;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<TrackReportView> views;
    bool busy = false;
    float scan = 0, anim = 1;
    int shownTake = -2;
};

// ======================================================================= AI Band

/** The AI's backing vocal plan, one row per song section: click a section name to correct its type,
    click a part to switch it on / off. */
class SectionPlanView : public juce::Component
{
public:
    void set (const spasix::SongAnalysis* s, spasix::BackingVocalPlan* p) { song = s; plan = p; repaint(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    std::function<void()> onPlanChanged, onSectionsChanged;
    static constexpr int rowH = 34;

private:
    const spasix::SongAnalysis* song = nullptr;
    spasix::BackingVocalPlan* plan = nullptr;
    juce::Rectangle<float> chip (int row, int part) const;
};

class BandPage : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit BandPage (AudioEngine&);
    ~BandPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void analyse (double tempoHint = 0, std::function<void()> then = {});
    void selectStyle (spasix::ProductionStyle s);
    void suggestPlan();
    void createVocals();
    void createBand();
    void setBusy (const juce::String& what);
    std::vector<std::vector<float>> readTracks (const Take& t, double& fs, int& n) const;
    int leadTrack (const Take& t) const;
    static constexpr int songLead = -2;   // the lead is inside a finished stereo song

    AudioEngine& engine;
    spasix::SongAnalysis song;
    spasix::BackingVocalPlan plan;
    spasix::ProductionStyle productionStyle = spasix::ProductionStyle::Pop;
    int analysedTake = -1;
    bool busy = false;
    float spin = 0;
    juce::String busyText;
    unsigned variation = 1;
    std::vector<double> taps;

    juce::OwnedArray<juce::TextButton> styleButtons;
    juce::Label styleInfo;
    juce::TextButton analyseButton { "Analyse song" }, halfButton { "Tempo / 2" }, doubleButton { "Tempo x 2" }, tapButton { "Tap tempo" };
    juce::TextButton vocalsButton { "Sing my backing vocals" }, suggestButton { "AI suggestion" };
    juce::TextButton bandButton { "Create my band" }, variationButton { "New variation" };
    juce::TextButton skipButton { "Skip - keep it just me" }, playButton { "Play" }, stopButton { "Stop" };
    SectionPlanView planView;
    juce::Viewport planScroll;
    juce::ToggleButton drums { "Drums" }, bass { "Bass" }, keys { "Keys" }, pad { "Pad" };
    juce::Slider energy;
    juce::Label energyLabel { {}, "ENERGY" }, status, planHint;
    juce::Rectangle<int> styleRow, songPanel, vocalPanel, bandPanel;
};

// ======================================================================= Mix

class StripPanel : public juce::Component, private juce::Timer
{
public:
    StripPanel (AudioEngine& e, int track);
    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshFromEngine();

private:
    void timerCallback() override { repaint (meterArea); }
    void push();

    AudioEngine& engine;
    int track;
    juce::ComboBox preset, amp, reverbStyle, delayTime;
    juce::ToggleButton gateToggle { "Gate" }, deEssToggle { "De-ess" }, compToggle { "Comp" };
    juce::TextButton aiButton { "AI Chain" };
    Knob input { "Input", -12, 24, 0, " dB", 0.5 }, lowCut { "Low Cut", 20, 300, 80, " Hz", 1 },
         low { "Low", -6, 6, 0, " dB" }, mud { "Mud", -8, 4, 0, " dB" }, presence { "Presence", -6, 8, 0, " dB" },
         air { "Air", -6, 10, 0, " dB" }, comp { "Compress", 0, 100, 50, " %", 1 }, deEss { "De-ess", 0, 12, 6, " dB", 0.5 },
         warmth { "Warmth", 0, 100, 0, " %", 1 }, drive { "Drive", 0, 100, 40, " %", 1 }, body { "Body", 0, 100, 0, " %", 1 },
         delay { "Delay", 0, 50, 0, " %", 1 }, reverb { "Reverb", 0, 60, 0, " %", 1 }, pan { "Pan", -100, 100, 0, "", 1 },
         volume { "Volume", -24, 6, 0, " dB", 0.5 };
    LevelMeter outMeter;
    juce::Rectangle<int> meterArea;
    bool loading = false;
    juce::String rackInfo;
    std::vector<PresetLibrary::Entry> entries;
public:
    void reloadPresets();
};

/** Volume / pan / mute for an AI or imported stem. */
class StemStrip : public juce::Component
{
public:
    StemStrip (AudioEngine& e, int stemIndex);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void push();
    AudioEngine& engine;
    int index;
    Knob volume { "Volume", -30, 6, 0, " dB", 0.5 }, pan { "Pan", -100, 100, 0, "", 1 };
    juce::ToggleButton mute { "Mute" };
};

class MixPage : public juce::Component, private juce::ChangeListener
{
public:
    explicit MixPage (AudioEngine&);
    ~MixPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override { for (auto* s : strips) s->refreshFromEngine(); }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void rebuild();

    AudioEngine& engine;
    juce::Viewport viewport;
    juce::Component content;
    juce::OwnedArray<StripPanel> strips;
    juce::OwnedArray<StemStrip> stemStrips;
    juce::TextButton importPresets { "Import Cubase presets..." };
    juce::Label presetInfo;
    std::unique_ptr<juce::FileChooser> chooser;
    int builtFor = -1;
};

// ======================================================================= Master

class LoudnessView : public juce::Component, private juce::Timer
{
public:
    explicit LoudnessView (AudioEngine& e) : engine (e) { startTimerHz (30); }
    void paint (juce::Graphics&) override;
    void setTarget (float t) { target = t; }

private:
    void timerCallback() override;
    AudioEngine& engine;
    float target = -14.0f, shown = -70.0f;
    std::vector<float> trail;
};

class MasterPage : public juce::Component, private juce::Timer
{
public:
    explicit MasterPage (AudioEngine&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void masterOutsideFile();
    void songLoaded (const juce::File& file);

private:
    void push();
    void exportMaster();
    void exportTo (juce::File dest);
    void runJob (std::function<AudioEngine::ExportResult (std::function<bool (float)>)> job, juce::File video);
    void timerCallback() override;
    void aiMaster();
    void syncKnobs();
    void visibilityChanged() override { if (isVisible()) { syncKnobs(); tonal.autoRun(); widthView.sync(); } }

    AudioEngine& engine;
    juce::ComboBox target, templateBox;
    Knob ceiling { "Ceiling", -3, -0.1, -1, " dB", 0.1 }, loudness { "Loudness", -20, -7, -14, " LUFS", 0.5 };
    void applyTemplate (int id);
    void fillTemplates();
    juce::File templateFolder() const;
    juce::TextButton masterPluginsButton { "Master plugins (Ozone, Pro-L...)" };
    std::unique_ptr<juce::DocumentWindow> masterPluginsWindow;
    void openMasterPlugins();
    Knob glue { "Glue", 0, 100, 50, " %", 1 }, warmth { "Tape Warmth", 0, 100, 20, " %", 1 }, bright { "Brightness", -100, 100, 0, "", 1 },
         lowEnd { "Low End", -100, 100, 0, "", 1 }, width { "Width", 0, 200, 110, " %", 1 };
    juce::ToggleButton preview { "Hear the mastering (switch off = the mix without mastering - compare!)" };
    juce::TextButton exportButton { "2.  Export the final song  (WAV + FLAC)" }, openFolder { "Open export folder" },
                     outsideButton { "Master a finished song or video..." };
    juce::ToggleButton withVideo { "Also export the video with the new sound" }, mp3 { "MP3 (320 kbps, for sharing)" },
                       wavToggle { "WAV (24-bit, studio quality)" }, flacToggle { "FLAC (lossless, smaller)" },
                       alsoDry { "Also export the dry version (no effects) next to it" };
    juce::Label whatLabel { {}, "WHAT TO EXPORT" }, formatLabel { {}, "FORMATS" }, saveLabel { {}, "SAVE EXPORTS TO" }, saveInfo;
    juce::ComboBox saveWhere;
    juce::TextButton changeFolder { "Change folder..." };
    void syncSaveWhere();
    juce::ComboBox exportWhat;
    AudioEngine::ExportOptions currentOptions() const;
    void updateExportButton();
    BusyOverlay overlay;
    juce::TextButton aiButton { "1.  AI master - set it up & listen" };
    juce::Label nameLabel { {}, "NAME OF THE EXPORTED SONG" };
    juce::TextEditor exportName;
    int namedTake = -1;
    std::unique_ptr<juce::FileChooser> chooser;
    LoudnessView meter;
    double progress = 0;
    juce::ProgressBar progressBar { progress };
    juce::Label result, summary;
    TrackMixer mixer { engine };
    // SpasiX Master: tonal balance, stereo width per band + limiter meters, each track; and a reference song
    MasterTools::TonalView tonal { engine };
    MasterTools::WidthView widthView { engine };
    MasterTools::ReferenceBar reference { engine };
    juce::TextButton tabTonal { "TONAL BALANCE" }, tabWidth { "WIDTH & LIMITER" }, tabTracks { "EACH TRACK" };
    int rightTab = 0;
    void showRightTab (int t);
    juce::Rectangle<int> left, right, summaryBox, mixerBox;
    bool busy = false;
};
