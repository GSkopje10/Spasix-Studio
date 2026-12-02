#include "PoolPage.h"
#include "Library.h"
#include "NameSong.h"
#include "ExportPlace.h"
#include "VideoTools.h"
#include "PartGuess.h"
#include <map>

namespace
{
    juce::String clock (double sec)
    {
        const int s = juce::roundToInt (sec);
        return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
    }

    void rowBackground (juce::Graphics& g, int w, int h, bool selected, bool current)
    {
        auto box = juce::Rectangle<float> (2, 2, (float) w - 4, (float) h - 4);
        g.setColour (selected ? Theme::violet.withAlpha (0.35f) : Theme::bg1);
        g.fillRoundedRectangle (box, 6.0f);
        if (current)
        {
            g.setColour (Theme::gold);
            g.fillRoundedRectangle (box.withWidth (3.0f), 1.5f);
        }
    }
}

PoolPage::PoolPage (AudioEngine& e) : engine (e)
{
    // ---- songs
    songModel.rows = [this] { return songs.size(); };
    songModel.paintRow = [this] (int r, juce::Graphics& g, int w, int h, bool sel)
    {
        if (r < 0 || r >= songs.size()) return;
        const auto& f = songs.getReference (r);
        const bool current = f.getFileName() == engine.getSongName();
        rowBackground (g, w, h, sel, current);
        const int takes = r < songTakeCounts.size() ? songTakeCounts[r] : 0;
        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        g.drawText (f.getFileName() + (current ? "   (open)" : ""), 14, 4, w - 20, h / 2, juce::Justification::centredLeft, true);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.5f));
        const auto artist = AudioEngine::artistOf (f);
        g.drawText ((artist.isNotEmpty() ? artist + "   -   " : juce::String()) + juce::String (takes) + " take" + (takes == 1 ? "" : "s") + "   -   " + f.getLastModificationTime().formatted ("%d %b %Y %H:%M"),
                    14, h / 2, w - 20, h / 2 - 4, juce::Justification::centredLeft, true);
    };
    songModel.doubleClicked = [this] (int) { openSong.triggerClick(); };
    songList.setModel (&songModel);
    songList.setRowHeight (46);

    // ---- takes of the open song
    takeModel.rows = [this] { return engine.getTakes().size(); };
    takeModel.paintRow = [this] (int r, juce::Graphics& g, int w, int h, bool sel)
    {
        if (r < 0 || r >= engine.getTakes().size()) return;
        const auto& t = engine.getTakes().getReference (r);
        rowBackground (g, w, h, sel, r == engine.getSelectedTake());
        juce::String title = t.trackFiles.isEmpty() ? juce::String ("Imported song") : "Take " + juce::String (t.number);
        if (t.title.isNotEmpty()) title << "  -  " << t.title;
        if (t.session.isNotEmpty() || t.artist.isNotEmpty())
            title << "      " << (t.session.isNotEmpty() ? t.session : juce::String()) << (t.session.isNotEmpty() && t.artist.isNotEmpty() ? "  |  " : "") << t.artist;
        for (auto& st : t.stems) if (t.trackFiles.isEmpty() && (st.group == "song" || st.group == "import")) { title = st.name; break; }
        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        g.drawText (title, 14, 4, w - 20, 20, juce::Justification::centredLeft, true);
        juce::String sub = clock (t.lengthSec) + "   -   " + t.recorded.formatted ("%d %b %H:%M");
        if (! t.trackNames.isEmpty()) sub << "   -   " << t.trackNames.size() << (t.trackNames.size() == 1 ? " track: " : " tracks: ") << t.trackNames.joinIntoString (", ");
        if (t.exported) sub << "   -   mastered";
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.5f));
        g.drawText (sub, 14, 24, w - 20, h - 28, juce::Justification::topLeft, true);
    };
    takeModel.clicked = [this] (int r) { if (r != engine.getSelectedTake()) { engine.stop(); engine.selectTake (r); } refreshVersions(); refreshFiles(); };
    takeModel.doubleClicked = [this] (int r) { playTakeNow (r); };   // double-click = hear it, right here
    takeModel.rightClicked = [this] (int r)
    {
        if (r < 0 || r >= engine.getTakes().size()) return;
        if (r != engine.getSelectedTake()) { engine.stop(); engine.selectTake (r); refreshVersions(); refreshFiles(); }
        takeList.selectRow (r);
        juce::PopupMenu m;
        m.addItem (1, "Rename this take...");
        m.addItem (2, "Play it");
        m.addItem (3, "Record more on it");
        m.addSeparator();
        m.addItem (4, "Delete take...");
        juce::Component::SafePointer<PoolPage> safe (this);
        m.showMenuAsync ({}, [safe, r] (int id)
        {
            if (safe == nullptr) return;
            if (id == 1) safe->renameTakeAsk (r);
            else if (id == 2) safe->playTakeNow (r);
            else if (id == 3) safe->continueTake.triggerClick();
            else if (id == 4) safe->deleteTake();
        });
    };
    takeList.setModel (&takeModel);
    takeList.setRowHeight (52);

    // ---- versions of the selected take: the original (dry) and every sound you tried
    versionModel.rows = [this] { return (int) versions.size(); };
    versionModel.paintRow = [this] (int r, juce::Graphics& g, int w, int h, bool sel)
    {
        if (r < 0 || r >= (int) versions.size()) return;
        const auto& v = versions[(size_t) r];
        rowBackground (g, w, h, sel, false);
        // a colour per kind: the dry original, AI picks, favourites, your own
        const auto col = v.original ? Theme::cyan : v.favourite ? Theme::gold : v.name.startsWith ("AI pick") ? Theme::magenta : Theme::violet;
        g.setColour (col);
        g.fillRoundedRectangle (juce::Rectangle<float> (2, 2, 5, (float) h - 4), 2.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (13.5f, true));
        g.drawText ((v.favourite ? juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85 ")) : juce::String()) + v.name, 14, 4, w - 20, 20, juce::Justification::centredLeft, true);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.5f));
        g.drawText (v.original ? juce::String ("never changes - always here") : v.saved.formatted ("%d %b %Y  %H:%M"), 14, 24, w - 20, h - 28, juce::Justification::topLeft, true);
    };
    versionModel.doubleClicked = [this] (int) { loadSelectedVersion(); };
    versionList.setModel (&versionModel);
    versionList.setRowHeight (48);
    versionList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    loadVersionButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    loadVersionButton.setTooltip ("Puts this version's presets, effects and volumes back on the tracks - then press Play.");
    loadVersionButton.onClick = [this] { loadSelectedVersion(); };
    compareVersion.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.4f));
    compareVersion.onClick = [this]
    {
        const int r = versionList.getSelectedRow();
        if (r < 0 || r >= (int) versions.size()) return;
        compareRender (engine.getSelectedTake(), versions[(size_t) r].name, engine.settingsOfVersion (versions[(size_t) r]));
    };
    renameVersionButton.onClick = [this] { renameSelectedVersion(); };
    starVersion.onClick = [this]
    {
        const int r = versionList.getSelectedRow();
        if (r < 0 || r >= (int) versions.size() || versions[(size_t) r].original) return;
        engine.setVersionFavourite (versions[(size_t) r], ! versions[(size_t) r].favourite);
        refreshVersions();
    };
    saveVersionButton.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.5f));
    saveVersionButton.setTooltip ("Saves the sound you have on the tracks right now as a new version.");
    saveVersionButton.onClick = [this]
    {
        const int sel = engine.getSelectedTake();
        if (sel < 0) return;
        engine.saveVersion (sel, engine.describeCurrentSound());
        refreshVersions();
    };
    for (auto* c : std::initializer_list<juce::Component*> { &versionList, &loadVersionButton, &compareVersion, &renameVersionButton, &starVersion, &saveVersionButton })
        addAndMakeVisible (c);

    // ---- files: recordings of the selected take + exports of the song
    fileModel.rows = [this] { return (int) files.size(); };
    fileModel.paintRow = [this] (int r, juce::Graphics& g, int w, int h, bool sel)
    {
        if (r < 0 || r >= (int) files.size()) return;
        const auto& f = files[(size_t) r];
        if (f.kind == "Header")
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.5f, true));
            g.drawText (f.label, 6, 0, w - 12, h, juce::Justification::bottomLeft, true);
            return;
        }
        rowBackground (g, w, h, sel, false);
        const bool playing = f.file == loadedPreview && playerSource == PlayerSource::File && engine.isPreviewPlaying();
        // a coloured badge: RECORDED (as played) / MASTERED / MIX / DRY (an export without effects)
        const auto col = f.kind == "Recorded" ? Theme::cyan : f.kind == "Mastered" ? Theme::gold : f.kind == "Mix" ? Theme::magenta : Theme::green;
        auto badge = juce::Rectangle<float> (10.0f, (float) h * 0.5f - 11.0f, 92.0f, 22.0f);
        g.setColour (col.withAlpha (playing ? 0.9f : 0.18f));
        g.fillRoundedRectangle (badge, 11.0f);
        g.setColour (playing ? juce::Colours::white : col);
        g.drawRoundedRectangle (badge, 11.0f, 1.2f);
        g.setFont (Theme::font (10.5f, true));
        g.drawText (playing ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 PLAYING")) : f.kind.toUpperCase(), badge, juce::Justification::centred);
        g.setColour (Theme::text);
        g.setFont (Theme::font (13.5f, true));
        g.drawFittedText (f.label, 112, 0, w - 112 - 150, h, juce::Justification::centredLeft, 1, 0.7f);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.5f));
        g.drawText (f.file.getFileExtension().substring (1).toUpperCase() + "   " + juce::File::descriptionOfSizeInBytes (f.file.getSize()),
                    w - 146, 0, 140, h, juce::Justification::centredRight);
    };
    fileModel.clicked = [this] (int r) { fileSel = r >= 0 && r < (int) files.size() && files[(size_t) r].kind != "Header" ? r : -1; };
    fileModel.doubleClicked = [this] (int r) { if (r >= 0 && r < (int) files.size() && files[(size_t) r].kind != "Header") playFile (files[(size_t) r].file); };
    fileModel.rightClicked = [this] (int r)
    {
        if (r < 0 || r >= (int) files.size() || files[(size_t) r].kind == "Header") return;
        fileSel = r; fileList.selectRow (r);
        const auto row = files[(size_t) r];
        juce::PopupMenu m;
        if (row.kind == "Recorded") m.addItem (1, "Rename this track...");
        m.addItem (2, "Play it");
        m.addItem (3, "Show in folder");
        juce::Component::SafePointer<PoolPage> safe (this);
        m.showMenuAsync ({}, [safe, row] (int id)
        {
            if (safe == nullptr) return;
            if (id == 2) safe->playFile (row.file);
            else if (id == 3) row.file.revealToUser();
            else if (id == 1)
            {
                const int sel = safe->engine.getSelectedTake();
                if (sel < 0 || sel >= safe->engine.getTakes().size()) return;
                const int track = safe->engine.getTakes()[sel].trackFiles.indexOf (row.file);
                if (track < 0) return;
                auto* w = new juce::AlertWindow ("Rename track", "", juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("name", row.label, "Name:");
                w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, sel, track] (int res)
                {
                    if (res != 1 || safe == nullptr) return;
                    const auto n = w->getTextEditorContents ("name").trim();
                    if (n.isNotEmpty()) { safe->engine.renameTrack (sel, track, n); safe->refreshFiles(); }
                }), true);
            }
        });
    };
    fileModel.drag = [this] (int r) { return r >= 0 && r < (int) files.size() ? juce::var ("poolfile:" + files[(size_t) r].file.getFullPathName()) : juce::var(); };
    fileList.setModel (&fileModel);
    fileList.setRowHeight (40);

    for (auto* l : { &songList, &takeList, &fileList })
        l->setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    newSongButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    newSongButton.onClick = [this] { newSong(); };
    importButton.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
    importButton.setTooltip ("Bring recordings into this song: WAV / MP3 / video files, a whole folder, a .zip (e.g. the masters Claude sent you), or an old song folder with its takes.\nYou can also drag files from Windows straight onto the Pool.");
    importButton.onClick = [this] { chooseImport(); };
    addAndMakeVisible (importButton);
    openSong.onClick = [this]
    {
        const int r = songList.getSelectedRow();
        if (r < 0 || r >= songs.size()) return;
        engine.stop();
        if (engine.consumeMixDirty()) engine.autosaveMix();
        engine.setSongName (songs[r].getFileName());
        refreshAll();
    };
    renameSongButton.onClick = [this] { renameSong(); };
    deleteSongButton.onClick = [this] { deleteSong(); };

    playTake.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    playTake.onClick = [this]
    {
        if (engine.getState() == AudioEngine::State::Playing) engine.pause();
        else if (engine.getSelectedTake() >= 0) engine.startPlayback();
    };
    openTake.onClick = [this] { if (engine.getSelectedTake() >= 0 && onOpenTake) onOpenTake(); };
    continueTake.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.25f));
    continueTake.setTooltip ("Opens this take on the Record tab: add new parts over it (guitar, vocal, harmonies...). Nothing is deleted - new parts join the take.");
    continueTake.onClick = [this] { if (engine.getSelectedTake() >= 0 && onContinueTake) onContinueTake(); };
    addAndMakeVisible (continueTake);
    deleteTakeButton.onClick = [this] { deleteTake(); };
    takeFolder.onClick = [this]
    {
        const int sel = engine.getSelectedTake();
        if (sel >= 0 && sel < engine.getTakes().size()) engine.getTakes()[sel].folder.revealToUser();
    };
    playFileButton.onClick = [this]
    {
        if (fileSel >= 0 && fileSel < (int) files.size()) togglePreview (files[(size_t) fileSel].file);
        else if (loadedPreview != juce::File()) engine.playPreview (! engine.isPreviewPlaying());
    };
    exportDry.setColour (juce::TextButton::buttonColourId, Theme::cyan.darker (0.6f));
    exportDry.setTooltip ("One click: the whole song and every track exactly as recorded - no effects, no mastering (WAV + MP3).");
    exportDry.onClick = [this] { exportDryNow(); };
    forClaude.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.45f));
    forClaude.setTooltip ("Makes ONE small MP3 of the selected take (about 12 MB for a 6-minute song instead of 110 MB): the dry vocal on the left, "
                          "the dry guitar on the right, kept separate. Drag that one file into the Claude chat.");
    forClaude.onClick = [this]
    {
        juce::Component::SafePointer<PoolPage> safe (this);
        NameSong::ensure (engine, [safe] { if (safe != nullptr) safe->makeClaudeFile(); });
    };
    addAndMakeVisible (forClaude);
    forClaudeWav.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.6f));
    forClaudeWav.setTooltip ("ONE zip with everything Claude needs to find out what happened: this take's tracks exactly as recorded (lossless), "
                             "the files before the automatic sync, the recording + timing logs and your setup (driver, delays, tempo). Drag it into the chat.");
    forClaudeWav.onClick = [this]
    {
        juce::Component::SafePointer<PoolPage> safe (this);
        NameSong::ensure (engine, [safe] { if (safe != nullptr) safe->copyWavsForClaude(); });
    };
    addAndMakeVisible (forClaudeWav);
    dryNote.setFont (Theme::font (11.5f));
    dryNote.setColour (juce::Label::textColourId, Theme::textDim);
    dryNote.setText ("Exactly as recorded: no effects, no clean-up, no levels - nothing.", juce::dontSendNotification);
    addAndMakeVisible (dryNote);
    for (auto* t : { &dryTab, &exportsTab })
    {
        t->setClickingTogglesState (true);
        t->setRadioGroupId (771);
        t->setColour (juce::TextButton::buttonOnColourId, Theme::violet.darker (0.2f));
    }
    dryTab.setToggleState (true, juce::dontSendNotification);
    dryTab.onClick = [this] { showExports = false; refreshFiles(); resized(); };
    exportsTab.onClick = [this] { showExports = true; refreshFiles(); resized(); };
    fileSeek.setSliderStyle (juce::Slider::LinearHorizontal);
    fileSeek.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    fileSeek.setRange (0.0, 1.0);
    fileSeek.onDragEnd = [this] { engine.seekPreview (fileSeek.getValue() * engine.getPreviewLengthSec()); };
    nowPlaying.setFont (Theme::font (12.5f, true));
    nowPlaying.setColour (juce::Label::textColourId, Theme::cyan);
    for (auto* c : std::initializer_list<juce::Component*> { &exportDry, &dryTab, &exportsTab, &fileSeek, &nowPlaying }) addAndMakeVisible (c);
    addChildComponent (overlay);
    showFile.onClick = [this]
    {
        if (fileSel >= 0 && fileSel < (int) files.size()) files[(size_t) fileSel].file.revealToUser();
        else { Library::exportsRoot().createDirectory(); Library::exportsRoot().startAsProcess(); }
    };

    hint.setFont (Theme::font (13.0f));
    hint.setColour (juce::Label::textColourId, Theme::textDim);
    hint.setJustificationType (juce::Justification::centredLeft);
    hint.setText ("Pick a song (1), then a take (2) - you see the sounds you tried on it (3) and its files (4).   "
                  "Your exports are always safe: deleting a take or a song never deletes an exported file.", juce::dontSendNotification);
    compareToggle.setClickingTogglesState (true);
    compareToggle.setColour (juce::TextButton::buttonColourId, Theme::cyan.darker (0.6f));
    compareToggle.setTooltip ("Play up to 4 versions (takes, sounds or files) at the same moment and loudness, and switch between them.");
    compareToggle.onClick = [this] { compareToggle.setButtonText (compareToggle.getToggleState() ? "Hide compare" : "Compare versions (A / B / C / D)"); resized(); repaint(); };
    addAndMakeVisible (compareToggle);

    for (auto* c : std::initializer_list<juce::Component*> { &songList, &takeList, &fileList, &newSongButton, &openSong, &renameSongButton, &deleteSongButton,
                                                             &playTake, &openTake, &deleteTakeButton, &takeFolder, &playFileButton, &showFile, &hint })
        addAndMakeVisible (c);

    // ---- compare versions
    addTake.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.4f));
    addTake.setTooltip ("Adds the selected take - with its presets and mix - as a version to compare.");
    addTake.onClick = [this] { addTakeToCompare(); };
    addFile.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.3f));
    addFile.setTooltip ("Adds the selected file (an export, a recording) as a version to compare.");
    addFile.onClick = [this] { addFileToCompare(); };
    const char* letters[] = { "A", "B", "C", "D" };
    for (int i = 0; i < AudioEngine::compareSlots; ++i)
    {
        slotButtons[(size_t) i].setButtonText (letters[i]);
        slotButtons[(size_t) i].onClick = [this, i] { engine.setCompareActive (i); };
        slotButtons[(size_t) i].setTooltip ("Switch to this version - it keeps playing from the same moment.");
        slotClear[(size_t) i].setButtonText ("x");
        slotClear[(size_t) i].onClick = [this, i] { engine.clearCompare (i); };
        addAndMakeVisible (slotButtons[(size_t) i]);
        addAndMakeVisible (slotClear[(size_t) i]);
    }
    comparePlay.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    comparePlay.onClick = [this] { engine.playCompare (true); };
    compareStop.onClick = [this] { engine.playCompare (false); };
    compareSeek.setSliderStyle (juce::Slider::LinearHorizontal);
    compareSeek.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    compareSeek.setRange (0.0, 1.0);
    compareSeek.onDragEnd = [this] { engine.seekCompare (compareSeek.getValue() * engine.getCompareLengthSec()); };
    levelMatch.setToggleState (engine.isCompareLevelMatch(), juce::dontSendNotification);
    levelMatch.setTooltip ("Louder always sounds 'better'. This plays every version at the same loudness so you hear the real difference.");
    levelMatch.onClick = [this] { engine.setCompareLevelMatch (levelMatch.getToggleState()); };
    compareInfo.setFont (Theme::font (12.5f));
    compareInfo.setColour (juce::Label::textColourId, Theme::textDim);
    for (auto* c : std::initializer_list<juce::Component*> { &addTake, &addFile, &comparePlay, &compareStop, &compareSeek, &levelMatch, &compareInfo })
        addAndMakeVisible (c);

    // ---- the player along the bottom
    playerPlay.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    playerPlay.onClick = [this] { playerToggle(); };
    playerBack.onClick = [this] { playerJump (-5.0, false); };
    playerFwd.onClick = [this] { playerJump (5.0, false); };
    playerStart.onClick = [this] { playerJump (0.0, true); };
    wave.onSeek = [this] (double frac) { playerJump (frac * playerLength(), true); };
    playerTitle.setFont (Theme::font (14.0f, true));
    playerTitle.setColour (juce::Label::textColourId, Theme::text);
    playerTime.setFont (Theme::font (14.0f, true));
    playerTime.setColour (juce::Label::textColourId, Theme::text);
    playerTime.setJustificationType (juce::Justification::centredRight);
    for (auto* c : std::initializer_list<juce::Component*> { &playerPlay, &playerBack, &playerFwd, &playerStart, &playerTitle, &playerTime, &wave })
        addAndMakeVisible (c);

    // ---- clear names, full words
    newSongButton.setButtonText ("+ New song");
    playTake.setButtonText (juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6  Play take")));
    playTake.onClick = [this] { if (engine.getSelectedTake() >= 0) playTakeNow (engine.getSelectedTake()); };
    continueTake.setButtonText ("Record more on it");
    openTake.setButtonText ("Open in Mix");
    exportDry.setButtonText ("Export dry");
    deleteTakeButton.setButtonText ("Delete take");
    showFile.setButtonText ("Show in folder");
    forClaude.setButtonText ("For Claude: small MP3");
    forClaudeWav.setButtonText ("For Claude: report (zip)");
    versionsButton.setTooltip ("Every sound you saved on this take (presets, effects, volumes): load one, compare, rename, favourite.");
    versionsButton.onClick = [this] { showVersionsMenu(); };
    addAndMakeVisible (versionsButton);
    cleanupButton.setColour (juce::TextButton::buttonColourId, Theme::amber.darker (0.4f));
    cleanupButton.setTooltip ("Older SpasiX versions put a copy of every recording into Exports. This moves those copies out of the way (nothing is deleted).");
    cleanupButton.onClick = [this] { tidyDuplicates(); };
    addChildComponent (cleanupButton);
    hint.setText ("Right-click a take or a track to rename it.  Pick a song, then a take.  Double-click a take or a file to hear it in the player below.  "
                  "RECORDED = exactly as you played it.  MASTERED / MIX / DRY = files you exported.", juce::dontSendNotification);
    // one place for everything: the old 4th column, the tabs and the small player are gone
    for (auto* c : std::initializer_list<juce::Component*> { &versionList, &loadVersionButton, &compareVersion, &renameVersionButton, &starVersion, &saveVersionButton,
                                                             &dryTab, &exportsTab, &dryNote, &fileSeek, &nowPlaying, &playFileButton, &takeFolder })
        c->setVisible (false);

    engine.addChangeListener (this);
    startTimerHz (10);
}

