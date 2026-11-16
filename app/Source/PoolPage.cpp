#include "PoolPage.h"
#include "ExportPlace.h"
#include "VideoTools.h"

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
        g.drawText (juce::String (takes) + " take" + (takes == 1 ? "" : "s") + "   -   " + f.getLastModificationTime().formatted ("%d %b %Y %H:%M"),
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
        for (auto& st : t.stems) if (t.trackFiles.isEmpty() && (st.group == "song" || st.group == "import")) { title = st.name; break; }
        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        g.drawText (title, 14, 4, w - 20, 20, juce::Justification::centredLeft, true);
        juce::String sub = clock (t.lengthSec) + "   -   " + t.recorded.formatted ("%d %b %H:%M");
        if (! t.trackNames.isEmpty()) sub << "   -   " << t.trackNames.joinIntoString (", ");
        if (t.exported) sub << "   -   exported";
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.5f));
        g.drawText (sub, 14, 24, w - 20, h - 28, juce::Justification::topLeft, true);
    };
    takeModel.clicked = [this] (int r) { if (r != engine.getSelectedTake()) { engine.stop(); engine.selectTake (r); } refreshVersions(); refreshFiles(); };
    takeModel.doubleClicked = [this] (int r) { engine.selectTake (r); if (onOpenTake) onOpenTake(); };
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
        rowBackground (g, w, h, sel, false);
        g.setColour (f.kind == "Master" ? Theme::gold : f.kind == "Dry original" || f.kind == "Dry export" ? Theme::cyan
                     : f.kind == "Cleaned" ? Theme::green : f.kind == "Export" ? Theme::goldDeep : Theme::magenta);
        if (f.file == loadedPreview && engine.isPreviewPlaying())
        {
            g.setColour (Theme::green);
            g.fillEllipse (4.0f, (float) h * 0.5f - 4.0f, 8.0f, 8.0f);
            g.setColour (Theme::cyan);
        }
        g.setFont (Theme::font (10.5f, true));
        g.drawText (f.kind.toUpperCase(), 12, 0, 80, h, juce::Justification::centredLeft);
        g.setColour (Theme::text);
        g.setFont (Theme::font (13.0f, true));
        g.drawText (f.file.getFileName(), 94, 0, w - 170, h, juce::Justification::centredLeft, true);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.0f));
        g.drawText (juce::File::descriptionOfSizeInBytes (f.file.getSize()), w - 76, 0, 70, h, juce::Justification::centredRight);
    };
    fileModel.clicked = [this] (int r) { fileSel = r; };
    fileModel.doubleClicked = [this] (int r) { if (r >= 0 && r < (int) files.size()) playFile (files[(size_t) r].file); };
    fileModel.drag = [this] (int r) { return r >= 0 && r < (int) files.size() ? juce::var ("poolfile:" + files[(size_t) r].file.getFullPathName()) : juce::var(); };
    fileList.setModel (&fileModel);
    fileList.setRowHeight (34);

    for (auto* l : { &songList, &takeList, &fileList })
        l->setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    newSongButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    newSongButton.onClick = [this] { newSong(); };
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
    forClaude.onClick = [this] { makeClaudeFile(); };
    addAndMakeVisible (forClaude);
    for (auto* t : { &dryTab, &exportsTab })
    {
        t->setClickingTogglesState (true);
        t->setRadioGroupId (771);
        t->setColour (juce::TextButton::buttonOnColourId, Theme::violet.darker (0.2f));
    }
    dryTab.setToggleState (true, juce::dontSendNotification);
    dryTab.onClick = [this] { showExports = false; refreshFiles(); };
    exportsTab.onClick = [this] { showExports = true; refreshFiles(); };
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
        else if (! showExports && engine.getDryFolder().isDirectory()) engine.getDryFolder().startAsProcess();
        else (engine.getSongFolder().getChildFile ("Exports")).revealToUser();
    };

    hint.setFont (Theme::font (13.0f));
    hint.setColour (juce::Label::textColourId, Theme::textDim);
    hint.setJustificationType (juce::Justification::centredLeft);
    hint.setText ("Every REC makes a NEW take - earlier takes are never overwritten. Double-click a take to open it, "
                  "double-click a file to play it, drag a file out to your desktop, Cubase or WhatsApp.", juce::dontSendNotification);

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

    engine.addChangeListener (this);
    startTimerHz (10);
}

