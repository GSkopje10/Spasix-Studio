#include "VideoTools.h"
#include "Pages.h"
#include "ExportPlace.h"
#include "NameSong.h"
#include "SettingsIO.h"
#include "MixSummary.h"
#include "Styles.h"
#include "KnobHelp.h"
#include "PluginRack.h"
#include "spasix/SongPolish.h"

using namespace spasix;

// ======================================================================= loudness view

void LoudnessView::timerCallback()
{
    const float v = engine.getState() == AudioEngine::State::Playing ? engine.getMasterLufs() : -70.0f;
    shown += (v - shown) * 0.2f;
    trail.push_back (shown);
    if (trail.size() > 300) trail.erase (trail.begin());
    repaint();
}

void LoudnessView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::bg1);
    g.fillRoundedRectangle (r, 12.0f);

    auto big = r.removeFromTop (90).reduced (16, 10);
    g.setColour (Theme::text);
    g.setFont (Theme::display (44.0f));
    g.drawText (shown > -69.0f ? juce::String (shown, 1) : juce::String ("--.-"), big.removeFromLeft (180), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("LUFS (momentary)   target " + juce::String (juce::roundToInt (target)), big, juce::Justification::centredLeft);

    // history graph between -40 and -4 LUFS
    auto graph = r.reduced (16, 12);
    auto yFor = [&] (float l) { return graph.getBottom() - juce::jlimit (0.0f, 1.0f, (l + 40.0f) / 36.0f) * graph.getHeight(); };
    g.setColour (Theme::line);
    for (float l : { -36.0f, -24.0f, -12.0f, -6.0f })
    {
        g.drawHorizontalLine ((int) yFor (l), graph.getX(), graph.getRight());
        g.setFont (Theme::font (10.5f));
        g.drawText (juce::String ((int) l), (int) graph.getRight() - 30, (int) yFor (l) - 14, 30, 12, juce::Justification::right);
    }
    g.setColour (Theme::gold.withAlpha (0.9f));
    const float ty = yFor (target);
    for (float x = graph.getX(); x < graph.getRight(); x += 10.0f) g.drawLine (x, ty, x + 5.0f, ty, 1.5f);

    if (trail.size() > 1)
    {
        juce::Path p;
        const float dx = graph.getWidth() / 300.0f;
        float x = graph.getRight() - dx * (float) trail.size();
        p.startNewSubPath (x, yFor (trail.front()));
        for (float l : trail) { p.lineTo (x, yFor (l)); x += dx; }
        juce::Path fill (p);
        fill.lineTo (graph.getRight(), graph.getBottom());
        fill.lineTo (graph.getRight() - dx * (float) trail.size(), graph.getBottom());
        fill.closeSubPath();
        juce::ColourGradient grad (Theme::violet.withAlpha (0.45f), 0, graph.getY(), Theme::violet.withAlpha (0.0f), 0, graph.getBottom(), false);
        g.setGradientFill (grad);
        g.fillPath (fill);
        g.setColour (Theme::violet.brighter (0.3f));
        g.strokePath (p, juce::PathStrokeType (2.0f));
    }
}

// ======================================================================= master page