void PoolPage::renameTakeAsk (int r)
{
    if (r < 0 || r >= engine.getTakes().size()) return;
    const auto& t = engine.getTakes().getReference (r);
    auto* w = new juce::AlertWindow ("Name Take " + juce::String (t.number),
                                     "e.g. 'Final vocal', 'Warm-up', 'Best guitar'. The take keeps its number.", juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", t.title, "Name:");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<PoolPage> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, r] (int res)
    {
        if (res != 1 || safe == nullptr) return;
        safe->engine.renameTake (r, w->getTextEditorContents ("name"));
        safe->takeList.repaint();
    }), true);
}

void PoolPage::playTakeNow (int r)
{
    if (r < 0 || r >= engine.getTakes().size()) return;
    engine.playPreview (false);
    if (r != engine.getSelectedTake()) { engine.stop(); engine.selectTake (r); refreshVersions(); refreshFiles(); }
    takeList.selectRow (r, true, true);
    const auto& t = engine.getTakes().getReference (r);
    playerSource = PlayerSource::Take;
    // the waveform of its longest track
    juce::File longest; juce::int64 size = -1;
    for (auto& f : t.trackFiles) if (f.getSize() > size) { size = f.getSize(); longest = f; }
    wave.setSource (longest);
    playerTitle.setText ("Take " + juce::String (t.number) + (t.title.isNotEmpty() ? "  -  " + t.title : juce::String())
                         + (t.trackFiles.size() == 1 ? juce::String ("  -  its track") : "  -  all " + juce::String (t.trackFiles.size()) + " tracks together (your mix)"),
                         juce::dontSendNotification);
    if (engine.getState() != AudioEngine::State::Playing) engine.startPlayback();
}

