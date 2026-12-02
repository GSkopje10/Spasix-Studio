#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "BusyOverlay.h"

#include <optional>

/** The player's waveform: click or drag anywhere to jump there. */
class WaveSeek : public juce::Component, private juce::ChangeListener
{
public:
    WaveSeek() { fm.registerBasicFormats(); thumb.addChangeListener (this); }
    ~WaveSeek() override { thumb.removeChangeListener (this); }
    void setSource (const juce::File& f) { if (f == source) return; source = f; thumb.setSource (f.existsAsFile() ? new juce::FileInputSource (f) : nullptr); repaint(); }
    void setPosition (double frac) { if (std::abs (frac - pos) > 0.0005) { pos = frac; repaint(); } }
    std::function<void (double)> onSeek;   // 0..1
    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (Theme::bg1);
        g.fillRoundedRectangle (r, 6.0f);
        if (thumb.getTotalLength() > 0)
        {
            const auto played = r.withWidth (r.getWidth() * (float) pos);
            g.setColour (Theme::violet.withAlpha (0.45f));
            thumb.drawChannels (g, r.reduced (2.0f).toNearestInt(), 0.0, thumb.getTotalLength(), 1.0f);
            g.saveState();
            g.reduceClipRegion (played.toNearestInt());
            g.setColour (Theme::violet);
            thumb.drawChannels (g, r.reduced (2.0f).toNearestInt(), 0.0, thumb.getTotalLength(), 1.0f);
            g.restoreState();
        }
        else
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (13.0f));
            g.drawText ("Double-click a take or a file to hear it here", r, juce::Justification::centred);
        }
        const float x = r.getX() + r.getWidth() * (float) pos;
        g.setColour (Theme::gold);
        g.fillRect (x - 1.0f, r.getY(), 2.0f, r.getHeight());
    }
    void mouseDown (const juce::MouseEvent& e) override { seekTo (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seekTo (e); }

private:
    void seekTo (const juce::MouseEvent& e) { pos = juce::jlimit (0.0, 1.0, (double) e.x / juce::jmax (1, getWidth())); repaint(); if (onSeek) onSeek (pos); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    juce::AudioFormatManager fm;
    juce::AudioThumbnailCache cache { 4 };
    juce::AudioThumbnail thumb { 512, fm, cache };
    juce::File source;
    double pos = 0.0;
};

/** The Pool - everything you made, in one place (like Cubase's Pool / project browser):
    your songs, every take of the open song (each REC makes a new take - nothing is overwritten),
    and the files: recordings and exports. Play, open, rename, delete, show in folder,
    and drag any file out to the desktop, Cubase or WhatsApp. */
class PoolPage : public juce::Component,
                 public juce::DragAndDropContainer,
                 public juce::FileDragAndDropTarget,
                 private juce::ChangeListener,
                 private juce::Timer
{
public:
    explicit PoolPage (AudioEngine&);
    ~PoolPage() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override
    {
        if (! isVisible()) return;
        refreshAll();
        // tests only: import a path without the Windows file window
        static bool testImported = false;
        if (const auto t = juce::SystemStats::getEnvironmentVariable ("SPASIX_TEST_IMPORT", {}); t.isNotEmpty() && ! testImported)
        {
            testImported = true;
            juce::Array<juce::File> files;
            for (auto& p : juce::StringArray::fromTokens (t, "|", "")) files.add (juce::File (p));
            importFiles (files);
        }
    }

    std::function<void()> onOpenTake;
    std::function<void()> onContinueTake;   // "Continue in Record": the take goes to the Record tab to add parts
    /** Files, folders or zips into the open song (asks what they are). */
    void importFiles (juce::Array<juce::File> picked);   // "Open in Sound"

    // drop files / folders / zips from Windows straight onto the Pool
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray& paths, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }

    bool shouldDropFilesWhenDraggedExternally (const juce::DragAndDropTarget::SourceDetails&, juce::StringArray& files, bool& canMove) override;

private:
    struct ListModel : public juce::ListBoxModel
    {
        std::function<int()> rows;
        std::function<void (int, juce::Graphics&, int, int, bool)> paintRow;
        std::function<void (int)> clicked, doubleClicked, rightClicked;
        std::function<juce::var (int)> drag;
        int getNumRows() override { return rows ? rows() : 0; }
        void paintListBoxItem (int r, juce::Graphics& g, int w, int h, bool sel) override { if (paintRow) paintRow (r, g, w, h, sel); }
        void listBoxItemClicked (int r, const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && rightClicked) { rightClicked (r); return; }
            if (clicked) clicked (r);
        }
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
    void chooseImport();
    void importAs (const juce::Array<juce::File>& audio, int kind, const juce::StringArray& roles);
    int copyOldTakes (const juce::Array<juce::File>& takeDirs);
    juce::TextButton importButton { "+ Import files, folders or zips..." };
    std::unique_ptr<juce::FileChooser> importChooser;
    bool dropHover = false;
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
    struct FileRow { juce::File file; juce::String kind, label; };   // kind "Header": a section title (label), not a file
    std::vector<FileRow> files;
    int fileSel = -1;

    std::vector<AudioEngine::Version> versions;
    ListModel songModel, takeModel, versionModel, fileModel;
    juce::ListBox songList, takeList, versionList, fileList;
    juce::TextButton loadVersionButton { "Load & play" }, compareVersion { "+ Compare" }, renameVersionButton { "Rename" }, starVersion { "Favourite" }, saveVersionButton { "Save current" };
    juce::TextButton newSongButton { "+ New song" }, openSong { "Open" }, renameSongButton { "Rename" }, deleteSongButton { "Delete" };
    juce::TextButton playTake { "Play" }, openTake { "Open in Sound" }, deleteTakeButton { "Delete take" }, takeFolder { "Show in folder" },
                     continueTake { juce::String (juce::CharPointer_UTF8 ("Continue \xe2\x96\xb6")) };
    juce::TextButton playFileButton { "Play" }, showFile { "Show in folder" }, exportDry { "Export dry" };
    juce::TextButton dryTab { "DRY ORIGINALS" }, exportsTab { "MASTERED" };
    bool showExports = false;
    juce::Slider fileSeek;
    juce::Label nowPlaying;
    juce::File loadedPreview;
    void togglePreview (const juce::File&);
    void exportDryNow();
    void exportDryTo (juce::File dest);
    void makeClaudeFile();
    juce::TextButton forClaude { "For Claude: small MP3" }, forClaudeWav { "For Claude: full report (zip)" };
    void copyWavsForClaude();
    juce::Label dryNote;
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
    juce::TextButton compareToggle { "Compare versions (A / B / C / D)" };
    bool busy = false;

    // ---- the player along the bottom: whatever you double-clicked (a take = all its tracks; a file)
    enum class PlayerSource { None, Take, File };
    PlayerSource playerSource = PlayerSource::None;
    juce::TextButton playerPlay, playerBack { juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x80\xe2\x97\x80  5 s")) },
                     playerFwd { juce::String (juce::CharPointer_UTF8 ("5 s  \xe2\x96\xb6\xe2\x96\xb6")) },
                     playerStart { juce::String (juce::CharPointer_UTF8 ("\xe2\x8f\xae  From the start")) };
    juce::Label playerTitle, playerTime;
    WaveSeek wave;
    juce::Rectangle<int> playerPanel;
    void playTakeNow (int takeIndex);
    void renameTakeAsk (int takeIndex);
    void playerToggle();
    void playerJump (double deltaSec, bool absolute);
    double playerLength() const;
    double playerPos() const;
    juce::TextButton versionsButton { "Sounds you tried..." }, cleanupButton { "Tidy up duplicates" };
    void showVersionsMenu();
    juce::Array<juce::File> duplicateCopies() const;
    void tidyDuplicates();
};