MasterPage::MasterPage (AudioEngine& e) : engine (e), meter (e)
{
    // ---- SpasiX Master tools (right side): three tabs + a reference song
    tabTonal.setTooltip ("Your song's sound from the deep lows to the air, against released songs of its style - and one click to match.");
    tabWidth.setTooltip ("Stereo width per band (tight bass, open highs) and the glue / limiter meters.");
    tabTracks.setTooltip ("Volume, reverb and tone of each track, right here.");
    for (auto* b : { &tabTonal, &tabWidth, &tabTracks })
    {
        b->setClickingTogglesState (false);
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    tabTonal.onClick = [this] { showRightTab (0); };
    tabWidth.onClick = [this] { showRightTab (1); };
    tabTracks.onClick = [this] { showRightTab (2); };
    tonal.onChanged = [this] { syncKnobs(); };
    addChildComponent (tonal);
    addChildComponent (widthView);
    addAndMakeVisible (reference);

    for (auto t : { MasterTarget::Spotify, MasterTarget::AppleMusic, MasterTarget::YouTube, MasterTarget::SocialMedia, MasterTarget::Loud, MasterTarget::Custom })
        target.addItem (t == MasterTarget::Custom ? juce::String ("Your own loudness (set the Loudness knob)") : juce::String (toString (t)), (int) t + 1);
    target.setSelectedId ((int) MasterTarget::Spotify + 1, juce::dontSendNotification);
    target.onChange = [this] { push(); };

    // ---- mastering templates: a finished sound in one click (then fine-tune the knobs)
    templateBox.setTextWhenNothingSelected ("Master style...");
    templateBox.setTooltip ("The finish of the WHOLE song (loudness, glue, warmth, width) - not the presets on your tracks. "
                            "Your song style (step 1) already chose one; change it only if you want a different finish.");
    fillTemplates();
    templateBox.onChange = [this] { applyTemplate (templateBox.getSelectedId()); };
    addAndMakeVisible (templateBox);
    ceiling.slider.setTooltip ("The highest the song may peak. -1 dB is safe for Spotify / YouTube (their encoders add a little). -0.3 for CD.");
    loudness.slider.setTooltip ("Your own loudness target, used when the destination is 'Your own loudness'. -14 streaming, -9 loud pop.");
    for (auto* k : { &ceiling, &loudness })
    {
        k->onChange = [this] (double) { push(); };
        addAndMakeVisible (k);
    }

    for (auto* k : { &glue, &warmth, &bright, &lowEnd, &width, &ceiling, &loudness })
        k->slider.setTooltip (KnobHelp::forMaster (k == &glue ? "Glue" : k == &warmth ? "Tape" : k == &bright ? "Bright" : k == &lowEnd ? "Low"
                                                   : k == &width ? "Width" : k == &ceiling ? "Ceiling" : "Loudness"));
    for (auto* k : { &glue, &warmth, &bright, &lowEnd, &width })
    {
        k->onChange = [this] (double) { push(); };
        addAndMakeVisible (k);
    }
    preview.onClick = [this] { engine.setMasterPreview (preview.getToggleState()); };

    exportButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    exportButton.onClick = [this] { exportMaster(); };
    exportWhat.addItem ("Final song - mixed and MASTERED (ready to release)", 1);
    exportWhat.addItem ("Mix with your presets - no mastering", 2);
    exportWhat.addItem ("DRY original - exactly as recorded, no effects", 3);
    exportWhat.addItem ("Separate tracks - DRY (vocal, guitar... each its own file)", 4);
    exportWhat.addItem ("Separate tracks - with their presets", 5);
    exportWhat.setSelectedId (1, juce::dontSendNotification);
    exportWhat.onChange = [this] { updateExportButton(); };
    wavToggle.setToggleState (true, juce::dontSendNotification);
    flacToggle.setToggleState (false, juce::dontSendNotification);
    for (auto* b : { &wavToggle, &flacToggle, &mp3 }) b->onClick = [this] { updateExportButton(); };
    alsoDry.setToggleState (true, juce::dontSendNotification);
    alsoDry.setTooltip ("Keeps a dry copy of the same song (exactly as recorded, no presets, no mastering) in the Exports folder too.");
    saveWhere.addItem ("The Pool only (the song's Exports folder)", 1);
    saveWhere.addItem ("Ask me where, every time I export", 2);
    saveWhere.addItem ("Always this folder (pick it once)...", 3);
    saveWhere.setTooltip ("Every export is also kept in the Pool so you can play it there. Here you choose where ELSE it is saved.");
    saveWhere.onChange = [this]
    {
        const int id = saveWhere.getSelectedId();
        if (id == 3)
        {
            juce::Component::SafePointer<MasterPage> safe (this);
            ExportPlace::pickFolder (chooser, "Pick the folder for your exports", [safe] (juce::File f)
            {
                if (safe == nullptr) return;
                if (f.isDirectory()) { ExportPlace::setFolder (f); ExportPlace::setMode (ExportPlace::Folder); }
                safe->syncSaveWhere();
            });
            return;
        }
        ExportPlace::setMode (id == 2 ? ExportPlace::Ask : ExportPlace::PoolOnly);
        syncSaveWhere();
    };
    changeFolder.onClick = [this]
    {
        juce::Component::SafePointer<MasterPage> safe (this);
        ExportPlace::pickFolder (chooser, "Pick the folder for your exports", [safe] (juce::File f)
        {
            if (safe == nullptr) return;
            if (f.isDirectory()) { ExportPlace::setFolder (f); ExportPlace::setMode (ExportPlace::Folder); }
            safe->syncSaveWhere();
        });
    };
    saveInfo.setFont (Theme::font (12.0f));
    saveInfo.setColour (juce::Label::textColourId, Theme::cyan);
    for (auto* c : std::initializer_list<juce::Component*> { &saveWhere, &saveLabel, &saveInfo, &changeFolder }) addAndMakeVisible (c);
    syncSaveWhere();
    for (auto* l : { &whatLabel, &formatLabel, &saveLabel })
    {
        l->setFont (Theme::font (11.0f, true));
        l->setColour (juce::Label::textColourId, Theme::textDim);
    }
    for (auto* c : std::initializer_list<juce::Component*> { &exportWhat, &wavToggle, &flacToggle, &whatLabel, &formatLabel, &alsoDry })
        addAndMakeVisible (c);
    aiButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    aiButton.setTooltip ("The AI listens to your whole mix and sets the master: tone, glue, warmth and width for the destination you picked.");
    aiButton.onClick = [this] { aiMaster(); };
    masterPluginsButton.setTooltip ("Your installed mastering plugins (Ozone, FabFilter Pro-L...) after the SpasiX master - in every export");
    masterPluginsButton.onClick = [this] { openMasterPlugins(); };
    addAndMakeVisible (masterPluginsButton);
    mp3.setToggleState (true, juce::dontSendNotification);
    outsideButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    outsideButton.setTooltip ("A mix from another studio, or a video: SpasiX masters its sound and gives you a new WAV / FLAC (and the video with the new sound).");
    outsideButton.onClick = [this] { masterOutsideFile(); };
    withVideo.setToggleState (true, juce::dontSendNotification);
    withVideo.setVisible (false);
    openFolder.onClick = [this]
    {
        auto f = Library::exportsRoot();
        if (ExportPlace::mode() != ExportPlace::PoolOnly && ExportPlace::folder().isDirectory()) f = ExportPlace::folder();
        f.createDirectory();
        f.startAsProcess();
    };

    result.setFont (Theme::font (15.0f));
    result.setJustificationType (juce::Justification::topLeft);
    result.setText ("MASTERING = the final polish on the whole song: loudness for Spotify / YouTube, glue, tone, width.\n\n"
                    "1.  AI MASTER listens to your whole mix and sets the mastering knobs - nothing is saved yet.\n"
                    "     Press Play: you hear it mastered. Switch 'Hear the mastering' off and on to compare.\n"
                    "2.  EXPORT THE FINAL SONG writes the files (24-bit WAV + FLAC, + MP3, + the video if you imported one)\n"
                    "     with the name you typed, into the Exports folder.", juce::dontSendNotification);
    exportName.setFont (Theme::font (15.0f, true));
    exportName.setTextToShowWhenEmpty ("e.g. Morning Sun (final)", Theme::textDim);
    exportName.setTooltip ("The file name of your exported song. Leave it empty for '<song> - Take N - Master'.");
    nameLabel.setFont (Theme::font (11.0f, true));
    nameLabel.setColour (juce::Label::textColourId, Theme::textDim);
    addAndMakeVisible (exportName);
    addAndMakeVisible (nameLabel);

    for (auto* c : std::initializer_list<juce::Component*> { &target, &preview, &exportButton, &openFolder, &aiButton, &mp3, &meter, &progressBar, &result })
        addAndMakeVisible (c);
    addChildComponent (withVideo);
    summary.setFont (Theme::font (13.0f));
    summary.setColour (juce::Label::textColourId, Theme::text);
    summary.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (summary);
    addAndMakeVisible (mixer);
    mixer.onLayoutChange = [this] { resized(); repaint(); };
    progressBar.setVisible (false);
    addChildComponent (overlay);
    startTimerHz (2);
    push();
}

void MasterPage::syncKnobs()
{
    const auto s = engine.getMasterSettings();
    target.setSelectedId ((int) s.target + 1, juce::dontSendNotification);
    glue.setValueSilently (s.glue * 100.0);
    warmth.setValueSilently (s.warmth * 100.0);
    bright.setValueSilently (s.brightness * 100.0);
    lowEnd.setValueSilently (s.lowEnd * 100.0);
    width.setValueSilently (s.width * 100.0);
    ceiling.setValueSilently (s.ceilingDb);
    loudness.setValueSilently (s.customLufs);
    meter.setTarget (s.target == MasterTarget::Custom ? s.customLufs : targetLufs (s.target));
}

juce::File MasterPage::templateFolder() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("SpasiX Studio").getChildFile ("Master Templates");
}