void PoolPage::playerToggle()
{
    if (playerSource == PlayerSource::File) { engine.playPreview (! engine.isPreviewPlaying()); return; }
    if (playerSource == PlayerSource::Take)
    {
        if (engine.getState() == AudioEngine::State::Playing) engine.pause();
        else engine.startPlayback();
        return;
    }
    if (engine.getSelectedTake() >= 0) playTakeNow (engine.getSelectedTake());
}

double PoolPage::playerLength() const
{
    if (playerSource == PlayerSource::File) return engine.getPreviewLengthSec();
    const int sel = engine.getSelectedTake();
    return playerSource == PlayerSource::Take && sel >= 0 && sel < engine.getTakes().size() ? engine.getTakes()[sel].lengthSec : 0.0;
}

double PoolPage::playerPos() const
{
    if (playerSource == PlayerSource::File) return engine.getPreviewPosSec();
    return playerSource == PlayerSource::Take ? engine.getPositionSec() : 0.0;
}

void PoolPage::playerJump (double sec, bool absolute)
{
    const double len = playerLength();
    const double to = juce::jlimit (0.0, juce::jmax (0.0, len - 0.05), absolute ? sec : playerPos() + sec);
    if (playerSource == PlayerSource::File) engine.seekPreview (to);
    else if (playerSource == PlayerSource::Take) engine.setPositionSec (to);
}

void PoolPage::showVersionsMenu()
{
    refreshVersions();
    juce::PopupMenu m;
    m.addSectionHeader ("Sounds you tried on this take");
    for (int i = 0; i < (int) versions.size(); ++i)
    {
        const auto& v = versions[(size_t) i];
        juce::PopupMenu sub;
        sub.addItem (1000 + i, "Load & play");
        sub.addItem (2000 + i, "Add to Compare (A / B / C / D)");
        if (! v.original) { sub.addItem (3000 + i, "Rename..."); sub.addItem (4000 + i, v.favourite ? "Not a favourite" : "Favourite"); }
        m.addSubMenu ((v.favourite ? juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85 ")) : juce::String()) + v.name
                      + (v.original ? juce::String ("  (as recorded)") : "  -  " + v.saved.formatted ("%d %b %H:%M")), sub);
    }
    m.addSeparator();
    m.addItem (1, "Save the sound you have now as a new one");
    juce::Component::SafePointer<PoolPage> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (versionsButton), [safe] (int id)
    {
        if (safe == nullptr || id == 0) return;
        auto& p = *safe;
        const int sel = p.engine.getSelectedTake();
        if (id == 1) { if (sel >= 0) { p.engine.saveVersion (sel, p.engine.describeCurrentSound()); p.refreshVersions(); } return; }
        const int i = id % 1000, what = id / 1000;
        if (i < 0 || i >= (int) p.versions.size()) return;
        p.versionList.selectRow (i);
        if (what == 1) { p.loadSelectedVersion(); p.playerSource = PlayerSource::Take; }
        else if (what == 2) p.compareRender (sel, p.versions[(size_t) i].name, p.engine.settingsOfVersion (p.versions[(size_t) i]));
        else if (what == 3) p.renameSelectedVersion();
        else if (what == 4) { p.engine.setVersionFavourite (p.versions[(size_t) i], ! p.versions[(size_t) i].favourite); p.refreshVersions(); }
    });
}

