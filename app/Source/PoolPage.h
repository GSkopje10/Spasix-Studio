#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "BusyOverlay.h"

#include <optional>

/** The Pool - everything you made, in one place (like Cubase's Pool / project browser):
    your songs, every take of the open song (each REC makes a new take - nothing is overwritten),
    and the files: recordings and exports. Play, open, rename, delete, show in folder,
    and drag any file out to the desktop, Cubase or WhatsApp. */
class PoolPage : public juce::Component,
                 public juce::DragAndDropContainer,
                 private juce::ChangeListener,
                 private juce::Timer
{
public:
    explicit PoolPage (AudioEngine&);
    ~PoolPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override { if (isVisible()) refreshAll(); }

    std::function<void()> onOpenTake;   // "Open in Sound"

    bool shouldDropFilesWhenDraggedExternally (const juce::DragAndDropTarget::SourceDetails&, juce::StringArray& files, bool& canMove) override;

private:
    struct ListModel : public juce::ListBoxModel
    {
        std::function<int()> rows;
        std::function<void (int, juce::Graphics&, int, int, bool)> paintRow;
        std::function<void (int)> clicked, doubleClicked;
        std::function<juce::var (int)> drag;
        int getNumRows() override { return rows ? rows() : 0; }
        void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool sel) override { if (paintRow) paintRow (r, g, w, h, sel); }
        void listBoxItemClicked (int r, const juce::MouseEvent&) override { if (clicked) clicked (r); }
        void listBoxItemDoubleClicked (int r, const juce::MouseEvent&) override { if (doubleClicked) doubleClicked (r); }
        juce::var getDragSourceDescription (const juce::SparseSet<int>& s) override { return drag && s.size() > 0 ? drag (s[0]) : juce::var(); }
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshAll(); }
    void refreshAll();
    void refreshSongs();
    void refreshFiles();
    juce::File root() const;
    void newSong();
    void renameSong();
    void deleteSong();
    void deleteTake();
    void playFile (const juce::File&);
    void timerCallback() override;
    void addTakeToCompare();
    void compareRender (int takeIndex, const juce::String& name, std::optional<std::array<spasix::ChannelSettings, AudioEngine::maxTracks>> trackSettings);
    void refreshVersions();
    void loadSelectedVersion();
    void renameSelectedVersion();
    void addFileToCompare();
    int freeSlot() const;

    AudioEngine& engine;
    juce::Array<juce::File> songs;
    juce::Array<int> songTakeCounts;   // counted when the list refreshes, never while painting
    struct FileRow { juce::File file; juce::String kind; };
    std::vector<FileRow> files;
    int fileSel = -1;

    std::vector<AudioEngine::Version> versions;
    ListModel songModel, takeModel, versionModel, fileModel;
    juce::ListBox songList, takeList, versionList, fileList;
    juce::TextButton loadVersionButton { "Load & play" }, compareVersion { "+ Compare" }, renameVersionButton { "Rename" }, starVersion { "Favourite" }, saveVersionButton { "Save current" };
    juce::TextButton newSongButton { "+ New song" }, openSong { "Open" }, renameSongButton { "Rename" }, deleteSongButton { "Delete" };
    juce::TextButton playTake { "Play" }, openTake { "Open in Sound" }, deleteTakeButton { "Delete take" }, takeFolder { "Show in folder" };
    juce::TextButton playFileButton { "Play" }, showFile { "Show in folder" }, exportDry { "Export dry" };
    juce::TextButton dryTab { "Dry recordings" }, exportsTab { "Exports" };
    bool showExports = false;
    juce::Slider fileSeek;
    juce::Label nowPlaying;
    juce::File loadedPreview;
    void togglePreview (const juce::File&);
    void exportDryNow();
    void exportDryTo (juce::File dest);
    void makeClaudeFile();
    juce::TextButton forClaude { "Small file for Claude  (vocal + guitar, one MP3)" };
    std::unique_ptr<juce::FileChooser> saveChooser;
    BusyOverlay overlay;
    juce::Label hint;
    juce::Rectangle<int> songPanel, takePanel, versionPanel, filePanel, comparePanel;

    // compare versions
    juce::TextButton addTake { "+ Compare this take" }, addFile { "+ Compare this file" };
    std::array<juce::TextButton, AudioEngine::compareSlots> slotButtons;
    std::array<juce::TextButton, AudioEngine::compareSlots> slotClear;
    juce::TextButton comparePlay { "Play" }, compareStop { "Stop" };
    juce::Slider compareSeek;
    juce::ToggleButton levelMatch { "Same loudness (fair comparison)" };
    juce::Label compareInfo;
    bool busy = false;
};