void MasterPage::fillTemplates()
{
    templateBox.clear (juce::dontSendNotification);
    templateBox.addItem ("AI master - no style, the AI decides from your song", 998);
    templateBox.addSectionHeading ("The finish of the whole song (master style)");
    for (int i = 0; i < Styles::masterTemplateCount; ++i) templateBox.addItem (Styles::masterTemplates[i].name, 1 + i);
    const auto mine = templateFolder().findChildFiles (juce::File::findFiles, false, "*.json");
    if (! mine.isEmpty())
    {
        templateBox.addSectionHeading ("Your templates");
        for (int i = 0; i < mine.size(); ++i) templateBox.addItem (mine[i].getFileNameWithoutExtension(), 100 + i);
    }
    templateBox.addSeparator();
    templateBox.addItem ("Save the current master as my template...", 999);
}

void MasterPage::applyTemplate (int id)
{
    if (id <= 0) return;
    if (id == 998) { aiMaster(); return; }   // back to the AI's own master
    if (id == 999)
    {
        auto* w = new juce::AlertWindow ("Save as my template", "Name your master (e.g. 'My acoustic EP').", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", "", "Name:");
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w] (int r)
        {
            const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
            if (r == 1 && name.isNotEmpty())
            {
                templateFolder().createDirectory();
                templateFolder().getChildFile (name + ".json").replaceWithText (juce::JSON::toString (SettingsIO::toVar (engine.getMasterSettings())));
                result.setText ("Saved your template \"" + name + "\" - it's in the template list now.", juce::dontSendNotification);
            }
            fillTemplates();
        }), true);
        return;
    }
    MasterSettings s = engine.getMasterSettings();
    if (id >= 100)
    {
        const auto mine = templateFolder().findChildFiles (juce::File::findFiles, false, "*.json");
        if (id - 100 >= mine.size()) return;
        s = SettingsIO::masterFromVar (juce::JSON::parse (mine[id - 100]));
    }
    else
    {
        const auto& t = Styles::masterTemplates[juce::jlimit (0, Styles::masterTemplateCount - 1, id - 1)];
        s.target = t.target; s.customLufs = t.lufs; s.ceilingDb = t.ceiling; s.glue = t.glue; s.warmth = t.warmth;
        s.brightness = t.bright; s.lowEnd = t.low; s.width = t.width;
    }
    engine.setMasterSettings (s);
    syncKnobs();
    if (! engine.isMasterPreview()) preview.setToggleState (true, juce::sendNotification);   // hear it straight away
    result.setText ("MASTER STYLE: " + templateBox.getText() + "\n\n"
                    "It replaced the previous master settings of the WHOLE song (the knobs on the left moved). "
                    "The presets on your vocal and guitar did not change.\n"
                    "Press Play to hear it. Don't like it? Pick 'AI master' at the top of the list, or another style.", juce::dontSendNotification);
}