juce::Array<juce::File> PoolPage::duplicateCopies() const
{
    // the copies older versions filed in Exports / Dry Original recordings: "Song - Take N - <a track's own name> - date.wav"
    juce::Array<juce::File> out;
    const auto song = engine.getSongName();
    if (Library::isUnnamed (song)) return out;
    for (auto& f : Library::filesOfSong (Library::dryDir(), song))
    {
        if (! f.hasFileExtension ("wav")) continue;
        auto title = f.getFileNameWithoutExtension().substring (juce::File::createLegalFileName (song).length() + 3);
        for (auto& t : engine.getTakes())
            for (int k = 0; k < t.trackFiles.size(); ++k)
                if (title.startsWith ("Take " + juce::String (t.number) + " - " + juce::File::createLegalFileName (t.trackFiles[k].getFileNameWithoutExtension()) + " - ")
                    && title.fromLastOccurrenceOf (" - ", false, false).matchesWildcard ("????-??-??", true)
                    && f.getSize() == t.trackFiles[k].getSize())   // a byte-for-byte copy - not a track you exported
                    out.addIfNotAlreadyThere (f);
    }
    return out;
}

void PoolPage::tidyDuplicates()
{
    const auto copies = duplicateCopies();
    if (copies.isEmpty()) return;
    const auto dest = Library::root().getChildFile ("Backup of recordings").getChildFile (juce::File::createLegalFileName (engine.getSongName()));
    Theme::confirm ("Tidy up duplicates?",
                    juce::String (copies.size()) + " files in Exports > Dry Original recordings are only copies of this song's recordings "
                    "(older SpasiX versions made them). They move to 'SpasiX Studio > Backup of recordings' - nothing is deleted, "
                    "and your recordings stay in the song.",
                    "Move them", [this, copies, dest]
    {
        dest.createDirectory();
        for (auto& f : copies) f.moveFileTo (dest.getChildFile (f.getFileName()));
        refreshFiles();
        resized();
    });
}

int PoolPage::freeSlot() const
{
    for (int i = 0; i < AudioEngine::compareSlots; ++i) if (engine.getCompareName (i).isEmpty()) return i;
    return engine.getCompareActive();   // all full: replace the one you're on
}

void PoolPage::addFileToCompare()
{
    if (! compareToggle.getToggleState()) { compareToggle.setToggleState (true, juce::dontSendNotification); compareToggle.setButtonText ("Hide compare"); resized(); repaint(); }
    if (fileSel < 0 || fileSel >= (int) files.size()) { compareInfo.setText ("Click a file on the right first.", juce::dontSendNotification); return; }
    const auto f = files[(size_t) fileSel].file;
    const int slot = freeSlot();
    const auto err = engine.setCompareFile (slot, f, f.getFileNameWithoutExtension());
    compareInfo.setText (err.isEmpty() ? f.getFileName() + " is version " + juce::String::charToString ((juce::juce_wchar) ('A' + slot)) : err, juce::dontSendNotification);
}

void PoolPage::addTakeToCompare()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size()) return;
    const auto& t = engine.getTakes().getReference (sel);
    compareRender (sel, t.trackFiles.isEmpty() ? juce::String ("Imported song") : "Take " + juce::String (t.number) + " - " + engine.describeCurrentSound(), std::nullopt);
}

void PoolPage::compareRender (int sel, const juce::String& name, std::optional<std::array<spasix::ChannelSettings, AudioEngine::maxTracks>> trackSettings)
{
    if (! compareToggle.getToggleState()) { compareToggle.setToggleState (true, juce::dontSendNotification); compareToggle.setButtonText ("Hide compare"); resized(); repaint(); }
    if (sel < 0 || sel >= engine.getTakes().size() || busy) return;
    const int slot = freeSlot();
    busy = true;
    compareInfo.setText ("Mixing '" + name + "'...", juce::dontSendNotification);
    juce::Component::SafePointer<PoolPage> safe (this);
    auto* eng = &engine;
    const auto out = engine.getSongFolder().getChildFile ("Compare").getChildFile ("slot " + juce::String (slot + 1) + ".wav");
    juce::Thread::launch ([safe, eng, sel, slot, name, out, trackSettings]
    {
        const auto mix = eng->renderMix (sel, {}, trackSettings.has_value() ? &*trackSettings : nullptr);
        juce::String err;
        double fs = 48000.0;
        {
            const auto& tk = eng->getTakes()[sel];
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            if (! tk.trackFiles.isEmpty()) if (std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (tk.trackFiles[0]) }) fs = rd->sampleRate;
        }
        if (mix.getNumSamples() == 0) err = "Nothing to mix in this take.";
        else
        {
            out.getParentDirectory().createDirectory();
            out.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> os = out.createOutputStream();
            std::unique_ptr<juce::AudioFormatWriter> writer;
            if (os != nullptr) writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (fs).withNumChannels (2).withBitsPerSample (24));
            if (writer != nullptr) writer->writeFromAudioSampleBuffer (mix, 0, mix.getNumSamples());
            else err = "Couldn't write the mix.";
        }
        juce::MessageManager::callAsync ([safe, eng, slot, name, out, err]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            juce::String e = err;
            if (e.isEmpty()) e = eng->setCompareFile (slot, out, name);
            safe->compareInfo.setText (e.isEmpty() ? "'" + name + "' is version " + juce::String::charToString ((juce::juce_wchar) ('A' + slot)) + " - press Play, then switch A / B / C / D" : e,
                                       juce::dontSendNotification);
        });
    });
}

void PoolPage::timerCallback()
{
    {
        const bool playing = playerSource == PlayerSource::File ? engine.isPreviewPlaying() : engine.getState() == AudioEngine::State::Playing;
        const juce::String t = playing ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9d\x9a\xe2\x9d\x9a  Pause")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6  Play"));
        if (playerPlay.getButtonText() != t) playerPlay.setButtonText (t);
        const double len = playerLength(), pos = playerPos();
        wave.setPosition (len > 0 ? pos / len : 0.0);
        playerTime.setText (len > 0 ? clock (pos) + "  /  " + clock (len) : juce::String(), juce::dontSendNotification);
        if (playerSource == PlayerSource::None && engine.getSelectedTake() >= 0 && playerTitle.getText().isEmpty())
            playerTitle.setText ("Selected: Take " + juce::String (engine.getTakes()[engine.getSelectedTake()].number) + "  -  press Play", juce::dontSendNotification);
    }
    {
        const bool p = engine.isPreviewPlaying();
        playFileButton.setButtonText (p ? "Pause" : "Play");
        const double len = engine.getPreviewLengthSec();
        if (len > 0 && ! fileSeek.isMouseButtonDown()) fileSeek.setValue (engine.getPreviewPosSec() / len, juce::dontSendNotification);
        if (loadedPreview != juce::File())
        {
            const double pos = engine.getPreviewPosSec();
            nowPlaying.setText ((p ? juce::String ("Playing:  ") : juce::String ("Paused:  ")) + loadedPreview.getFileNameWithoutExtension()
                                  + "    " + juce::String ((int) pos / 60) + ":" + juce::String ((int) pos % 60).paddedLeft ('0', 2)
                                  + " / " + juce::String ((int) len / 60) + ":" + juce::String ((int) len % 60).paddedLeft ('0', 2), juce::dontSendNotification);
        }
        fileList.repaint();
    }
    const int active = engine.getCompareActive();
    for (int i = 0; i < AudioEngine::compareSlots; ++i)
    {
        const auto n = engine.getCompareName (i);
        const juce::String letter = juce::String::charToString ((juce::juce_wchar) ('A' + i));
        const juce::String text = n.isEmpty() ? letter + ":  (empty)" : letter + ":  " + n;
        auto& b = slotButtons[(size_t) i];
        if (b.getButtonText() != text) b.setButtonText (text);
        b.setEnabled (n.isNotEmpty());
        b.setColour (juce::TextButton::buttonColourId, i == active && n.isNotEmpty() ? Theme::gold.darker (0.3f) : Theme::bg1);
        slotClear[(size_t) i].setVisible (n.isNotEmpty());
    }
    const double len = engine.getCompareLengthSec();
    if (! compareSeek.isMouseButtonDown() && len > 0) compareSeek.setValue (engine.getComparePosSec() / len, juce::dontSendNotification);
    comparePlay.setButtonText (engine.isComparePlaying() ? "Playing..." : "Play");
}