int PoolPage::freeSlot() const
{
    for (int i = 0; i < AudioEngine::compareSlots; ++i) if (engine.getCompareName (i).isEmpty()) return i;
    return engine.getCompareActive();   // all full: replace the one you're on
}

void PoolPage::addFileToCompare()
{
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
    playTake.setButtonText (engine.getState() == AudioEngine::State::Playing ? "Pause" : "Play");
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

juce::File PoolPage::root() const { return engine.getSongFolder().getParentDirectory(); }

void PoolPage::refreshAll()
{
    refreshSongs();
    takeList.updateContent();
    if (engine.getSelectedTake() >= 0) takeList.selectRow (engine.getSelectedTake(), true, true);
    takeList.repaint();
    refreshVersions();
    refreshFiles();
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
    songs = root().findChildFiles (juce::File::findDirectories, false);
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
    if (sel >= 0 && sel < engine.getTakes().size())
    {
        const auto& t = engine.getTakes().getReference (sel);
        if (! showExports)
        {
            // the dry recordings, always saved as recorded (and the cleaned copies, if you cleaned the take)
            const bool cleaned = engine.hasOriginalsBackup (sel);
            for (auto& f : engine.dryOriginals (sel)) files.push_back ({ f, "Dry original" });
            if (cleaned) for (auto& f : t.trackFiles) files.push_back ({ f, "Cleaned" });
            for (auto& st : t.stems) if (st.file.existsAsFile()) files.push_back ({ st.file, st.group == "vocals" ? juce::String ("AI vocal") : juce::String ("Backing") });
        }
    }
    if (showExports)
    {
        auto exports = engine.getSongFolder().getChildFile ("Exports").findChildFiles (juce::File::findFiles, true);   // Mastered / Dry / ... folders
        exports.removeIf ([] (const juce::File& f) { return f.getFileName().startsWithChar ('.') || f.hasFileExtension ("json"); });
        std::sort (exports.begin(), exports.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        for (auto& f : exports)
        {
            const auto n = f.getFileName();
            const auto folder = f.getParentDirectory().getFileName();
            files.push_back ({ f, folder == "Dry" || folder == "Dry tracks" || n.contains ("(dry") ? juce::String ("Dry export")
                                  : folder == "Mastered" || n.contains ("(master)") ? juce::String ("Master")
                                  : folder == "Exports" ? juce::String ("Export") : folder });
        }
    }
    fileSel = -1;
    fileList.updateContent();
    fileList.deselectAllRows();
    fileList.repaint();
}

void PoolPage::playFile (const juce::File& f) { togglePreview (f); }

void PoolPage::togglePreview (const juce::File& f)
{
    // everything plays inside SpasiX (never in another app): same button pauses and carries on
    if (f == loadedPreview)
    {
        engine.playPreview (! engine.isPreviewPlaying());
        return;
    }
    if (f.hasFileExtension ("mp4;mov;mkv;avi;webm")) { f.startAsProcess(); return; }   // videos open in your player
    nowPlaying.setText ("Loading " + f.getFileName() + "...", juce::dontSendNotification);
    juce::Component::SafePointer<PoolPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, f]
    {
        const auto err = eng->previewFile (f);
        juce::MessageManager::callAsync ([safe, f, err]
        {
            if (safe == nullptr) return;
            if (err.isNotEmpty()) { safe->nowPlaying.setText (err, juce::dontSendNotification); return; }
            safe->loadedPreview = f;
            safe->engine.playPreview (true);
        });
    });
}