void MasterPage::openMasterPlugins()
{
    if (masterPluginsWindow != nullptr) { masterPluginsWindow->toFront (true); return; }
    struct Win : juce::DocumentWindow
    {
        Win (AudioEngine& e, std::function<void()> close) : juce::DocumentWindow ("Master plugins", Theme::bg0, juce::DocumentWindow::closeButton), onClose (close)
        {
            setUsingNativeTitleBar (true);
            auto* rack = new PluginRack (e);
            rack->setTrack (-1, "Master");
            rack->setSize (720, 340);
            setContentOwned (rack, true);
            setResizable (true, false);
            centreWithSize (720, 340);
            setVisible (true);
        }
        void closeButtonPressed() override { if (onClose) onClose(); }
        std::function<void()> onClose;
    };
    juce::Component::SafePointer<MasterPage> safe (this);
    masterPluginsWindow = std::make_unique<Win> (engine, [safe]
    {
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->masterPluginsWindow.reset(); });
    });
}

void MasterPage::aiMaster()
{
    const int take = engine.getSelectedTake();
    if (busy || take < 0) { result.setText ("Record or import something first.", juce::dontSendNotification); return; }
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
    busy = true;
    aiButton.setEnabled (false);
    overlay.start ("AI is mastering your song", false, true);
    overlay.setProgress (0.0f, "Listening to the whole mix: loudness, tone, dynamics, stereo width...");
    const auto tgt = (MasterTarget) juce::jmax (0, target.getSelectedId() - 1);
    juce::Component::SafePointer<MasterPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, take, tgt]
    {
        const auto mix = eng->renderMix (take);
        std::vector<std::string> why;
        MasterSettings m;
        if (mix.getNumSamples() > 0) m = suggestMaster (mix.getReadPointer (0), mix.getReadPointer (1), mix.getNumSamples(), eng->getSampleRate(), tgt, why);
        juce::MessageManager::callAsync ([safe, m, why]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            safe->aiButton.setEnabled (true);
            safe->engine.setMasterSettings (m);
            {
                juce::String w;
                for (auto& x : why) w << "- " << juce::String (x) << "\n";
                safe->overlay.finish (true, "AI master is set - press Play to hear it.\n" + w, false);
            }
            safe->syncKnobs();
            safe->preview.setToggleState (true, juce::sendNotification);
            juce::String t = "AI MASTER IS SET (not saved yet). Press Play: you're hearing it mastered.\n"
                             "Switch 'Hear the mastering' off / on to compare. Happy? Press 2. Export the final song.\n\n";
            for (auto& w : why) t << "- " << juce::String (w) << "\n";
            safe->result.setText (t, juce::dontSendNotification);
        });
    });
}