PoolPage::~PoolPage() { engine.removeChangeListener (this); }

juce::File PoolPage::root() const { Library::songsRoot().createDirectory(); return Library::songsRoot(); }

void PoolPage::refreshAll()
{
    refreshSongs();
    takeList.updateContent();
    if (engine.getSelectedTake() >= 0) takeList.selectRow (engine.getSelectedTake(), true, true);
    takeList.repaint();
    refreshVersions();
    refreshFiles();
    repaint();   // panel titles show the open song
}

void PoolPage::refreshVersions()
{
    const int keep = versionList.getSelectedRow();
    versions = engine.getVersions (engine.getSelectedTake());
    versionList.updateContent();
    if (keep >= 0 && keep < (int) versions.size()) versionList.selectRow (keep, true, true);
    versionList.repaint();
}

void PoolPage::loadSelectedVersion()
{
    const int r = versionList.getSelectedRow();
    const int sel = engine.getSelectedTake();
    if (r < 0 || r >= (int) versions.size() || sel < 0) return;
    engine.stop();
    engine.loadVersion (sel, versions[(size_t) r]);
    engine.setFxBypass (false);
    engine.startPlayback();
    compareInfo.setText ("Playing '" + versions[(size_t) r].name + "' - open it in Sound to change it.", juce::dontSendNotification);
}

void PoolPage::renameSelectedVersion()
{
    const int r = versionList.getSelectedRow();
    if (r < 0 || r >= (int) versions.size() || versions[(size_t) r].original) return;
    const auto v = versions[(size_t) r];
    auto* w = new juce::AlertWindow ("Name this version", "", juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("name", v.name, "Name:");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, v] (int res)
    {
        const auto name = w->getTextEditorContents ("name").trim();
        if (res != 1 || name.isEmpty()) return;
        engine.renameVersion (v, name);
        refreshVersions();
    }), true);
}

void PoolPage::refreshSongs()
{
    // the songs: SpasiX Studio / Songs - plus songs from before, still straight in SpasiX Studio (never your own folders)
    songs = root().findChildFiles (juce::File::findDirectories, false);
    songs.removeIf ([] (const juce::File& f) { return f.getFileName().startsWithChar ('.') || f.getFileName().startsWith ("SpasiX Temp")
                                                     || (f.getFileName() == "Logs" && ! Library::isSongFolder (f)); });
    for (auto& f : Library::root().findChildFiles (juce::File::findDirectories, false))
    {
        const auto n = f.getFileName();
        if (n == "Songs" || n == "Exports" || n == "Logs" || n == "Crash reports" || n == "Kept exports" || n.startsWithChar ('.')) continue;
        if (Library::isSongFolder (f) && ! root().getChildFile (n).exists()) songs.add (f);
    }
    std::sort (songs.begin(), songs.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    songTakeCounts.clear();
    for (auto& f : songs) songTakeCounts.add (f.getNumberOfChildFiles (juce::File::findDirectories, "Take *"));
    songList.updateContent();
    for (int i = 0; i < songs.size(); ++i)
        if (songs[i].getFileName() == engine.getSongName()) { songList.selectRow (i, true, true); break; }
    songList.repaint();
}

void PoolPage::refreshFiles()
{
    files.clear();
    const int sel = engine.getSelectedTake();
    const auto song = engine.getSongName();
    if (sel >= 0 && sel < engine.getTakes().size())
    {
        const auto& t = engine.getTakes().getReference (sel);
        if (! t.trackFiles.isEmpty())
        {
            files.push_back ({ {}, "Header", "RECORDED  -  exactly as you played it (one file per track, kept in the song)" });
            for (int k = 0; k < t.trackFiles.size(); ++k)
                files.push_back ({ t.trackFiles[k], "Recorded", (k < t.trackNames.size() ? t.trackNames[k] : t.trackFiles[k].getFileNameWithoutExtension())
                                   + (k < t.inputs.size() && t.inputs[k] >= 0 && t.inputs[k] < 64 ? "   -   input " + juce::String (t.inputs[k] + 1) : juce::String())
                                   + (k < t.sources.size() ? "   -   " + juce::String (spasix::toString ((spasix::SourceType) t.sources[k])) : juce::String()) });
        }
        // the files you exported from this take: "Song - Take 2 (master) - date", "Song - Take 2 - Guitar - date.mp3"...
        const auto copies = duplicateCopies();
        const auto prefix = "Take " + juce::String (t.number);
        std::vector<FileRow> made;
        for (auto* dir : { &Library::masteredDir, &Library::dryDir })
            for (auto& f : Library::filesOfSong ((*dir)(), song))
            {
                if (copies.contains (f)) continue;   // an old copy of a recording, not an export
                auto title = f.getFileNameWithoutExtension().substring (juce::File::createLegalFileName (song).length() + 3);
                if (! (title.startsWith (prefix + " ") || title == prefix)) continue;
                const auto rest = title.substring (prefix.length());
                const auto kind = rest.containsIgnoreCase ("(master)") ? "Mastered" : rest.containsIgnoreCase ("(mix") || rest.containsIgnoreCase ("(with effects)") ? "Mix" : "Dry";
                juce::String label = rest.trimCharactersAtStart (" -");
                if (label.fromLastOccurrenceOf (" - ", false, false).matchesWildcard ("????-??-??*", true))
                    label = label.upToLastOccurrenceOf (" - ", false, false) + "   " + label.fromLastOccurrenceOf (" - ", false, false);
                label = label.replace ("(master)", "the finished song").replace ("(dry original)", "whole song, no effects")
                             .replace ("(mix, no mastering)", "mix, not mastered").replace ("(dry)", "").trim();
                if (label.isEmpty() || label.matchesWildcard ("????-??-??*", true)) label = "whole song  " + label;
                made.push_back ({ f, kind, label });
            }
        files.push_back ({ {}, "Header", made.empty() ? juce::String ("EXPORTS  -  none yet (Master & Export makes them)")
                                                      : juce::String ("EXPORTS  -  files you made from this take (in Exports)") });
        for (auto& m : made) files.push_back (m);
    }
    if (files.empty()) files.push_back ({ {}, "Header", "Click a take (middle) to see its recordings and exports here." });
    const int dupes = duplicateCopies().size();
    const bool showTidy = dupes > 0;
    cleanupButton.setButtonText ("Tidy up " + juce::String (dupes) + " duplicate copies (older SpasiX versions made them)");
    if (cleanupButton.isVisible() != showTidy) { cleanupButton.setVisible (showTidy); resized(); }
    fileSel = -1;
    fileList.updateContent();
    fileList.deselectAllRows();
    fileList.repaint();
}

void PoolPage::playFile (const juce::File& f) { togglePreview (f); }

void PoolPage::togglePreview (const juce::File& f)
{
    // everything plays inside SpasiX (never in another app): same button pauses and carries on
    if (f == loadedPreview && playerSource == PlayerSource::File)
    {
        engine.playPreview (! engine.isPreviewPlaying());
        return;
    }
    if (f.hasFileExtension ("mp4;mov;mkv;avi;webm")) { f.startAsProcess(); return; }   // videos open in your player
    playerTitle.setText ("Loading " + f.getFileName() + "...", juce::dontSendNotification);
    juce::Component::SafePointer<PoolPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, f]
    {
        eng->setPreviewGainDb (0.0f);   // the Pool plays files as they are
        const auto err = eng->previewFile (f);
        juce::MessageManager::callAsync ([safe, f, err]
        {
            if (safe == nullptr) return;
            if (err.isNotEmpty()) { safe->playerTitle.setText (err, juce::dontSendNotification); return; }
            safe->loadedPreview = f;
            safe->playerSource = PlayerSource::File;
            safe->wave.setSource (f);
            juce::String name = f.getFileNameWithoutExtension();
            for (auto& row : safe->files) if (row.file == f && row.label.isNotEmpty()) name = row.kind + ":  " + row.label;
            safe->playerTitle.setText (name, juce::dontSendNotification);
            if (safe->engine.getState() == AudioEngine::State::Playing) safe->engine.pause();
            safe->engine.playPreview (true);
        });
    });
}

void PoolPage::exportDryNow()
{
    if (engine.getSelectedTake() < 0 || busy) return;
    juce::Component::SafePointer<PoolPage> safePage (this);
    NameSong::ensure (engine, [safePage]
    {
        if (safePage == nullptr) return;
        ExportPlace::chooseDestination (safePage->saveChooser, [safe = safePage] (juce::File dest, bool go)
        {
            if (safe != nullptr && go) safe->exportDryTo (dest);
        });
        safePage->refreshAll();
    });
}

