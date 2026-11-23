#pragma once

#include "AudioEngine.h"
#include "PresetLibrary.h"
#include "StudioTheme.h"
#include "Timeline.h"
#include "BusyOverlay.h"
#include "PluginRack.h"
#include "GroupMixer.h"
#include "MixAssistant.h"
#include "Automation.h"

/** The one place where sound is made: every track (or the imported song) with its effects chain,
    a preset browser to drag from (your sound, SpasiX, your Cubase presets, single effects),
    Original / Improved / Mastered comparison and the AI helpers. */
class SoundPage : public juce::Component,
                  public juce::DragAndDropContainer,
                  private juce::ChangeListener,
                  private juce::Timer,
                  private juce::ListBoxModel
{
public:
    explicit SoundPage (AudioEngine&);
    ~SoundPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** Import mode works on one imported song; Record mode on the recorded tracks. */
    void setSongMode (bool songMode);
    bool isSongMode() const { return songMode; }
    void importSong();
    void showSong (const juce::File& file);
    std::function<void()> onAICheck;     // record mode: the AI coach for the take
    std::function<void()> onProduce;     // the AI Producer: clean, presets, levels, master, export
    void refreshAfterProducer();
    std::function<void()> onImported;    // song mode: a song was imported
    std::function<void (const juce::String&)> onAutoPicked;

    /** After a take: the AI picks and adds the best preset to every track that has none yet. */
    void autoPickTake();

    struct TrackRef
    {
        int track = -1, stem = -1;
        bool valid() const { return track >= 0 || stem >= 0; }
        bool operator== (const TrackRef& o) const { return track == o.track && stem == o.stem; }
    };

    // ---- used by the track cards
    std::vector<TrackRef> trackList() const;
    juce::String nameOf (TrackRef) const;
    juce::String subtitleOf (TrackRef) const;
    bool editable (TrackRef) const;                       // has an effects chain (AI backing vocals only have a fader)
    std::vector<spasix::ModuleSettings> rackOf (TrackRef) const;
    juce::String rackNameOf (TrackRef) const;
    static juce::String editedName (const juce::String& presetName);   // "Warm Ballad" -> "Warm Ballad (edited)"
    void setRack (TrackRef, const std::vector<spasix::ModuleSettings>&, const juce::String& name);
    float volumeOf (TrackRef) const;
    void setVolume (TrackRef, float db);
    bool mutedOf (TrackRef) const;
    void setMuted (TrackRef, bool);
    void applyEntry (TrackRef, const PresetLibrary::Entry&);
    void setReverbAmount (TrackRef, float mix);   // 0..0.6 wet - adds a plate if the track has no reverb
    float reverbAmountOf (TrackRef) const;
    void toggleModule (TrackRef, int index);       // one effect on / off
    bool fxOnOf (TrackRef) const;                 // false when every effect on the track is switched off
    void setFxOn (TrackRef, bool on);             // the track's one-click preset on / off
    /** AI levels: every track to a standard loudness (vocal in front, guitar just under it). */
    void autoLevel (bool quiet);
    void select (TrackRef);
    TrackRef selectedTrack() const { return selected; }
    const PresetLibrary::Entry* entryFromDrag (const juce::var& description) const;

private:
    enum class Listen { Original, Improved, Mastered };
    class TrackCard;
    class ModuleCard;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override;
    void listBoxItemClicked (int, const juce::MouseEvent&) override;
    juce::String getTooltipForRow (int row) override;   // what the preset is best for
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;

    spasix::SourceType sourceOf (TrackRef) const;
    void rebuildTracks();
    void rebuildBrowser();
    void rebuildModules();
    void layoutModules();
    void setListen (Listen);
    void aiBest();
    void importCubase();
    void aiBackingVocals();
    void addEffectMenu();
    void setStatus (const juce::String& text, juce::Colour c);
    bool hasMaterial() const;

    AudioEngine& engine;
    bool songMode = false;
    TrackRef selected;
    Listen listen = Listen::Improved;
    bool busy = false;
    float spin = 0;

    Timeline timeline { engine };
    juce::TextButton playButton { "Play" }, stopButton { "Stop" }, original { "BEFORE" }, improved { "AFTER" }, mastered { "AFTER + MASTER" };
    juce::Label listenInfo, status, rackTitle, emptyText, summary;
    int summaryTick = 0;
    bool batchApplying = false;
    BusyOverlay overlay;
    std::vector<std::pair<TrackRef, float>> levelUndo;   // the volumes before "AI: perfect levels"
    juce::TextButton undoLevels { "Undo AI levels" }, cleanButton { "Clean up recording" }, restoreButton { "Restore original" };
    void cleanUp (bool removeBleed = false);

    // AI suggestions for the selected track: three presets to try, one click each
    void requestSuggestions();
    void showSuggestions (const std::vector<std::pair<juce::String, int>>& s);
    juce::Label suggestLabel;
    std::array<juce::TextButton, 3> suggestButtons;
    // modern touches: tick to add an effect on top of the track's sound, untick to take it away again
    juce::Label touchLabel { {}, "MODERN TOUCHES:" };
    juce::OwnedArray<juce::ToggleButton> touches;
    juce::TextButton suggestTouches { "Suggested for my voice" };
    void syncTouches();
    void setTouch (const juce::String& effectName, bool on);
    juce::String suggestKey;
    std::map<juce::String, std::vector<std::pair<juce::String, int>>> suggestCache;

    // my sound profiles: the whole sound (every track's preset) saved once, used on any song
    juce::TextButton saveProfile { "Save my sound..." }, useProfile { "My sounds..." };
    static juce::File profileFolder();
    void saveProfileAs();
    void profileMenu();   // the AI applies several presets at once: save one version, not one per track
    juce::ToggleButton bleedToggle { "Experimental: remove guitar from vocal mic" };
    juce::TextButton produceButton { "AI PRODUCER - do it all" };
    juce::TextButton levelButton { "AI: perfect levels" }, bvButton { "AI backing vocals" }, checkButton { "AI check my take" }, importButton { "Import a song or video..." };

    juce::Component trackHolder;
    juce::Viewport trackView;
    juce::OwnedArray<TrackCard> cards;

    juce::Component moduleHolder;
    juce::Viewport moduleView;
    juce::OwnedArray<ModuleCard> moduleCards;
    std::vector<spasix::ModuleSettings> recentlyRemoved;   // + Add effect can put them back
    // one tab per effect of the chain: the open one shows its whole panel, nothing to scroll
    juce::OwnedArray<juce::TextButton> moduleTabs;
    int shownModule = 0;
    // the track's VST3 plugins (FabFilter, Waves...): the last tab
    PluginRack pluginRack { engine };
    juce::TextButton pluginsTab { "Plugins" }, spasixMode { "SPASIX PRESETS & EFFECTS" }, proMode { "PRO PLUGINS  (FabFilter, Ozone, Waves...)" }, groupsMode { "GROUPS & ONE ROOM  (whole band)" }, autoMode { "AUTOMATION  (moves over the song)" };
    void setProMode (bool pro);
    bool showPlugins = false;
    bool showGroups = false;
    bool showAutomation = false;
    Automation::Editor automation { engine };
    void showAutomationPage();
    GroupMixer groupMixer { engine };
    void showGroupsPage();
    void runMixAssistant();
    /** The open effect has a pro screen (EQ / dynamics graphs): it gets more room. */
    bool showingProView();
    juce::TextButton mixAssistButton { "AI mix assistant" };
    juce::Rectangle<int> moduleTabArea;
    juce::TextButton addEffect { "+ Add effect" }, clearRack { "Remove all effects" }, saveVersion { "Save as version..." };

    juce::ListBox browser;
    struct BrowserRow { bool header; juce::String text; int entry; };
    std::vector<PresetLibrary::Entry> entries;
    std::vector<BrowserRow> rows;
    juce::TextButton aiButton { "AI: best sound for this track" }, cubaseButton { "Import Cubase presets..." }, myPluginsButton { "My plugins (FabFilter, Waves...)" };
    juce::Label browserHint;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> tracksPanel, summaryPanel, rackPanel, browserPanel, headerRow;
};