void MasterPage::push()
{
    MasterSettings s = engine.getMasterSettings();
    s.target = (MasterTarget) juce::jmax (0, target.getSelectedId() - 1);
    s.glue = (float) glue.slider.getValue() / 100.0f;
    s.warmth = (float) warmth.slider.getValue() / 100.0f;
    s.brightness = (float) bright.slider.getValue() / 100.0f;
    s.lowEnd = (float) lowEnd.slider.getValue() / 100.0f;
    s.width = (float) width.slider.getValue() / 100.0f;
    s.ceilingDb = (float) ceiling.slider.getValue();
    s.customLufs = (float) loudness.slider.getValue();
    if (loudness.isMouseOverOrDragging (true) && s.target != MasterTarget::Custom)
    {
        s.target = MasterTarget::Custom;   // turning the loudness knob means: my own loudness
        target.setSelectedId ((int) MasterTarget::Custom + 1, juce::dontSendNotification);
    }
    engine.setMasterSettings (s);
    meter.setTarget (targetLufs (s.target));
}

void MasterPage::timerCallback()
{
    // the song style (step 1) already decided the finish: show it, so nothing looks unchosen
    if (templateBox.getSelectedId() == 0 && Styles::current() >= 0)
        templateBox.setSelectedId (Styles::styles[Styles::current()].master + 1, juce::dontSendNotification);
    updateExportButton();
    {
        // nothing recorded or loaded: nothing to master or export
        const bool have = engine.getSelectedTake() >= 0;
        aiButton.setEnabled (have && ! busy);
        templateBox.setEnabled (true);
        if (! have && ! busy && result.getText().startsWith ("MASTERING ="))
            result.setText ("Nothing to master yet.\n\nRecord a take (Record tab), or open one from the Pool, or import a song - then come back here.", juce::dontSendNotification);
    }
    {
        const int sel = engine.getSelectedTake();
        if (sel != namedTake && sel >= 0 && sel < engine.getTakes().size())
        {
            namedTake = sel;
            const auto& tk = engine.getTakes().getReference (sel);
            juce::String n = engine.getSongName() + " - Take " + juce::String (tk.number);
            for (auto& st : tk.stems) if (tk.trackFiles.isEmpty() && (st.group == "song" || st.group == "import")) { n = st.name + " - SpasiX Master"; break; }
            exportName.setText (n, false);
        }
    }
    {
        const auto t = MixSummary::text (engine);
        if (t != summary.getText()) summary.setText (t, juce::dontSendNotification);
    }
    const int sel = engine.getSelectedTake();
    const bool hasVideo = sel >= 0 && sel < engine.getTakes().size() && engine.getTakes()[sel].video.existsAsFile();
    if (withVideo.isVisible() != hasVideo) { withVideo.setVisible (hasVideo); resized(); }
}

AudioEngine::ExportOptions MasterPage::currentOptions() const
{
    AudioEngine::ExportOptions o;
    o.what = (AudioEngine::ExportOptions::What) juce::jmax (0, exportWhat.getSelectedId() - 1);
    o.wav = wavToggle.getToggleState();
    o.flac = flacToggle.getToggleState();
    o.mp3 = mp3.getToggleState();
    o.name = exportName.getText();
    return o;
}

void MasterPage::updateExportButton()
{
    const int take = engine.getSelectedTake();
    const auto o = currentOptions();
    static const char* names[] = { "2.  Export the final song (mastered)", "2.  Export the mix (no mastering)", "2.  Export the DRY original",
                                   "2.  Export separate DRY tracks", "2.  Export separate tracks with presets" };
    const bool done = take >= 0 && engine.alreadyExported (take, o);
    const bool none = ! o.wav && ! o.flac && ! o.mp3;
    const juce::String text = done ? juce::String ("Already exported - change something to export again")
                            : none ? juce::String ("Tick a format first")
                                   : juce::String (names[juce::jlimit (0, 4, (int) o.what)]);
    if (exportButton.getButtonText() != text) exportButton.setButtonText (text);
    exportButton.setEnabled (! busy && take >= 0 && ! done && ! none);
    exportButton.setTooltip (done ? "You already exported exactly this (same take, same sound, same choice). Change a preset, a knob, the name or the formats to export again."
                                  : "Writes the files into this song's Exports folder.");
}

void MasterPage::exportMaster()
{
    const int take = engine.getSelectedTake();
    if (busy) return;
    if (take < 0) { result.setText ("Pick a take first (Record tab or Pool).", juce::dontSendNotification); return; }
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
    juce::Component::SafePointer<MasterPage> safePage (this);
    NameSong::ensure (engine, [safePage]   // no export from a song without a name
    {
        if (safePage == nullptr) return;
        ExportPlace::chooseDestination (safePage->chooser, [safe = safePage] (juce::File dest, bool go)
        {
            if (safe != nullptr && go) safe->exportTo (dest);
            if (safe != nullptr) safe->syncSaveWhere();
        });
    });
}