void PoolPage::exportDryTo (juce::File dest)
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || busy) return;
    busy = true;
    overlay.start ("Exporting the dry recording", true);
    juce::Component::SafePointer<PoolPage> safe (this);
    auto* eng = &engine;
    auto* ov = &overlay;
    juce::Thread::launch ([safe, eng, ov, sel, dest]
    {
        AudioEngine::ExportOptions o;
        o.wav = true; o.mp3 = true;
        auto prog = [ov] (float p, const juce::String& w) { ov->setProgress (p, w); return ov->keepGoing(); };
        o.what = AudioEngine::ExportOptions::What::Dry;
        auto a = eng->exportTake (sel, o, [&] (float p, const juce::String& w) { return prog (p * 0.5f, w); });
        AudioEngine::ExportResult b;
        if (a.ok)
        {
            o.what = AudioEngine::ExportOptions::What::TracksDry;
            b = eng->exportTake (sel, o, [&] (float p, const juce::String& w) { return prog (0.5f + p * 0.5f, w); });
        }
        juce::String copied;
        if (a.ok && b.ok && dest.isDirectory())
        {
            auto all = a.files;
            all.addArray (b.files);
            copied = ExportPlace::copyTo (all, dest);
        }
        juce::MessageManager::callAsync ([safe, a, b, copied]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            juce::String t;
            for (auto& f : a.files) t << f.getFileName() << "\n";
            for (auto& f : b.files) t << f.getFileName() << "\n";
            if (copied.isNotEmpty()) t << copied << "\n";
            safe->overlay.finish (a.ok && b.ok, a.ok && b.ok ? t + "The whole dry song + every track on its own, no effects." : (a.ok ? b.message : a.message));
            safe->showExports = true;
            safe->refreshFiles();
        });
    });
}

void PoolPage::copyWavsForClaude()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || busy) return;
    busy = true;
    overlay.start ("Report for Claude", false, true);
    juce::Component::SafePointer<PoolPage> safe (this);
    auto* eng = &engine;
    // on the message thread (it reads the engine's take list), after the overlay has shown
    juce::Timer::callAfterDelay (60, [safe, eng, sel]
    {
        if (safe == nullptr) return;
        juce::String info;
        const auto zip = eng->writeClaudePack (sel, info);
        safe->busy = false;
        if (! zip.existsAsFile()) { safe->overlay.finish (false, info); return; }
        safe->overlay.finish (true, info + "\n\nEverything about this take: the tracks exactly as recorded, the logs with times, and your setup.\n"
                                    "The folder opens now: drag this ONE zip into the Claude chat (too big? Dropbox / Google Drive link).", false);
        zip.revealToUser();
    });
}

void PoolPage::makeClaudeFile()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || busy) return;
    const auto dry = engine.dryOriginals (sel);
    if (dry.isEmpty()) { overlay.start ("Small file for Claude", false, true); overlay.finish (false, "This take has no recorded tracks (an imported song). Pick a take you recorded."); return; }
    juce::File vocal, guitar;
    for (auto& f : dry) if (! vocal.existsAsFile() && f.getFileName().containsIgnoreCase ("vocal")) vocal = f;
    for (auto& f : dry) if (f != vocal && ! guitar.existsAsFile()) guitar = f;
    if (! vocal.existsAsFile()) { vocal = guitar; guitar = juce::File(); }
    const auto& t = engine.getTakes()[sel];
    Library::exportsRoot().getChildFile ("For Claude").createDirectory();
    const auto out = Library::exportsRoot().getChildFile ("For Claude").getChildFile (juce::File::createLegalFileName (engine.getSongName() + " - Take " + juce::String (t.number) + " - for Claude - "
                                                                                     + Library::dateStamp()) + ".mp3");
    busy = true;
    overlay.start ("Making a small file for Claude", false, true);
    juce::Component::SafePointer<PoolPage> safe (this);
    juce::Thread::launch ([safe, vocal, guitar, out]
    {
        const auto err = VideoTools::encodeAnalysisPack (vocal, guitar, out);
        juce::MessageManager::callAsync ([safe, err, out, stereo = guitar.existsAsFile()]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            if (err.isNotEmpty() || ! out.existsAsFile()) { safe->overlay.finish (false, err.isNotEmpty() ? err : juce::String ("The file was not written.")); return; }
            const auto mb = juce::String ((double) out.getSize() / (1024.0 * 1024.0), 1);
            safe->overlay.finish (true, out.getFileName() + "  (" + mb + " MB)\n"
                                  + (stereo ? "Vocal on the left, guitar on the right - dry, exactly as recorded.\n" : "Dry, exactly as recorded.\n")
                                  + "The folder opens now: drag this ONE file into the Claude chat.", false);
            out.revealToUser();
            safe->showExports = true;
            safe->exportsTab.setToggleState (true, juce::dontSendNotification);
            safe->refreshFiles();
        });
    });
}

void PoolPage::newSong()
{
    auto* w = new juce::AlertWindow ("New song", "Name your new song. Your current song stays in the Pool.", juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("name", "", "Song name:");
    w->addButton ("Create", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
    {
        const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
        if (r != 1 || name.isEmpty()) return;
        engine.stop();
        if (engine.consumeMixDirty()) engine.autosaveMix();
        root().getChildFile (name).createDirectory();
        engine.setSongName (name);
        refreshAll();
    }), true);
}

void PoolPage::renameSong()
{
    const int r = songList.getSelectedRow();
    if (r < 0 || r >= songs.size()) return;
    const auto old = songs[r];
    auto* w = new juce::AlertWindow ("Rename song", "New name for '" + old.getFileName() + "':", juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("name", old.getFileName(), "Song name:");
    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, old] (int res)
    {
        const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
        if (res != 1 || name.isEmpty() || name == old.getFileName()) return;
        const auto target = old.getSiblingFile (name);
        if (target.exists()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Rename", "A song called '" + name + "' already exists."); return; }
        const bool wasOpen = old.getFileName() == engine.getSongName();
        engine.stop();
        if (wasOpen) { engine.saveMix(); engine.setSongName (juce::String ("SpasiX Temp ") + juce::String (juce::Random::getSystemRandom().nextInt())); }
        const bool ok = old.moveFileTo (target);
        if (wasOpen) { root().getChildFile (engine.getSongName()).deleteRecursively(); engine.setSongName (ok ? name : old.getFileName()); }
        if (! ok) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Rename", "Couldn't rename - is a file from this song open in another app?");
        refreshAll();
    }), true);
}

void PoolPage::deleteSong()
{
    const int r = songList.getSelectedRow();
    if (r < 0 || r >= songs.size()) return;
    const auto f = songs[r];
    const bool isOpen = f.getFileName() == engine.getSongName();
    Theme::confirm ("Delete '" + f.getFileName() + "'?", "It moves to SpasiX Studio > Songs > .Recently deleted songs (nothing is lost).\nYour exports stay in Documents > SpasiX Studio > Exports."
                    + juce::String (isOpen ? "\n\nIt's the open song: SpasiX opens your other song (or a new empty one) first." : ""),
                    "Delete", [this, f, isOpen]
    {
        if (isOpen)
        {
            engine.stop();
            engine.consumeMixDirty();   // nothing to save for a song that is going away
            juce::String other;
            for (auto& s : songs) if (s != f) { other = s.getFileName(); break; }
            if (other.isEmpty())
            {
                other = "My Song";
                for (int n = 2; other == f.getFileName() || root().getChildFile (other).exists(); ++n) other = "My Song " + juce::String (n);
                root().getChildFile (other).createDirectory();
            }
            engine.setSongName (other);
        }
        // exports from before (inside an old song folder) stay: they move to Exports / Older exports before the song goes
        if (auto ex = f.getChildFile ("Exports"); ex.isDirectory() && ex.getNumberOfChildFiles (juce::File::findFiles, "*") + ex.getNumberOfChildFiles (juce::File::findDirectories, "*") > 0)
        {
            auto kept = Library::exportsRoot().getChildFile ("Older exports").getChildFile (f.getFileName());
            Library::exportsRoot().getChildFile ("Older exports").createDirectory();
            for (int n = 2; kept.exists(); ++n) kept = Library::exportsRoot().getChildFile ("Older exports").getChildFile (f.getFileName() + " (" + juce::String (n) + ")");
            kept.getParentDirectory().createDirectory();
            if (! ex.moveFileTo (kept) && ! ex.copyDirectoryTo (kept)) return;   // never lose an export
        }
        {
            // never really deleted: SpasiX Studio > Songs > .Recently deleted songs
            auto bin = Library::songsRoot().getChildFile (".Recently deleted songs");
            bin.createDirectory();
            auto dest = bin.getChildFile (f.getFileName() + " - " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S"));
            if (! f.moveFileTo (dest) && ! (f.copyDirectoryTo (dest) && f.deleteRecursively())) return;
        }
        refreshAll();
    });
}

void PoolPage::deleteTake()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size()) return;
    const auto t = engine.getTakes()[sel];
    Theme::confirm ("Delete Take " + juce::String (t.number) + "?", "It moves to 'Recently deleted' - press Ctrl+Z (Undo) to bring it back.\nA copy of its recordings always stays in SpasiX Studio > Backup of recordings.",
                    "Delete", [this, sel]
    {
        engine.deleteTake (sel);
        refreshAll();
    });
}