void PoolPage::exportDryNow()
{
    if (engine.getSelectedTake() < 0 || busy) return;
    juce::Component::SafePointer<PoolPage> safePage (this);
    ExportPlace::chooseDestination (saveChooser, [safe = safePage] (juce::File dest, bool go)
    {
        if (safe != nullptr && go) safe->exportDryTo (dest);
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
    const auto out = engine.getSongFolder().getChildFile ("Exports")
                         .getChildFile (juce::File::createLegalFileName (engine.getSongName() + " - Take " + juce::String (t.number) + " - for Claude.mp3"));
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
    if (f.getFileName() == engine.getSongName())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Delete song", "This song is open. Open or create another song first, then delete this one.");
        return;
    }
    Theme::confirm ("Delete '" + f.getFileName() + "'?", "Every take, AI part and export of this song will be removed from your computer. This can't be undone.",
                    "Delete", [this, f] { f.deleteRecursively(); refreshAll(); });
}

void PoolPage::deleteTake()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size()) return;
    const auto t = engine.getTakes()[sel];
    Theme::confirm ("Delete Take " + juce::String (t.number) + "?", "The recording, its AI parts and analysis will be removed from your computer. This can't be undone.",
                    "Delete", [this, folder = t.folder]
    {
        engine.stop();
        folder.deleteRecursively();
        engine.scanTakesOnDisk();
        if (engine.getTakes().size() > 0) engine.selectTake (engine.getTakes().size() - 1);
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

void PoolPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, songPanel.toFloat(), "Songs", Theme::violet);
    Theme::drawPanel (g, takePanel.toFloat(), "Takes of '" + engine.getSongName() + "'", Theme::magenta);
    Theme::drawPanel (g, versionPanel.toFloat(), "Versions of this take - every sound you tried", Theme::green);
    Theme::drawPanel (g, filePanel.toFloat(), "Files - play here, or drag out", Theme::gold);
    Theme::drawPanel (g, comparePanel.toFloat(), "Compare versions - same moment, same loudness", Theme::cyan);
}

void PoolPage::resized()
{
    auto r = getLocalBounds().reduced (16, 10);
    hint.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);
    comparePanel = r.removeFromBottom (170);
    r.removeFromBottom (10);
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
    const int w = r.getWidth();
    songPanel = r.removeFromLeft (w * 20 / 100).withTrimmedRight (6);
    takePanel = r.removeFromLeft (w * 24 / 100).withTrimmedLeft (6).withTrimmedRight (6);
    versionPanel = r.removeFromLeft (w * 30 / 100).withTrimmedLeft (6).withTrimmedRight (6);
    filePanel = r.withTrimmedLeft (6);

    auto layout = [] (juce::Rectangle<int> panel, juce::ListBox& list, std::initializer_list<juce::TextButton*> buttons)
    {
        auto p = panel.reduced (12, 10).withTrimmedTop (30);
        auto row = p.removeFromBottom (34);
        const int bw = (row.getWidth() - 8 * ((int) buttons.size() - 1)) / (int) buttons.size();
        for (auto* b : buttons) { b->setBounds (row.removeFromLeft (bw)); row.removeFromLeft (8); }
        p.removeFromBottom (8);
        list.setBounds (p);
    };
    layout (songPanel, songList, { &newSongButton, &openSong, &renameSongButton, &deleteSongButton });
    layout (takePanel, takeList, { &playTake, &openTake, &exportDry, &deleteTakeButton });
    takeFolder.setVisible (false);
    {
        // tabs: the dry recordings | the exports; a player under the list
        auto p = filePanel.reduced (12, 10).withTrimmedTop (30);
        auto tabs = p.removeFromTop (30);
        dryTab.setBounds (tabs.removeFromLeft (tabs.getWidth() / 2).reduced (2, 0));
        exportsTab.setBounds (tabs.reduced (2, 0));
        p.removeFromTop (6);
        forClaude.setBounds (p.removeFromBottom (34));
        p.removeFromBottom (6);
        auto row = p.removeFromBottom (34);
        playFileButton.setBounds (row.removeFromLeft ((row.getWidth() - 8) / 2));
        row.removeFromLeft (8);
        showFile.setBounds (row);
        p.removeFromBottom (6);
        fileSeek.setBounds (p.removeFromBottom (22));
        nowPlaying.setBounds (p.removeFromBottom (20));
        p.removeFromBottom (4);
        fileList.setBounds (p);
    }
    overlay.setBounds (getLocalBounds());
    {
        // two rows of buttons under the versions
        auto p = versionPanel.reduced (12, 10).withTrimmedTop (30);
        auto row2 = p.removeFromBottom (34);
        p.removeFromBottom (6);
        auto row1 = p.removeFromBottom (34);
        p.removeFromBottom (8);
        versionList.setBounds (p);
        const int w1 = (row1.getWidth() - 16) / 3;
        loadVersionButton.setBounds (row1.removeFromLeft (w1)); row1.removeFromLeft (8);
        compareVersion.setBounds (row1.removeFromLeft (w1)); row1.removeFromLeft (8);
        saveVersionButton.setBounds (row1);
        const int w2 = (row2.getWidth() - 8) / 2;
        renameVersionButton.setBounds (row2.removeFromLeft (w2)); row2.removeFromLeft (8);
        starVersion.setBounds (row2);
    }
}