void MasterPage::exportTo (juce::File dest)
{
    const int take = engine.getSelectedTake();
    if (busy || take < 0) return;
    const auto o = currentOptions();
    const auto video = withVideo.isVisible() && withVideo.getToggleState() && o.what == AudioEngine::ExportOptions::What::Master
                     ? engine.getTakes()[take].video : juce::File();
    busy = true;
    updateExportButton();
    static const char* titles[] = { "Mastering & exporting", "Exporting the mix", "Exporting the dry original", "Exporting dry tracks", "Exporting tracks with presets" };
    overlay.start (titles[juce::jlimit (0, 4, (int) o.what)], true);
    overlay.setProgress (0.0f, "Exporting - you can keep listening meanwhile: Play / Space works.");
    juce::Component::SafePointer<MasterPage> safe (this);
    auto* eng = &engine;
    auto* ov = &overlay;
    const bool withDry = alsoDry.getToggleState() && o.what != AudioEngine::ExportOptions::What::Dry && o.what != AudioEngine::ExportOptions::What::TracksDry;
    juce::Thread::launch ([safe, eng, ov, take, o, video, withDry, dest]
    {
        const float share = withDry ? 0.8f : 0.95f;
        auto res = eng->exportTake (take, o, [ov, share] (float p, const juce::String& what)
        {
            ov->setProgress (p * share, what);
            return ov->keepGoing();   // waits here while paused; false = cancelled
        });
        if (res.ok && withDry)
        {
            auto d = o;
            d.what = AudioEngine::ExportOptions::What::Dry;
            const auto dry = eng->exportTake (take, d, [ov] (float p, const juce::String& what) { ov->setProgress (0.8f + p * 0.15f, what); return ov->keepGoing(); });
            for (auto& f : dry.files) res.files.add (f);
        }
        juce::File videoOut;
        juce::String videoErr;
        if (res.ok && video.existsAsFile() && res.wav.existsAsFile())
        {
            ov->setProgress (0.97f, "Putting the new sound into your video...");
            videoOut = VideoTools::outputFor (video, res.wav.getParentDirectory(), res.wav.getFileNameWithoutExtension() + " (video)");
            videoErr = VideoTools::replaceAudio (video, res.wav, videoOut);
        }
        juce::String copied;
        if (res.ok && dest.isDirectory())
        {
            ov->setProgress (0.99f, "Saving a copy to " + dest.getFileName() + "...");
            auto all = res.files;
            if (videoOut.existsAsFile()) all.add (videoOut);
            copied = ExportPlace::copyTo (all, dest);
        }
        juce::MessageManager::callAsync ([safe, res, videoOut, videoErr, copied]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            safe->updateExportButton();
            if (! res.ok)
            {
                safe->overlay.finish (false, res.message.isEmpty() ? juce::String ("Export stopped - nothing half-written was kept.") : res.message);
                return;
            }
            juce::String t;
            if (res.mastered)
                t << "Loudness " << juce::String (res.master.lufsAfter, 1) << " LUFS,  peak " << juce::String (res.master.truePeakAfter, 1) << " dBTP - release ready.\n";
            for (auto& f : res.files) t << f.getFileName() << "\n";
            if (videoOut != juce::File()) t << (videoErr.isEmpty() ? videoOut.getFileName() + "  (video with the new sound)\n" : "Video not written - " + videoErr + "\n");
            t << (copied.isNotEmpty() ? copied : res.message);
            safe->overlay.finish (true, t);
            safe->result.setText ("LAST EXPORT\n" + t, juce::dontSendNotification);
        });
    });
}

void MasterPage::masterOutsideFile()
{
    if (busy) return;
    chooser = std::make_unique<juce::FileChooser> ("Load a finished song or video to master", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;" + VideoTools::videoWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (! file.existsAsFile()) return;
        // the song becomes a take of its own: it shows on the timeline, plays, and Master & Export works on it
        result.setText ("Loading " + file.getFileName() + "...", juce::dontSendNotification);
        juce::MouseCursor::showWaitCursor();
        const auto err = engine.importAudioAsTake ({ file }, { "Full song (stereo)" });
        juce::MouseCursor::hideWaitCursor();
        if (err.isNotEmpty()) { result.setText (err, juce::dontSendNotification); return; }
        songLoaded (file);
    });
}

void MasterPage::songLoaded (const juce::File& file)
{
    preview.setToggleState (true, juce::sendNotification);
    result.setText (file.getFileNameWithoutExtension() + " IS LOADED\n\n"
                    "1.  Press Play (or Space) - you're hearing it through the mastering chain (Preview master is on).\n"
                    "2.  Press B (or BEFORE / AFTER) to compare with the original.\n"
                    "3.  Pick the destination and turn the knobs until it feels right.\n"
                    "4.  Press Master & Export."
                    + juce::String (VideoTools::isVideo (file) ? "  The video comes back with the new sound." : ""),
                    juce::dontSendNotification);
}