bool PoolPage::shouldDropFilesWhenDraggedExternally (const juce::DragAndDropTarget::SourceDetails& d, juce::StringArray& out, bool& canMove)
{
    const auto s = d.description.toString();
    if (! s.startsWith ("poolfile:")) return false;
    out.add (s.fromFirstOccurrenceOf ("poolfile:", false, false));
    canMove = false;   // always a copy - your files stay in SpasiX
    return true;
}

// ============================================================== import

namespace
{
    bool isAudioOrVideo (const juce::File& f)
    {
        return f.hasFileExtension ("wav;mp3;flac;aif;aiff;ogg;m4a;wma") || VideoTools::isVideo (f);
    }

    juce::File importTemp()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SpasiX import");
    }

    /** Unzips into a fresh temp folder; returns the audio / video inside (and remembers old take folders). */
    void unzipInto (const juce::File& zip, juce::Array<juce::File>& audio, juce::Array<juce::File>& takeDirs)
    {
        juce::ZipFile z (zip);
        auto dest = importTemp().getChildFile (zip.getFileNameWithoutExtension() + " " + juce::String (juce::Random::getSystemRandom().nextInt (99999)));
        dest.createDirectory();
        z.uncompressTo (dest, true);
        for (auto& d : dest.findChildFiles (juce::File::findDirectories, true, "Take *")) takeDirs.add (d);
        if (takeDirs.isEmpty())
            for (auto& f : dest.findChildFiles (juce::File::findFiles, true)) if (isAudioOrVideo (f) && ! f.getFileName().startsWith ("._")) audio.add (f);
    }

    juce::String guessRole (const juce::File& f) { return PartGuess::fromName (f); }

    /** "My Song - Take 3 - Lead Vocal.wav" -> 3 (0 when the name has no take number). */
    int takeNumberIn (const juce::File& f)
    {
        const auto n = f.getFileNameWithoutExtension().toLowerCase();
        for (int i = n.indexOf ("take"); i >= 0; i = n.indexOf (i + 1, "take"))
        {
            int k = i + 4;
            while (k < n.length() && (n[k] == ' ' || n[k] == '_' || n[k] == '-' || n[k] == '#')) ++k;
            if (k < n.length() && juce::CharacterFunctions::isDigit (n[k])) return n.substring (k).getIntValue();
        }
        return 0;
    }
}

void PoolPage::chooseImport()
{
    importChooser = std::make_unique<juce::FileChooser> ("Import into '" + engine.getSongName() + "' - audio, video, a folder or a .zip",
                                                         juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"),
                                                         "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;*.zip;" + VideoTools::videoWildcard());
    juce::Component::SafePointer<PoolPage> safe (this);
    importChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                    | juce::FileBrowserComponent::canSelectDirectories | juce::FileBrowserComponent::canSelectMultipleItems,
                                [safe] (const juce::FileChooser& fc)
    {
        if (safe != nullptr && ! fc.getResults().isEmpty()) safe->importFiles (fc.getResults());
    });
}

void PoolPage::filesDropped (const juce::StringArray& paths, int, int)
{
    dropHover = false;
    repaint();
    juce::Array<juce::File> picked;
    for (auto& p : paths) picked.add (juce::File (p));
    importFiles (picked);
}

void PoolPage::paintOverChildren (juce::Graphics& g)
{
    if (! dropHover) return;
    auto r = getLocalBounds().reduced (8).toFloat();
    g.setColour (Theme::bg0.withAlpha (0.75f));
    g.fillRoundedRectangle (r, 14.0f);
    g.setColour (Theme::gold);
    g.drawRoundedRectangle (r.reduced (2), 14.0f, 3.0f);
    g.setFont (Theme::font (30.0f, true));
    g.drawText ("Drop here to import into '" + engine.getSongName() + "'", r, juce::Justification::centred);
}

void PoolPage::importFiles (juce::Array<juce::File> picked)
{
    juce::Array<juce::File> audio, takeDirs;
    juce::StringArray problems;
    for (auto f : picked)
    {
        // Windows lets you click INTO a .zip in the file window - that file doesn't really exist: open the zip itself
        if (! f.exists())
        {
            auto path = f.getFullPathName();
            const int z = path.toLowerCase().indexOf (".zip");
            if (z > 0 && juce::File (path.substring (0, z + 4)).existsAsFile()) f = juce::File (path.substring (0, z + 4));
            else { problems.add (f.getFileName() + " - not found"); continue; }
        }
        if (f.isDirectory())
        {
            auto takes = f.findChildFiles (juce::File::findDirectories, false, "Take *");
            if (f.getFileName().startsWith ("Take ")) takes.add (f);
            if (! takes.isEmpty()) { takeDirs.addArray (takes); continue; }    // an old song folder: bring its takes
            for (auto& c : f.findChildFiles (juce::File::findFiles, true))
                if (c.hasFileExtension ("zip")) unzipInto (c, audio, takeDirs);
                else if (isAudioOrVideo (c)) audio.add (c);
        }
        else if (f.hasFileExtension ("zip")) unzipInto (f, audio, takeDirs);
        else if (isAudioOrVideo (f)) audio.add (f);
        else problems.add (f.getFileName() + " - not a sound or video file");
    }

    juce::String done;
    if (! takeDirs.isEmpty())
    {
        const int n = copyOldTakes (takeDirs);
        done << n << (n == 1 ? " take" : " takes") << " brought in with their dry tracks.\n";
    }
    if (audio.isEmpty())
    {
        refreshAll();
        if (done.isEmpty()) done = "Nothing to import was found." + juce::String (problems.isEmpty() ? "" : "\n\n" + problems.joinIntoString ("\n"));
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Import", done);
        return;
    }
    audio.sort();
    while (audio.size() > 16) audio.removeLast();

    // what are these files? one question, sensible answers already picked
    int masters = 0;
    for (auto& f : audio) if (guessRole (f).startsWith ("Full song")) ++masters;
    std::map<int, int> perTake;
    for (auto& f : audio) if (const int n = takeNumberIn (f); n > 0) ++perTake[n];
    const bool severalTakes = perTake.size() >= 2;
    const juce::StringArray kinds { "Dry recordings of ONE performance - one new take, each file its own track",
                                    "Finished songs / masters - each file becomes its own take (play, compare, re-master)",
                                    "Finished songs / masters - just keep them in this song's Exports",
                                    "Dry recordings of SEVERAL takes - rebuilt take by take from the names (Take 2, Take 3...)" };
    auto* w = new juce::AlertWindow ("Import " + juce::String (audio.size()) + (audio.size() == 1 ? " file" : " files") + " into '" + engine.getSongName() + "'",
                                     "What are these files? (SpasiX already guessed from the names.)\n\n"
                                     + [&audio] { juce::StringArray n; for (int i = 0; i < juce::jmin (8, audio.size()); ++i) n.add (audio[i].getFileName()); return n.joinIntoString ("\n"); }()
                                     + (audio.size() > 8 ? "\n..." : ""),
                                     juce::MessageBoxIconType::QuestionIcon);
    w->addComboBox ("kind", kinds, "These files are:");
    if (auto* cb = w->getComboBoxComponent ("kind")) cb->setSelectedItemIndex (severalTakes && masters * 2 < audio.size() ? 3 : masters * 2 >= audio.size() ? 1 : 0);
    const juce::StringArray roleNames = PartGuess::names();
    const int nRoles = juce::jmin (8, audio.size());
    for (int i = 0; i < nRoles; ++i)
    {
        w->addComboBox ("r" + juce::String (i), roleNames, "Track: " + audio[i].getFileName());
        if (auto* cb = w->getComboBoxComponent ("r" + juce::String (i)))
        {
            auto role = guessRole (audio[i]);
            cb->setSelectedItemIndex (juce::jmax (0, roleNames.indexOf (role)));
        }
    }
    w->addButton ("Import", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<PoolPage> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, audio, nRoles] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const int kind = w->getComboBoxComponent ("kind") != nullptr ? w->getComboBoxComponent ("kind")->getSelectedItemIndex() : 0;
        juce::StringArray roles;
        for (int i = 0; i < audio.size(); ++i)
        {
            auto* cb = i < nRoles ? w->getComboBoxComponent ("r" + juce::String (i)) : nullptr;
            roles.add (cb != nullptr ? cb->getText() : juce::String ("Instrument"));
        }
        safe->importAs (audio, kind, roles);
    }), true);
}