void MasterPage::runJob (std::function<AudioEngine::ExportResult (std::function<bool (float)>)> job, juce::File video)
{
    // the export renders on its own: the song keeps playing, and Play / Space works while it exports
    if (engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn) engine.stop();

    busy = true;
    exportButton.setEnabled (false);
    outsideButton.setEnabled (false);
    progress = 0;
    progressBar.setVisible (true);
    result.setText (video.existsAsFile() ? "Mastering the sound of " + video.getFileName() + "..." : juce::String ("Mastering..."), juce::dontSendNotification);

    juce::Component::SafePointer<MasterPage> safe (this);
    const bool wantMp3 = mp3.getToggleState();
    juce::Thread::launch ([safe, job, video, wantMp3]
    {
        auto setProgress = [safe] (float p)
        {
            juce::MessageManager::callAsync ([safe, p] { if (safe != nullptr) safe->progress = p; });
            return true;
        };
        const bool hasVideo = video.existsAsFile();
        auto res = job ([setProgress, hasVideo] (float p) { return setProgress (hasVideo ? p * 0.8f : p); });

        juce::File videoOut;
        juce::String videoErr, mp3Note;
        if (res.ok && wantMp3)
        {
            const auto mp3File = res.wav.withFileExtension ("mp3");
            const auto err = VideoTools::encodeMp3 (res.wav, mp3File);
            mp3Note = err.isEmpty() ? mp3File.getFileName() : "MP3 not written - " + err;
        }
        if (res.ok && hasVideo)
        {
            setProgress (0.85f);
            videoOut = VideoTools::outputFor (video, res.wav.getParentDirectory(), res.wav.getFileNameWithoutExtension() + " (video)");
            videoErr = VideoTools::replaceAudio (video, res.wav, videoOut);
            setProgress (1.0f);
        }

        juce::MessageManager::callAsync ([safe, res, videoOut, videoErr, mp3Note]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            safe->exportButton.setEnabled (true);
            safe->outsideButton.setEnabled (true);
            safe->progressBar.setVisible (false);
            if (! res.ok) { safe->result.setText (res.message, juce::dontSendNotification); return; }
            juce::String t;
            t << "MASTER READY\n\n"
              << "Loudness:   " << juce::String (res.master.lufsBefore, 1) << " LUFS  ->  " << juce::String (res.master.lufsAfter, 1) << " LUFS\n"
              << "True peak:  " << juce::String (res.master.truePeakAfter, 2) << " dBTP\n"
              << "Loudness range:  " << juce::String (res.master.loudnessRangeLu, 1) << " LU\n\n"
              << res.wav.getFileName() << "\n" << res.flac.getFileName() << "\n";
            if (mp3Note.isNotEmpty()) t << mp3Note << "\n";
            if (videoOut != juce::File())
                t << (videoErr.isEmpty() ? "VIDEO: " + videoOut.getFileName() + "  (picture untouched, new sound)\n" : "Video not written - " + videoErr + "\n");
            t << "\n" << res.message;
            safe->result.setText (t, juce::dontSendNotification);
        });
    });
}

void MasterPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, left.toFloat(), "Mastering chain", Theme::gold);
    Theme::drawPanel (g, right.toFloat(), "Loudness", Theme::violet);
    if (summaryBox.getHeight() > 70) Theme::drawPanel (g, summaryBox.toFloat(), "What's on your song", Theme::green);
    Theme::drawPanel (g, mixerBox.toFloat(), "SpasiX Master tools", Theme::gold);
}

void MasterPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    left = r.removeFromLeft (r.getWidth() / 2).withTrimmedRight (6);
    right = r.withTrimmedLeft (6);

    auto l = left.reduced (20, 14);
    l.removeFromTop (34);
    {
        auto row = l.removeFromTop (36);
        target.setBounds (row.removeFromLeft (juce::jmin (330, row.getWidth() / 2 - 6)));
        row.removeFromLeft (12);
        templateBox.setBounds (row.removeFromLeft (juce::jmin (330, row.getWidth())));
    }
    l.removeFromTop (10);
    {
        auto ar = l.removeFromTop (40);
        aiButton.setBounds (ar.removeFromLeft (320));
        ar.removeFromLeft (12);
        masterPluginsButton.setBounds (ar.removeFromLeft (juce::jmin (300, ar.getWidth())).reduced (0, 3));
    }
    l.removeFromTop (10);
    auto knobs = l.removeFromTop (130);
    const int kw = knobs.getWidth() / 7;
    for (auto* k : { &glue, &warmth, &bright, &lowEnd, &width, &ceiling, &loudness }) k->setBounds (knobs.removeFromLeft (kw));
    l.removeFromTop (10);
    preview.setBounds (l.removeFromTop (30));
    l.removeFromTop (10);
    nameLabel.setBounds (l.removeFromTop (16));
    exportName.setBounds (l.removeFromTop (34).removeFromLeft (520));
    l.removeFromTop (8);
    whatLabel.setBounds (l.removeFromTop (16));
    exportWhat.setBounds (l.removeFromTop (32).removeFromLeft (520));
    l.removeFromTop (6);
    formatLabel.setBounds (l.removeFromTop (16));
    {
        auto f = l.removeFromTop (28);
        wavToggle.setBounds (f.removeFromLeft (240));
        flacToggle.setBounds (f.removeFromLeft (220));
        mp3.setBounds (f.removeFromLeft (240));
    }
    alsoDry.setBounds (l.removeFromTop (28));
    l.removeFromTop (4);
    auto btns = l.removeFromTop (44);
    exportButton.setBounds (btns.removeFromLeft (juce::jmin (420, btns.getWidth() - 210)));
    btns.removeFromLeft (10);
    openFolder.setBounds (btns.removeFromLeft (200));
    l.removeFromTop (6);
    if (withVideo.isVisible()) withVideo.setBounds (l.removeFromTop (28));
    outsideButton.setVisible (false);   // Import mode is the place for finished songs now
    l.removeFromTop (10);
    progressBar.setBounds (l.removeFromTop (8));
    l.removeFromTop (16);
    summaryBox = l.expanded (14, 0).withTrimmedBottom (-6);
    summary.setBounds (l.withTrimmedTop (38));

    auto rr = right.reduced (20, 14);
    rr.removeFromTop (34);
    meter.setBounds (rr.removeFromTop (juce::jmin (180, rr.getHeight() / 4)));
    rr.removeFromTop (10);
    reference.setBounds (rr.removeFromTop (32));
    rr.removeFromTop (10);
    {
        // SpasiX Master tools: tonal balance / width & limiter / each track
        const int h = juce::jmax (220, rr.getHeight() - 78 - 96);   // leave the result text room for 4 lines (it was cut off)
        mixerBox = rr.removeFromTop (h).expanded (14, 0);
        auto box = mixerBox.reduced (14, 0).withTrimmedTop (36).withTrimmedBottom (10);
        auto tabs = box.removeFromTop (30);
        const int tw = juce::jmin (190, tabs.getWidth() / 3 - 6);
        for (auto* b : { &tabTonal, &tabWidth, &tabTracks }) { b->setBounds (tabs.removeFromLeft (tw)); tabs.removeFromLeft (6); }
        box.removeFromTop (8);
        tonal.setBounds (box);
        widthView.setBounds (box);
        mixer.setBounds (box.withHeight (juce::jmin (box.getHeight(), mixer.preferredHeight())));
        rr.removeFromTop (12);
        showRightTab (rightTab);
    }
    {
        // where the files go - here, with room to read it
        saveLabel.setBounds (rr.removeFromTop (16));
        auto f = rr.removeFromTop (30);
        saveWhere.setBounds (f.removeFromLeft (juce::jmin (380, f.getWidth() - 170)));
        f.removeFromLeft (8);
        changeFolder.setBounds (f.removeFromLeft (150));
        saveInfo.setBounds (rr.removeFromTop (22));
        rr.removeFromTop (10);
    }
    result.setBounds (rr);
    overlay.setBounds (getLocalBounds());
}

void MasterPage::showRightTab (int t)
{
    rightTab = t;
    tonal.setVisible (t == 0);
    widthView.setVisible (t == 1);
    mixer.setVisible (t == 2);
    int i = 0;
    for (auto* b : { &tabTonal, &tabWidth, &tabTracks })
    {
        const bool on = i++ == t;
        b->setColour (juce::TextButton::buttonColourId, on ? Theme::gold.darker (0.3f) : Theme::bg1);
        b->setColour (juce::TextButton::textColourOffId, on ? Theme::textOn (Theme::gold.darker (0.3f)) : Theme::text);
    }
}

void MasterPage::syncSaveWhere()
{
    const auto m = ExportPlace::mode();
    saveWhere.setSelectedId (m == ExportPlace::Ask ? 2 : m == ExportPlace::Folder ? 3 : 1, juce::dontSendNotification);
    changeFolder.setVisible (m == ExportPlace::Folder);
    saveInfo.setText (ExportPlace::describe(), juce::dontSendNotification);
    openFolder.setButtonText (m == ExportPlace::Folder && ExportPlace::folder().isDirectory() ? "Open my export folder" : "Open export folder");
}