void PoolPage::importAs (const juce::Array<juce::File>& audio, int kind, const juce::StringArray& roles)
{
    engine.stop();
    juce::MouseCursor::showWaitCursor();
    juce::StringArray errors;
    juce::String what;
    if (kind == 0)
    {
        // one performance: the tracks must not be "Full song" or they won't get their own presets
        juce::StringArray rr (roles);
        if (audio.size() > 1) for (auto& s : rr) if (s.startsWith ("Full song")) s = "Instrument";
        if (auto err = engine.importAudioAsTake (audio, rr); err.isNotEmpty()) errors.add (err);
        else what = "1 new take with " + juce::String (audio.size()) + (audio.size() == 1 ? " track." : " tracks.");
    }
    else if (kind == 1)
    {
        int ok = 0;
        for (auto& f : audio)
            if (auto err = engine.importAudioAsTake ({ f }, { "Full song (stereo)" }); err.isNotEmpty()) errors.add (err); else ++ok;
        what = juce::String (ok) + (ok == 1 ? " new take" : " new takes") + " - one per song.";
    }
    else if (kind == 3)
    {
        std::map<int, juce::Array<juce::File>> groups;
        for (auto& f : audio) groups[takeNumberIn (f)].add (f);
        juce::StringArray made;
        for (auto& [n, list] : groups)
        {
            juce::StringArray rr;
            for (auto& f : list) { auto g = guessRole (f); rr.add (list.size() > 1 && g.startsWith ("Full song") ? juce::String ("Instrument") : g); }
            if (auto err = engine.importAudioAsTake (list, rr, n); err.isNotEmpty()) { errors.add (err); continue; }
            const int sel = engine.getSelectedTake();
            const int now = sel >= 0 && sel < engine.getTakes().size() ? engine.getTakes()[sel].number : 0;
            made.add ((n > 0 ? "Take " + juce::String (n) : juce::String ("Files without a take number")) + "  ->  Take " + juce::String (now)
                      + "  (" + juce::String (list.size()) + (list.size() == 1 ? " track)" : " tracks)"));
        }
        what = juce::String (made.size()) + (made.size() == 1 ? " take" : " takes") + " rebuilt:\n" + made.joinIntoString ("\n");
    }
    else
    {
        auto dir = engine.getSongFolder().getChildFile ("Imported");
        dir.createDirectory();
        int ok = 0;
        for (auto& f : audio)
        {
            auto dest = dir.getChildFile (f.getFileName());
            for (int n = 2; dest.exists(); ++n) dest = dir.getChildFile (f.getFileNameWithoutExtension() + " (" + juce::String (n) + ")" + f.getFileExtension());   // never overwrite
            if (f.copyFileTo (dest)) ++ok; else errors.add ("Could not copy " + f.getFileName());
        }
        what = juce::String (ok) + (ok == 1 ? " file" : " files") + " in Exports > Imported.";
        showExports = true;
        exportsTab.setToggleState (true, juce::dontSendNotification);
        dryTab.setToggleState (false, juce::dontSendNotification);
    }
    juce::MouseCursor::hideWaitCursor();
    importTemp().deleteRecursively();
    refreshAll();
    juce::String msg = what.isNotEmpty() ? "Imported: " + what : juce::String();
    if (! errors.isEmpty()) msg << (msg.isEmpty() ? "" : "\n\n") << "Problems:\n" << errors.joinIntoString ("\n");
    juce::AlertWindow::showMessageBoxAsync (errors.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Import", msg);
}

int PoolPage::copyOldTakes (const juce::Array<juce::File>& takeDirs)
{
    engine.stop();
    auto song = engine.getSongFolder();
    song.createDirectory();
    int copied = 0;
    for (auto& d : takeDirs)
    {
        if (d.getParentDirectory() == song) continue;   // already in this song
        if (d.findChildFiles (juce::File::findFiles, true, "*.wav").isEmpty()) continue;
        int number = 1;
        while (song.getChildFile ("Take " + juce::String (number)).exists()) ++number;
        if (d.copyDirectoryTo (song.getChildFile ("Take " + juce::String (number)))) ++copied;
    }
    engine.scanTakesOnDisk();
    return copied;
}

void PoolPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, songPanel.toFloat(), "1   Songs", Theme::violet);
    Theme::drawPanel (g, takePanel.toFloat(), "2   Takes of '" + engine.getSongName() + "'", Theme::magenta);
    {
        const int sel = engine.getSelectedTake();
        const juce::String t = sel >= 0 && sel < engine.getTakes().size() ? "3   Files of Take " + juce::String (engine.getTakes()[sel].number) : juce::String ("3   Files");
        Theme::drawPanel (g, filePanel.toFloat(), t + "  -  double-click to hear, drag out to share", Theme::gold);
    }
    Theme::drawPanel (g, playerPanel.toFloat(), {}, Theme::violet);
    if (compareToggle.getToggleState()) Theme::drawPanel (g, comparePanel.toFloat(), "Compare versions - same moment, same loudness", Theme::cyan);
}

void PoolPage::resized()
{
    auto r = getLocalBounds().reduced (16, 10);
    {
        auto top = r.removeFromTop (32);
        compareToggle.setBounds (top.removeFromRight (280).reduced (0, 1));
        top.removeFromRight (10);
        hint.setBounds (top);
    }
    r.removeFromTop (6);
    const bool showCompare = compareToggle.getToggleState();
    for (auto* c : std::initializer_list<juce::Component*> { &addTake, &addFile, &comparePlay, &compareStop, &compareSeek, &levelMatch, &compareInfo })
        c->setVisible (showCompare);
    for (int i = 0; i < AudioEngine::compareSlots; ++i) { slotButtons[(size_t) i].setVisible (showCompare); slotClear[(size_t) i].setVisible (showCompare); }
    comparePanel = showCompare ? r.removeFromBottom (170) : juce::Rectangle<int>();
    if (showCompare) r.removeFromBottom (10);
    {
        auto p = comparePanel.reduced (14, 10).withTrimmedTop (30);
        auto top = p.removeFromTop (34);
        addTake.setBounds (top.removeFromLeft (200)); top.removeFromLeft (8);
        addFile.setBounds (top.removeFromLeft (200)); top.removeFromLeft (16);
        comparePlay.setBounds (top.removeFromLeft (110)); top.removeFromLeft (8);
        compareStop.setBounds (top.removeFromLeft (90)); top.removeFromLeft (16);
        levelMatch.setBounds (top.removeFromLeft (290)); top.removeFromLeft (8);
        compareInfo.setBounds (top);
        p.removeFromTop (8);
        auto slots = p.removeFromTop (38);
        const int sw = slots.getWidth() / AudioEngine::compareSlots;
        for (int i = 0; i < AudioEngine::compareSlots; ++i)
        {
            auto s = slots.removeFromLeft (sw).withTrimmedRight (8);
            slotClear[(size_t) i].setBounds (s.removeFromRight (30).reduced (0, 4));
            s.removeFromRight (4);
            slotButtons[(size_t) i].setBounds (s);
        }
        p.removeFromTop (6);
        compareSeek.setBounds (p.removeFromTop (26));
    }
    // the player along the whole bottom
    playerPanel = r.removeFromBottom (96);
    r.removeFromBottom (10);
    {
        auto p = playerPanel.reduced (14, 10);
        auto top = p.removeFromTop (24);
        playerTime.setBounds (top.removeFromRight (160));
        playerTitle.setBounds (top);
        p.removeFromTop (6);
        auto b = p;
        playerStart.setBounds (b.removeFromLeft (150).reduced (0, 4)); b.removeFromLeft (8);
        playerBack.setBounds (b.removeFromLeft (84).reduced (0, 4)); b.removeFromLeft (6);
        playerPlay.setBounds (b.removeFromLeft (130).reduced (0, 2)); b.removeFromLeft (6);
        playerFwd.setBounds (b.removeFromLeft (84).reduced (0, 4)); b.removeFromLeft (14);
        wave.setBounds (b);
    }
    const int w = r.getWidth();
    songPanel = r.removeFromLeft (w * 22 / 100).withTrimmedRight (6);
    takePanel = r.removeFromLeft (w * 34 / 100).withTrimmedLeft (6).withTrimmedRight (6);
    filePanel = r.withTrimmedLeft (6);
    versionPanel = {};

    auto buttonRow = [] (juce::Rectangle<int> row, std::initializer_list<juce::Component*> buttons)
    {
        const int bw = (row.getWidth() - 8 * ((int) buttons.size() - 1)) / (int) buttons.size();
        for (auto* b : buttons) { b->setBounds (row.removeFromLeft (bw)); row.removeFromLeft (8); }
    };
    {
        auto p = songPanel.reduced (12, 10).withTrimmedTop (30);
        buttonRow (p.removeFromBottom (34), { &openSong, &renameSongButton, &deleteSongButton });
        p.removeFromBottom (6);
        buttonRow (p.removeFromBottom (34), { &newSongButton });
        p.removeFromBottom (8);
        songList.setBounds (p);
    }
    {
        auto p = takePanel.reduced (12, 10).withTrimmedTop (30);
        importButton.setBounds (p.removeFromTop (36));
        p.removeFromTop (8);
        buttonRow (p.removeFromBottom (34), { &openTake, &exportDry, &deleteTakeButton });
        p.removeFromBottom (6);
        buttonRow (p.removeFromBottom (34), { &playTake, &continueTake, &versionsButton });
        p.removeFromBottom (8);
        takeList.setBounds (p);
    }
    {
        auto p = filePanel.reduced (12, 10).withTrimmedTop (30);
        buttonRow (p.removeFromBottom (34), { &showFile, &forClaudeWav, &forClaude });
        p.removeFromBottom (6);
        if (cleanupButton.isVisible()) { cleanupButton.setBounds (p.removeFromBottom (32)); p.removeFromBottom (6); }
        fileList.setBounds (p);
    }
    overlay.setBounds (getLocalBounds());
}
