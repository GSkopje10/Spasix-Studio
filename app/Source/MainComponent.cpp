#include "MainComponent.h"
#include "NameSong.h"
#include "Styles.h"
#include "KeepAwake.h"

// ======================================================================= tab strip

TabStrip::TabStrip() { startTimerHz (24); }

juce::Rectangle<float> TabStrip::tabBounds (int i) const
{
    const float gap = 10.0f;
    const float w = juce::jmin (210.0f, ((float) getWidth() - gap * (float) (names.size() - 1)) / (float) juce::jmax (1, names.size()));
    const float total = w * (float) names.size() + gap * (float) (names.size() - 1);
    const float x0 = ((float) getWidth() - total) * 0.5f;
    return { x0 + (float) i * (w + gap), 4.0f, w, (float) getHeight() - 8.0f };
}

void TabStrip::setCurrent (int i)
{
    current = juce::jlimit (0, names.size() - 1, i);
    if (onChange) onChange (current);
}

void TabStrip::timerCallback()
{
    indicator = (float) current;
    repaint();   // the open step breathes softly
}

void TabStrip::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int i = 0; i < names.size(); ++i) if (tabBounds (i).contains (e.position)) h = i;
    if (h != hover) { hover = h; repaint(); }
}

void TabStrip::mouseUp (const juce::MouseEvent& e)
{
    for (int i = 0; i < names.size(); ++i)
        if (tabBounds (i).contains (e.position)) { setCurrent (i); repaint(); }
}

namespace
{
    /** Each step of the studio has its own colour and symbol. */
    juce::Colour tabColour (const juce::String& n)
    {
        if (n.startsWithIgnoreCase ("Style"))  return Theme::magenta;
        if (n.startsWithIgnoreCase ("Setup"))  return Theme::cyan;
        if (n.startsWithIgnoreCase ("Record")) return Theme::red;
        if (n.startsWithIgnoreCase ("Mix"))    return Theme::violet;
        if (n.startsWithIgnoreCase ("Master")) return Theme::gold;
        return Theme::green;   // Pool
    }

    void tabIcon (juce::Graphics& g, const juce::String& n, juce::Rectangle<float> r)
    {
        juce::Path p;
        const auto c = r.getCentre();
        const float s = juce::jmin (r.getWidth(), r.getHeight());
        if (n.startsWithIgnoreCase ("Style"))          // a sparkle
        {
            for (int k = 0; k < 4; ++k)
            {
                const float a = juce::MathConstants<float>::halfPi * (float) k;
                p.addTriangle (c.x, c.y, c.x + std::cos (a - 0.35f) * s * 0.16f, c.y + std::sin (a - 0.35f) * s * 0.16f, c.x + std::cos (a) * s * 0.5f, c.y + std::sin (a) * s * 0.5f);
                p.addTriangle (c.x, c.y, c.x + std::cos (a + 0.35f) * s * 0.16f, c.y + std::sin (a + 0.35f) * s * 0.16f, c.x + std::cos (a) * s * 0.5f, c.y + std::sin (a) * s * 0.5f);
            }
            g.fillPath (p);
        }
        else if (n.startsWithIgnoreCase ("Setup"))     // a plug / cable
        {
            g.fillRoundedRectangle (juce::Rectangle<float> (s * 0.5f, s * 0.42f).withCentre ({ c.x, c.y - s * 0.05f }), 3.0f);
            g.fillRect (juce::Rectangle<float> (s * 0.08f, s * 0.2f).withCentre ({ c.x - s * 0.12f, c.y - s * 0.34f }));
            g.fillRect (juce::Rectangle<float> (s * 0.08f, s * 0.2f).withCentre ({ c.x + s * 0.12f, c.y - s * 0.34f }));
            g.fillRect (juce::Rectangle<float> (s * 0.1f, s * 0.3f).withCentre ({ c.x, c.y + s * 0.3f }));
        }
        else if (n.startsWithIgnoreCase ("Record"))    // the red dot
            g.fillEllipse (juce::Rectangle<float> (s * 0.7f, s * 0.7f).withCentre (c));
        else if (n.startsWithIgnoreCase ("Mix"))       // three faders
        {
            for (int k = 0; k < 3; ++k)
            {
                const float x = c.x + (float) (k - 1) * s * 0.3f;
                g.fillRect (juce::Rectangle<float> (s * 0.06f, s * 0.9f).withCentre ({ x, c.y }));
                g.fillRoundedRectangle (juce::Rectangle<float> (s * 0.22f, s * 0.14f).withCentre ({ x, c.y + (k == 0 ? 0.2f : k == 1 ? -0.22f : 0.05f) * s }), 2.0f);
            }
        }
        else if (n.startsWithIgnoreCase ("Master"))    // a crown
        {
            p.startNewSubPath (c.x - s * 0.45f, c.y + s * 0.3f);
            p.lineTo (c.x - s * 0.45f, c.y - s * 0.25f); p.lineTo (c.x - s * 0.2f, c.y + s * 0.02f);
            p.lineTo (c.x, c.y - s * 0.38f); p.lineTo (c.x + s * 0.2f, c.y + s * 0.02f);
            p.lineTo (c.x + s * 0.45f, c.y - s * 0.25f); p.lineTo (c.x + s * 0.45f, c.y + s * 0.3f);
            p.closeSubPath();
            g.fillPath (p);
        }
        else                                            // the pool: stacked takes
            for (int k = 0; k < 3; ++k)
                g.fillRoundedRectangle (juce::Rectangle<float> (s * (0.9f - 0.12f * (float) k), s * 0.18f).withCentre ({ c.x, c.y + (float) (1 - k) * s * 0.28f }), 2.0f);
    }
}

void TabStrip::paint (juce::Graphics& g)
{
    const float pulse = 0.5f + 0.5f * std::sin ((float) juce::Time::getMillisecondCounter() * 0.004f);
    for (int i = 0; i < names.size(); ++i)
    {
        auto r = tabBounds (i);
        const bool on = i == current, over = i == hover;
        const auto col = tabColour (names[i]);
        if (on) Theme::drawGlow (g, r, col, 10.0f + 4.0f * pulse, 0.55f + 0.25f * pulse);
        // the box: filled when it's the open step, a coloured frame otherwise
        if (on)
        {
            juce::ColourGradient grad (col.brighter (0.15f), r.getX(), r.getY(), col.darker (0.35f), r.getRight(), r.getBottom(), false);
            g.setGradientFill (grad);
        }
        else g.setColour (col.withAlpha (over ? 0.20f : 0.09f));
        g.fillRoundedRectangle (r, 12.0f);
        g.setColour (col.withAlpha (on ? 1.0f : over ? 0.8f : 0.45f));
        g.drawRoundedRectangle (r.reduced (0.75f), 12.0f, on ? 2.0f : 1.4f);

        const auto ink = on ? Theme::textOn (col) : (over ? Theme::text : col.darker (Theme::isLight() ? 0.25f : 0.0f));
        auto inner = r.reduced (12.0f, 6.0f);
        auto iconArea = inner.removeFromLeft (inner.getHeight() * 0.62f);
        g.setColour (ink);
        tabIcon (g, names[i], iconArea.withSizeKeepingCentre (iconArea.getWidth(), iconArea.getWidth()));
        inner.removeFromLeft (8.0f);
        g.setFont (Theme::font (10.5f, true));
        g.setColour (ink.withAlpha (0.75f));
        g.drawText ("STEP " + juce::String (i + 1), inner.removeFromTop (inner.getHeight() * 0.42f), juce::Justification::bottomLeft);
        g.setColour (ink);
        g.setFont (Theme::display (15.5f));
        g.drawFittedText (names[i].toUpperCase(), inner.toNearestInt(), juce::Justification::topLeft, 1, 0.8f);
    }
}

// ======================================================================= main component

MainComponent::MainComponent()
    : meterL ([this] { return engine.getMasterPeakL(); }, false),
      meterR ([this] { return engine.getMasterPeakR(); }, false)
{
    pages = { &style, &setup, &record, &sound, &master, &pool, &karaoke };
    KeepAwake::on();   // the screen never goes dark while you play and sing
    // once, on this update: your studio sound (made from your own sessions) becomes the AI's choice - pick another Style any time
    if (auto* p = Theme::settings(); p != nullptr && ! p->getBoolValue ("studioSoulOnce", false))
    {
        Styles::choose (Styles::studioSoulStyle);
        p->setValue ("studioSoulOnce", true);
        p->saveIfNeeded();
    }
    style.onNext = [this] { goTo (mode == Mode::Import ? (juce::Component*) &sound : (juce::Component*) &setup); };
    pool.onOpenTake = [this] { goTo (&sound); };
    pool.onContinueTake = [this]
    {
        // keep working on a take from the Pool: it opens on the Record tab, ready for '+ Add a part'
        const int sel = engine.getSelectedTake();
        if (sel < 0) return;
        if (mode != Mode::Record) setMode (Mode::Record);
        engine.addToSession (sel);
        engine.selectTake (sel);
        goTo (&record);
        autoNote = "Take " + juce::String (engine.getTakes()[sel].number) + " is open: press '+ Add a part to this take' to record over it - nothing is deleted.";
        updateNextStep();
    };
    for (auto* p : pages) addChildComponent (p);
    addAndMakeVisible (tabs);
    tabs.onChange = [this] (int i) { showPage (i); };
    home.onChoose = [this] (int choice)
    {
        if (choice == 3) { setMode (Mode::Record); goTo (&pool); return; }
        if (choice == 4) { setMode (Mode::Karaoke); return; }
        const bool importMode = choice == 2;
        setMode (importMode ? Mode::Import : Mode::Record);
        if (choice == 1)
        {
            if (engine.getSession().mode != spasix::RecordingMode::VocalOnly)
            {
                auto s = spasix::SessionSetup::defaultsFor (spasix::RecordingMode::VocalOnly, spasix::SourceType::AcousticGuitarDI, Theme::vocalInput());
                s.bpm = engine.getSession().bpm;
                engine.setSession (s);
            }
            goTo (&record);
            auto* w = new juce::AlertWindow ("Sing over a song", "Where's the song you want to sing over?", juce::MessageBoxIconType::QuestionIcon);
            w->addButton ("YouTube (or any app)", 2);
            w->addButton ("A file on my computer", 1);
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([this] (int r)
            {
                if (r == 1) { engine.setCaptureComputer (false); record.chooseBackingTrack (true); }
                else if (r == 2) record.singOverYouTube();
            }), true);
            return;
        }
        if (importMode && engine.getTakes().isEmpty()) sound.importSong();
        else if (importMode)
        {
            bool anySong = false;
            for (auto& tk : engine.getTakes()) anySong |= tk.trackFiles.isEmpty();
            if (! anySong) sound.importSong();
        }
    };
    sound.onAICheck = [this] { openCoach(); };
    home.onCheckUpdates = [this] { checkForUpdate (true); };
    home.onInstallUpdate = [this] { installUpdate(); };
    home.onTheme = [this] (int t)
    {
        // on right away and kept (saved) - no question; pick another look any time
        const int previous = Theme::currentTheme();
        if (t == previous) return;
        engine.stop();
        engine.saveMix();
        props().setValue ("theme", t);
        props().saveIfNeeded();
        rebuildStudioWindow (t, -1);
    };
    sound.onAutoPicked = [this] (const juce::String& msg) { autoNote = msg; updateNextStep(); };
    homeButton.setColour (juce::TextButton::buttonColourId, Theme::bg1);
    homeButton.setTooltip ("Back to the start: record, or import a song / video");
    homeButton.onClick = [this]
    {
        // never lose a take or unsaved work by accident
        const auto st = engine.getState();
        if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn)
        {
            Theme::confirm ("You're recording", "Stop the recording and go to Home? The take is kept.", "Stop and go Home",
                            [this] { engine.stop(); setMode (Mode::Home); });
            return;
        }
        if (engine.refreshUnsaved())
        {
            Theme::confirm ("Go to Home?", "Your song has changes that aren't saved yet. Save them first?", "Save and go Home",
                            [this] { saveProject(); engine.stop(); setMode (Mode::Home); });
            return;
        }
        engine.stop();
        setMode (Mode::Home);
    };
    addAndMakeVisible (homeButton);
    saveButton.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.6f));
    saveButton.setTooltip ("Save the song: presets, effects, volumes, mastering (Ctrl+S). SpasiX asks before closing if you didn't.");
    saveButton.onClick = [this] { saveProject(); };
    addAndMakeVisible (saveButton);
    updateButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    updateButton.setTooltip ("A newer SpasiX is out. One click: it downloads, replaces this one and restarts - your songs and settings stay.");
    updateButton.onClick = [this] { installUpdate(); };
    addChildComponent (updateButton);
    addChildComponent (updateOverlay);
    addChildComponent (producerOverlay);
    sound.onProduce = [this] { runProducer (true); };
    record.onProduce = [this] { runProducer (true); };
    record.onGoToSetup = [this] { goTo (&setup); };
    // look for a newer version a few seconds after start
    juce::Timer::callAfterDelay (4000, [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->checkForUpdate (false); });
    // after an update: what's new, once
    CrashReport::context() << "  |  audio in: " << engine.getInputDeviceName() << "  |  out: " << engine.getOutputDeviceName();
    // tests only: "Song|take number|out.wav" - the AI Producer makes that take, the master is copied out, SpasiX quits
    if (const auto tp = juce::SystemStats::getEnvironmentVariable ("SPASIX_TEST_PRODUCE", {}); tp.isNotEmpty())
        juce::Timer::callAfterDelay (2500, [safe = juce::Component::SafePointer<MainComponent> (this), tp]
        {
            if (safe == nullptr) return;
            const auto parts = juce::StringArray::fromTokens (tp, "|", "");
            if (parts.size() < 3) return;
            safe->setMode (Mode::Record);
            if (safe->guide != nullptr) safe->guide->setVisible (false);
            safe->engine.setSongName (parts[0]);
            for (int i = 0; i < safe->engine.getTakes().size(); ++i) if (safe->engine.getTakes()[i].number == parts[1].getIntValue()) safe->engine.selectTake (i);
            const auto out = juce::File (parts[2]);
            safe->producer.run (true, {}, [safe, out, song = parts[0], number = parts[1]] (const juce::String& report)
            {
                out.getSiblingFile (out.getFileNameWithoutExtension() + ".report.txt").replaceWithText (report);
                juce::File best;
                for (auto& f : Library::masteredDir().findChildFiles (juce::File::findFiles, false, "*.wav"))
                    if (f.getFileName().startsWith (song + " - Take " + number + " (master)") && (best == juce::File() || f.getLastModificationTime() > best.getLastModificationTime())) best = f;
                if (best.existsAsFile()) best.copyFileTo (out);
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
            });
        });
    if (juce::SystemStats::getEnvironmentVariable ("SPASIX_TEST_CRASH", {}) == "1")   // tests only: prove the crash report works
        juce::Timer::callAfterDelay (4000, [] { CrashReport::step ("test crash"); volatile int* p = nullptr; *p = 1; });
    // SpasiX closed by a crash (or was cut off) last time: rescue recordings, offer to pick up where you were
    {
        const bool cutOff = props().getBoolValue ("running", false);
        auto report = CrashReport::unseenReport (props());
        if (report.existsAsFile()) { props().setValue ("crashSeen", report.getFileName()); }
        props().setValue ("running", true);   // cleared when SpasiX closes normally
        props().saveIfNeeded();
        if (cutOff || report.existsAsFile())
        {
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::Timer::callAfterDelay (1200, [safe, report] { if (safe != nullptr) safe->offerRecovery (true, report); });
        }
    }
    if (props().getIntValue ("whatsNewSeen", 0) != SPASIX_BUILD_NUMBER && SPASIX_BUILD_NUMBER != 0)
        juce::Timer::callAfterDelay (1500, [safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->showWhatsNew(); });

    recButton.setTooltip ("Record (R)");
    toStartButton.setTooltip ("Back to the start of the song (Home key)");
    toStartButton.onClick = [this] { engine.setPositionSec (0.0); };
    addAndMakeVisible (toStartButton);
    juce::Desktop::getInstance().addFocusChangeListener (this);
    recButton.onClick = [this]
    {
        const auto st = engine.getState();
        if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) engine.stop();
        else if (! DelayCheck::askFirst (engine)) engine.startRecording();
    };
    // the ONE transport: every tab plays the same song from the same place
    playButton.setTooltip ("Play / Pause (Space). Pause stays where it is, Play carries on. The same everywhere: switch tabs while it plays.");
    playButton.onClick = [this]
    {
        if (engine.getState() == AudioEngine::State::Playing) engine.pause();
        else engine.startPlayback();
    };
    stopButton.setTooltip ("Stop - back to the start.");
    stopButton.onClick = [this] { engine.stop(); };

    transportInfo.setFont (Theme::font (14.0f, true));
    deviceInfo.setFont (Theme::font (12.5f));
    deviceInfo.setColour (juce::Label::textColourId, Theme::textDim);
    deviceInfo.setJustificationType (juce::Justification::centredRight);

    for (auto* c : std::initializer_list<juce::Component*> { &recButton, &playButton, &stopButton, &transportInfo, &deviceInfo, &meterL, &meterR })
        addAndMakeVisible (c);

    // always-there A/B: hear the take with or without every effect
    fxButton.setClickingTogglesState (true);
    fxButton.setToggleState (true, juce::dontSendNotification);
    fxButton.setColour (juce::TextButton::buttonOnColourId, Theme::goldDeep);
    fxButton.setTooltip ("DRY = exactly as you recorded it, nothing added.  PRODUCED = with the AI's / your presets and effects (+ MASTER on the Master tab).\n"
                         "Click it (or press B) to switch and compare. Record starts on DRY, Mix on PRODUCED, Master on PRODUCED + MASTER.");
    fxButton.onClick = [this]
    {
        engine.setFxBypass (! fxButton.getToggleState());
        fxButton.setButtonText (fxButton.getToggleState() ? "HEARING: PRODUCED" : "HEARING: DRY (as recorded)");
    };
    overview.setCompact (true);
    nextText.setFont (Theme::font (15.0f, true));
    nextButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.1f));
    nextButton.onClick = [this] { if (nextAction) nextAction(); };
    for (auto* c : std::initializer_list<juce::Component*> { &fxButton, &overview, &nextText, &nextButton })
        addAndMakeVisible (c);

    // remember the audio devices, headphone delay and guide preference between sessions
    if (auto xml = props().getXmlValue ("audioDevice")) engine.restoreDeviceState (xml.get());
    // listening through the Scarlett on Windows Audio: its ASIO driver is better in every way (exact delay, lowest latency)
    if (AudioEngine::isFocusriteName (engine.getOutputDeviceName()) && ! engine.getDeviceManager().getCurrentAudioDeviceType().containsIgnoreCase ("ASIO"))
        engine.switchToAsio();
    // listening on other hardware than the one you record from (Bluetooth / laptop): through the bridge, so the
    // recording keeps the interface's own clock (opened as one pair it cracked every ~5 s)
    if (engine.outputOnOtherClock()) engine.setOutputDevice (engine.getOutputDeviceName());
    engine.setMeasuredLatencyMs ((float) props().getDoubleValue ("headphoneDelayMs", -1.0));
    engine.setLearnedSyncMs ((float) props().getDoubleValue ("learnedSyncMs", 0.0));
    engine.setRoundTripMs ((float) props().getDoubleValue ("roundTripMs", -1.0), props().getValue ("roundTripKey"));   // the measured recording delay   // what the automatic sync learned about this computer
    engine.setMonitoring (false);   // never start by playing the mic back
    // 0 dB = you hear exactly what gets exported (the safety limiter still protects your ears);
    // the old -6 dB default made the app sound quieter than the exported master
    if (! props().containsKey ("volumeV2"))
    {
        if (std::abs (props().getDoubleValue ("outputVolumeDb", -6.0) + 6.0) < 0.01) props().setValue ("outputVolumeDb", 0.0);
        props().setValue ("volumeV2", true);
    }
    engine.setOutputVolumeDb ((float) props().getDoubleValue ("outputVolumeDb", 0.0));
    volume.setSliderStyle (juce::Slider::LinearHorizontal);
    volume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 20);
    volume.setRange (-40.0, 6.0, 0.5);
    volume.setTextValueSuffix (" dB");
    volume.setDoubleClickReturnValue (true, 0.0);
    volume.setValue (engine.getOutputVolumeDb(), juce::dontSendNotification);
    volume.setTooltip ("How loud you hear it. At 0 dB, AFTER + MASTER sounds exactly as loud as the exported file. Doesn't change recordings or exports. Double-click = 0 dB.");
    volume.onValueChange = [this] { engine.setOutputVolumeDb ((float) volume.getValue()); props().setValue ("outputVolumeDb", volume.getValue()); };
    volumeLabel.setFont (Theme::font (11.0f, true));
    volumeLabel.setColour (juce::Label::textColourId, Theme::textDim);
    addAndMakeVisible (volume);
    addAndMakeVisible (volumeLabel);
    engine.loadMix();               // the song's chains, tracks and master settings

    guide = std::make_unique<GuideOverlay> (engine,
        [this] { return props().getBoolValue ("showGuide", true); },
        [this] (bool b) { props().setValue ("showGuide", b); props().saveIfNeeded(); });
    guide->onClose = [this] (bool toRecord) { if (toRecord) goTo (&record); saveSettings(); };
    addChildComponent (*guide);

    guideButton.onClick = [this] { guide->open(); };
    addAndMakeVisible (guideButton);
    keysButton.setTooltip ("Every keyboard shortcut (F1)");
    keysButton.setColour (juce::TextButton::buttonColourId, Theme::bg1);
    keysButton.onClick = [this] { showShortcuts(); };
    addAndMakeVisible (keysButton);
    addAndMakeVisible (windowButtons);
    deviceInfo.setInterceptsMouseClicks (false, false);   // the header drags the window
    record.onImported = [this] (const juce::File& songFile)
    {
        if (songFile == juce::File()) return;   // separate tracks: stay on the timeline
        setMode (Mode::Import);
        sound.showSong (songFile);
    };
    sound.onImported = [this] { goTo (&sound); };
    addChildComponent (home);

    engine.addChangeListener (this);
    engine.getDeviceManager().addChangeListener (this);
    setWantsKeyboardFocus (true);
    setSize (1440, 900);
    startTimerHz (30);
    setMode (Mode::Home);
}

juce::PropertiesFile& MainComponent::props() { return *appProps.getUserSettings(); }

void MainComponent::saveSettings()
{
    if (auto xml = engine.getDeviceManager().createStateXml()) props().setValue ("audioDevice", xml.get());
    props().setValue ("headphoneDelayMs", (double) engine.getMeasuredLatencyMs());
    props().setValue ("learnedSyncMs", (double) engine.getLearnedSyncMs());
    props().setValue ("roundTripMs", (double) engine.getStoredRoundTripMs());
    props().setValue ("roundTripKey", engine.getRoundTripKey());
    props().saveIfNeeded();
}

MainComponent::~MainComponent()
{
    KeepAwake::off();
    props().setValue ("running", false);   // a normal close: nothing to recover next time
    props().saveIfNeeded();
    PluginRack::closeAllWindows();   // the plugins' own panels go before the plugins (and the engine) do
    juce::Desktop::getInstance().removeFocusChangeListener (this);
    saveSettings();   // the song itself is saved (or not) by the quit question; a safety copy stays either way
    if (engine.consumeMixDirty()) engine.autosaveMix();
    engine.removeChangeListener (this);
    engine.getDeviceManager().removeChangeListener (this);
}

void MainComponent::requestQuit (std::function<void()> quit)
{
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
    if (engine.consumeMixDirty()) engine.autosaveMix();
    if (! engine.refreshUnsaved()) { Theme::confirm ("Quit SpasiX Studio?", "Everything is saved.", "Quit", quit); return; }
    auto* w = new juce::AlertWindow ("Save changes to '" + engine.getSongName() + "'?",
        "You changed presets, effects, volumes or mastering since you last saved.\n(Your recorded takes are always kept.)",
        juce::MessageBoxIconType::QuestionIcon);
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Don't save", 2);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, quit] (int r)
    {
        if (r == 1) engine.saveMix();
        else if (r == 2) engine.discardUnsaved();
        else return;
        quit();
    }), true);
}

void MainComponent::filesDropped (const juce::StringArray& paths, int, int)
{
    dropHover = false;
    repaint();
    juce::Array<juce::File> files;
    for (auto& p : paths) files.add (juce::File (p));
    CrashReport::step ("dropped " + juce::String (files.size()) + " file(s)");
    if (mode == Mode::Home) setMode (Mode::Record);
    goTo (&pool);
    pool.importFiles (files);
}

void MainComponent::drawDrop (juce::Graphics& g)
{
    if (! dropHover) return;
    auto r = getLocalBounds().reduced (12).toFloat();
    g.setColour (Theme::bg0.withAlpha (0.78f));
    g.fillRoundedRectangle (r, 16.0f);
    g.setColour (Theme::gold);
    g.drawRoundedRectangle (r.reduced (2), 16.0f, 3.0f);
    g.setFont (Theme::font (32.0f, true));
    g.drawText ("Drop to import into '" + engine.getSongName() + "'", r.withTrimmedBottom (40), juce::Justification::centred);
    g.setFont (Theme::font (16.0f));
    g.setColour (Theme::text);
    g.drawText ("Recordings, masters, videos, whole folders or zips - SpasiX asks what they are", r.withTrimmedTop (60), juce::Justification::centred);
}

void MainComponent::rememberPlace()
{
    if (mode == Mode::Home) return;
    auto o = juce::DynamicObject::Ptr (new juce::DynamicObject());
    o->setProperty ("mode", (int) mode);
    o->setProperty ("tab", tabs.getCurrent());
    o->setProperty ("song", engine.getSongName());
    const int sel = engine.getSelectedTake();
    o->setProperty ("take", sel >= 0 && sel < engine.getTakes().size() ? engine.getTakes()[sel].number : -1);
    o->setProperty ("pos", engine.getPositionSec());
    const auto text = juce::JSON::toString (juce::var (o.get()), true);
    if (props().getValue ("place") != text) props().setValue ("place", text);
}

void MainComponent::offerRecovery (bool, juce::File report)
{
    // recordings cut off mid-write are made playable again first
    const int rescued = CrashReport::rescueRecordings (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SpasiX Studio"));
    const auto place = juce::JSON::parse (props().getValue ("place"));
    const bool canResume = place.isObject() && place["song"].toString().isNotEmpty();
    juce::String msg = "Sorry - SpasiX didn't close normally last time. Your songs are safe: everything is saved as you work.";
    if (rescued > 0) msg << "\n\nA recording that was still being written has been rescued (" << rescued << (rescued == 1 ? " file" : " files") << ") - it's in your takes.";
    if (canResume)
    {
        msg << "\n\nYou were in '" << place["song"].toString() << "'";
        if ((int) place["take"] > 0) msg << ", Take " << (int) place["take"];
        msg << " - pick up exactly there?";
    }
    if (report.existsAsFile()) msg << "\n\nA crash report was written - send it to Claude (drag it into the chat) so it gets fixed:\n" << report.getFullPathName();
    auto* w = new juce::AlertWindow ("SpasiX closed unexpectedly last time", msg, juce::MessageBoxIconType::WarningIcon);
    if (canResume) w->addButton ("Pick up where I was", 1, juce::KeyPress (juce::KeyPress::returnKey));
    if (report.existsAsFile()) w->addButton ("Show the crash report", 2);
    w->addButton (canResume ? "Start fresh" : "OK", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, place, report] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->restorePlace (place);
        else if (r == 2) report.revealToUser();
    }), true);
}

void MainComponent::restorePlace (const juce::var& place)
{
    const auto m = (Mode) juce::jlimit (0, 2, (int) place["mode"]);
    if (m == Mode::Home) return;
    engine.setSongName (place["song"].toString());   // the song, with its unsaved changes (autosave)
    setMode (m);
    const int number = (int) place["take"];
    for (int i = 0; i < engine.getTakes().size(); ++i)
        if (engine.getTakes()[i].number == number) { engine.addToSession (i); engine.selectTake (i); break; }
    tabs.setCurrent (juce::jlimit (0, juce::jmax (0, (int) modePages.size() - 1), (int) place["tab"]));
    engine.setPositionSec (juce::jmax (0.0, (double) place["pos"]));
    CrashReport::step ("picked up where I was");
}

void MainComponent::showWhatsNew()
{
    props().setValue ("whatsNewSeen", SPASIX_BUILD_NUMBER);
    props().saveIfNeeded();
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "What's new in SpasiX - and how to use it",
        "1.  STEP 1 - STYLE: pick the sound of your song once (Warm Ballad, Soul Power...). The AI uses it on every take and for the master.\n\n"
        "2.  RECORD: 'Studio sound in my headphones' - you hear yourself with a studio sound while you sing; the recording stays dry.\n"
        "     No interface? Choose 'Laptop mic' in Setup (one track). 'My vocal mic' in Setup shows how to set your mic up.\n\n"
        "3.  After each take the AI produces it by itself (cuts fixed, preset, levels, master) and takes you to Mix.\n"
        "     NEW: removing the guitar from the vocal mic is now OFF (it thinned the voice) - turn it on in Mix > Clean up.\n"
        "     NEW STYLE 'Studio Soul (your sound)' - now chosen for you: the exact sound of the Take 2 version Claude made,\n"
        "     produced right here (your presets kept exactly as tuned + a tone match against released songs + the Studio Soul master).\n"
        "     After export: 'Open folder' takes you straight to the files.\n"
        "     FIXED: long recordings - after 5:49 the reverb could add a metallic 'wind chime' sound until the end. Gone\n"
        "     (every effect is now tested to sound the same after 13 minutes as at the start).\n"
        "     NEW - GUITAR FIRST, THEN VOCAL (Guide / Setup): REC records your guitar on the studio mic AND the pickup at once\n"
        "     (two dry lines); then 'STEP 2: RECORD YOUR VOCAL' - you sing into the mic over your guitar. The AI then finishes it.\n"
        "     NEW - RECORDING LOG: every recording is checked - cuts, computer pops, holes, clipping - with the exact time.\n"
        "     It is in 'Recording log.txt' next to the take (and goes with 'For Claude: original WAVs') so any glitch can be traced.\n"
        "     The disk buffer is now ~22 s (was ~3 s): a slow moment on the disk (antivirus, OneDrive) no longer cuts the recording.\n"
        "     The screen no longer turns off while SpasiX is open.\n"
        "     NEW - KARAOKE (start screen): your own stage - find a song (YouTube or your karaoke file), your mic live with a\n"
        "     concert voice (my studio sound, concert hall, stage echo, pop shine, natural; Reverb / Echo / Volume), the mic\n"
        "     card lights up when your (wireless) mic is connected, ON AIR while you record, your karaoke songs in a list.\n"
        "     Songs open in Brave when you have it installed (it blocks the ads).\n"
        "     NEW LOOKS: 8 luxury looks (Obsidian Platinum, Noir Rouge, Sapphire Night, Carbon Neon, Mocha Brass, Amethyst Luxe,\n"
        "     Ivory Studio, Arctic White) - pick one and it's on right away, no question.\n"
        "     RECORDING, FIXED: every new part is lined up by itself (it measures how late it came in and moves it into place,\n"
        "     learning your computer's delay); recordings are never lost - deleting moves them to 'Recently deleted', Ctrl+Z\n"
        "     brings them back; drag the gold playhead right to 0:00; the big clock shows where you are; type the tempo;\n"
        "     '+ Add a part': 'Guitar on mic + pickup' records the same guitar on 2 lines; every lane says RECORDING /\n"
        "     READY / PLAYING / RECORDED; Pool > 'Continue' opens a take on the Record tab to add parts over it.\n"
        "     YOUR SOUND: the echo now waits while you sing and answers in the gaps ('Duck while singing' knob), a little more\n"
        "     depth and chest, a little less crisp. The AI repairs clipped peaks and sets your voice 4.5 dB over the guitar.\n"
        "     NEW: the screen no longer turns off while SpasiX is open (you play for minutes without touching the mouse).\n"
        "     MORE DEPTH: your vocal gets its chest back, a vocal plate in front of the soul hall and a thick 'record' density;\n"
        "     the guitar keeps its body and gets a wide stereo double; the tone match now adds missing body, not only cuts.\n"
        "     NEW presets made from your own sessions: 'VIP Vocal - Studio Mic Soul Depth', 'VIP Guitar - Pickup Natural Depth'\n"
        "     and 'VIP One Mic - Studio Mic Live Depth' (one mic for voice + guitar: more guitar body, no echo, no pumping).\n"
        "     NEW: no clicks or noise when you change presets or knobs; a busy computer no longer cuts the recording.\n"
        "     NEW POOL: 'DRY - as recorded' (nothing added at all) and 'FINISHED - exports'. 'For Claude' gives a small MP3\n"
        "     or the original WAVs (mic and pickup as separate files). Export while you keep listening.\n\n"
        "     If SpasiX ever closes by itself: next start it offers 'Pick up where I was' (same song, take, tab, position)\n"
        "     and rescues a recording that was cut off. A crash report is saved for Claude to fix it.\n\n"
        "     POOL: '+ Import files, folders or zips' (or drag files onto it) - dry recordings named 'Take 3 - Lead Vocal'\n"
        "     are rebuilt into their takes. Delete any take or song - your exports are always kept.\n\n"
        "     NEW - AUTOMATION (Mix > Effects > AUTOMATION): volume, pan and reverb of every track change over the song.\n"
        "     Click a line to add a point, drag it, double-click to remove. 'Record my moves': press Play and move a line.\n"
        "     'AI: ride the vocal' evens out your phrases; 'Big ending' opens the reverb on the last notes.\n"
        "     The AI Producer rides your vocal by itself. Automation goes into the export (the dry export stays as recorded).\n\n"
        "     NEW - SPASIX PRO TOOLS (our own, no FabFilter / Ozone needed):\n"
        "     - SpasiX Pro EQ: 8 points you drag on the LIVE picture of the sound; the other tracks behind it and red zones where\n"
        "       they fight; 'AI: make room'; 'Open big' for a full window. Add it from + Add effect.\n"
        "     - Multiband Compressor, and graphs on every compressor / limiter / de-esser ('Listen to the s sounds only').\n"
        "     - AI mix assistant (Mix, top): every track checked like an engineer - fights, rumble, mud, harshness, levels,\n"
        "       placement - each fix with its reason; tick and apply. The AI Producer uses it for bands too.\n"
        "     - Master: TONAL BALANCE against released songs of your style ('AI: match released songs'), WIDTH per band\n"
        "       (tight bass, open highs) with glue / limiter meters, and a REFERENCE song at your master's loudness.\n\n"
        "     NEW - GROUPS & ONE ROOM (Mix > Effects): like a real console. Every track plays through its group\n"
        "     (Vocals, Backing vocals, Guitars, Bass, Drums, Keys, Horns) with one fader, mute, solo and glue,\n"
        "     and ONE shared room makes the whole band sound like it played together. 'AI: organise my session' does it all;\n"
        "     the AI Producer does it by itself for 3 tracks or more. Import now knows bass, drums, keys, horns, backing vocals.\n\n"
        "4.  MIX - two separate worlds at the top of Effects:\n"
        "     SPASIX PRESETS & EFFECTS: presets (hover one to see what it's best for), VIP effects, modern touches, one tab per effect.\n"
        "     PRO PLUGINS: your FabFilter / Ozone / Waves. 'Find my plugins', '+ Add plugin', 'Put in the right order'.\n"
        "     Switch 'SpasiX sound' / 'Plugin sound' while it plays to compare.\n\n"
        "5.  New reverb (SpasiX Hall): smoother and richer - new knobs Distance, Bass decay, Movement. Hover any knob for what it does.\n\n"
        "6.  MASTER & EXPORT: exports never overwrite earlier ones ('... (2)'). 'Master plugins' for Ozone / Pro-L.\n\n"
        "Space = play / pause,  B = dry / produced,  F1 = all shortcuts,  F2 = this window again.");
}

void MainComponent::showShortcuts()
{
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Keyboard shortcuts",
        "PLAYING\n"
        "Space  -  Play / Pause (anywhere)\n"
        "Home  -  back to the start of the song\n"
        "R  -  Record (Record tab)\n"
        "B  -  switch DRY (as recorded) / PRODUCED\n\n"
        "EDITING THE TRACKS (click a track first)\n"
        "Drag across a track  -  select a part;  drag inside the selection  -  move it\n"
        "Ctrl + A  -  select the whole track (no track picked: the whole song)\n"
        "Delete / Backspace  -  remove the selected part\n"
        "Ctrl + Z  -  undo        Ctrl + Y  -  redo\n"
        "Double-click a track name  -  rename it\n"
        "Right-click a track  -  colour, instrument, input, remove\n\n"
        "VIEW\n"
        "Mouse wheel  -  scroll through many tracks\n"
        "Shift + wheel  -  move along the song;  Ctrl + wheel  -  zoom in / out\n\n"
        "SONG\n"
        "Ctrl + S  -  save\n"
        "F1  -  this list\n"
        "F2  -  what's new and how to use it");
}

void MainComponent::globalFocusChanged (juce::Component* focused)
{
    // Space must always play / stop: a clicked button, slider, list or menu never keeps the keyboard -
    // only places you type in (names) and the instrument keyboard do
    if (focused == nullptr || focused == this || ! isParentOf (focused)) return;
    for (auto* c = focused; c != nullptr && c != this; c = c->getParentComponent())
        if (dynamic_cast<juce::TextEditor*> (c) != nullptr       // typing a name
            || dynamic_cast<Timeline*> (c) != nullptr            // Delete / Ctrl+Z there - Space still reaches us
            || dynamic_cast<InstrumentPanel*> (c) != nullptr)    // playing notes on the computer keys
            return;
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr && safe->isShowing()) safe->grabKeyboardFocus(); });
}

void MainComponent::askKeepTheme (int previous)
{
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::Timer::callAfterDelay (350, [safe, previous]
    {
        if (safe == nullptr) return;
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Keep this look?",
            "This is SpasiX in '" + Theme::themeNames()[Theme::currentTheme()] + "'. Keep it, or go back to '" + Theme::themeNames()[previous] + "'.",
            "Keep it", "Go back", safe.getComponent(),
            juce::ModalCallbackFunction::create ([safe, previous] (int keep)
            {
                if (keep != 0 || safe == nullptr) return;
                safe->props().setValue ("theme", previous);
                safe->props().saveIfNeeded();
                rebuildStudioWindow (previous, -1);
            }));
    });
}

void MainComponent::runProducer (bool exportToo, bool askWhere)
{
    if (producer.isBusy() || engine.getSelectedTake() < 0) return;
    if (exportToo && Library::isUnnamed (engine.getSongName()))
    {
        // it will export: the song needs its name first (files are filed as "Song - Take 2 - date")
        NameSong::ensure (engine, [safe = juce::Component::SafePointer<MainComponent> (this), askWhere] { if (safe != nullptr) safe->runProducer (true, askWhere); });
        return;
    }
    if (exportToo && askWhere && ExportPlace::mode() != ExportPlace::PoolOnly)
    {
        // where should the finished song go? (asked before the work starts, not halfway)
        juce::Component::SafePointer<MainComponent> safe (this);
        ExportPlace::chooseDestination (produceChooser, [safe] (juce::File dest, bool go)
        {
            if (safe == nullptr || ! go) return;
            safe->startProducer (dest);
        });
        return;
    }
    startProducer (exportToo ? (ExportPlace::mode() == ExportPlace::Folder ? ExportPlace::folder() : juce::File()) : juce::File(), exportToo);
}

void MainComponent::startProducer (juce::File dest, bool exportToo)
{
    producerOverlay.setBounds (getLocalBounds());
    producerOverlay.toFront (false);
    juce::Component::SafePointer<MainComponent> safe (this);
    producer.run (exportToo, dest, [safe] (const juce::String& report)
    {
        if (safe == nullptr) return;
        safe->engine.setFxBypass (false);
        safe->sound.refreshAfterProducer();
        // the take is produced: the next step is the mix (the Record tab is one click away to re-record or cut)
        if (! report.startsWith ("Stopped") && safe->record.isShowing()) safe->goTo (&safe->sound);
    });
}

void MainComponent::checkForUpdate (bool userAsked)
{
    if (Updater::thisBuild() == 0) { home.setUpdateStatus ("a test build - it doesn't update itself", false); return; }
    home.setUpdateStatus ("checking for updates...", false);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::Thread::launch ([safe, userAsked]
    {
        const auto r = Updater::latest();
        juce::MessageManager::callAsync ([safe, r, userAsked]
        {
            if (safe == nullptr) return;
            if (r.build == 0) safe->home.setUpdateStatus ("couldn't reach GitHub - check the internet and try again", false);
            else if (! Updater::isNewer (r)) safe->home.setUpdateStatus ("up to date (newest is " + r.tag + ")", false);
            else safe->home.setUpdateStatus (r.tag + " is out!", true, r.tag);
            if (! Updater::isNewer (r))
            {
                if (userAsked && r.build > 0) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "SpasiX is up to date", "You have the newest version.");
                return;
            }
            safe->updateButton.setButtonText ("Update to " + r.tag);
            safe->updateButton.setVisible (true);
            safe->resized();   // make room for it in the header
            safe->resized();
        });
    });
}

void MainComponent::installUpdate()
{
    if (updateOverlay.isActive()) return;
    if (engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Update", "Finish recording first.");
        return;
    }
    engine.stop();
    engine.saveMix();
    updateOverlay.setBounds (getLocalBounds());
    updateOverlay.toFront (false);
    updateOverlay.start ("Updating SpasiX", false);
    updateOverlay.setProgress (0.0f, "Downloading the new version... your songs, presets and settings stay exactly where they are.");
    juce::Component::SafePointer<MainComponent> safe (this);
    auto* ov = &updateOverlay;
    juce::Thread::launch ([safe, ov]
    {
        const auto r = Updater::latest();
        const auto err = Updater::isNewer (r) ? Updater::prepare (r, [ov] (float p) { ov->setProgress (p, "Downloading the new version..."); })
                                              : juce::String ("You already have the newest version.");
        juce::MessageManager::callAsync ([safe, err, r]
        {
            if (safe == nullptr) return;
            if (err.isNotEmpty()) { safe->updateOverlay.finish (false, err); return; }
            safe->updateOverlay.finish (true, "SpasiX " + r.tag + " is ready. SpasiX closes now, updates itself and opens again in a few seconds.");
            juce::Timer::callAfterDelay (1800, []
            {
                if (Updater::launchSwap()) juce::JUCEApplication::getInstance()->quit();
            });
        });
    });
}

void MainComponent::saveProject()
{
    engine.saveMix();
    autoNote.clear();
    nextText.setText ("Saved '" + engine.getSongName() + "'.", juce::dontSendNotification);
}

void MainComponent::showPage (int i)
{
    CrashReport::step ("opened tab " + juce::String (i + 1));
    juce::Component* target = i >= 0 && i < (int) modePages.size() ? modePages[(size_t) i] : nullptr;
    for (auto* p : pages) p->setVisible (p == target);
    recButton.setVisible (target == &record);   // recording happens in the Record tab only
    // each step starts with what it's for: Record = your dry recording, Mix = produced, Master = produced + master
    // (the HEARING button / B key still switches any time)
    if (target == &record)      { engine.setFxBypass (true);  engine.setMasterPreview (false); }
    else if (target == &sound)  { engine.setFxBypass (false); engine.setMasterPreview (false); }
    else if (target == &master) { engine.setFxBypass (false); engine.setMasterPreview (true); }
    resized();
    updateNextStep();
    repaint();
}

void MainComponent::goTo (juce::Component* page)
{
    for (int i = 0; i < (int) modePages.size(); ++i) if (modePages[(size_t) i] == page) { tabs.setCurrent (i); return; }
}

void MainComponent::setMode (Mode m)
{
    mode = m;
    home.setVisible (m == Mode::Home);
    if (m == Mode::Home) { for (auto* p : pages) p->setVisible (false); home.toFront (false); }
    const bool rec = m == Mode::Record;
    sound.setSongMode (m == Mode::Import);
    if (rec)       { modePages = { &style, &setup, &record, &sound, &master, &pool }; tabs.setNames ({ "Style", "Setup", "Record", "Mix", "Master & Export", "Pool" }); }
    else if (m == Mode::Import) { modePages = { &style, &sound, &master, &pool }; tabs.setNames ({ "Style", "Mix", "Master & Export", "Pool" }); }
    else if (m == Mode::Karaoke) { modePages = { &karaoke, &pool }; tabs.setNames ({ "Karaoke", "Pool" }); }
    else modePages.clear();
    for (auto* c : std::initializer_list<juce::Component*> { &tabs, &nextText, &nextButton, &recButton, &playButton, &stopButton, &toStartButton, &fxButton, &overview,
                                                             &transportInfo, &meterL, &meterR, &homeButton, &saveButton, &volume, &volumeLabel })
        c->setVisible (m != Mode::Home);
    recButton.setVisible (false);
    guideButton.setVisible (rec);
    if (m == Mode::Karaoke) tabs.setCurrent (0);
    else if (m != Mode::Home) tabs.setCurrent (Styles::current() >= 0 ? 1 : 0);   // the Style step first, until you've chosen one
    if (rec && props().getBoolValue ("showGuide", true) && engine.getTakes().isEmpty())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->guide->open(); });
    resized();
    repaint();
}

void MainComponent::openCoach()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setNonOwned (&coach);
    coach.setSize (juce::jmin (1200, getWidth() - 80), juce::jmin (800, getHeight() - 80));
    coach.setVisible (true);
    o.dialogTitle = "AI check - your take";
    o.dialogBackgroundColour = Theme::bg0;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
    coach.analyseNow();
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster* src)
{
    deviceInfo.setText (engine.getDeviceSummary(), juce::dontSendNotification);
    if (src == &engine.getDeviceManager()) saveSettings();
    else if (std::abs (engine.getMeasuredLatencyMs() - (float) props().getDoubleValue ("headphoneDelayMs", -1.0)) > 0.5f) saveSettings();
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (guide != nullptr && guide->isVisible()) return false;
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))
    {
        // Undo anywhere: brings back the last deleted recording, or undoes the last edit
        if (engine.undoLast()) { autoNote = "Undone - it's back."; updateNextStep(); }
        return true;
    }
    if (k == juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)
        || k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0))
    {
        engine.redoEdit();   // Redo anywhere: Ctrl+Y or Ctrl+Shift+Z
        return true;
    }
    if (k == juce::KeyPress::spaceKey)
    {
        engine.getState() == AudioEngine::State::Stopped ? engine.startPlayback() : engine.pause();
        return true;
    }
    if (k == juce::KeyPress::homeKey) { engine.setPositionSec (0.0); return true; }
    if (k == juce::KeyPress::F1Key) { showShortcuts(); return true; }
    if (k == juce::KeyPress::F2Key) { showWhatsNew(); return true; }
    if ((k.getTextCharacter() == 'r' || k.getTextCharacter() == 'R') && recButton.isVisible()) { recButton.triggerClick(); return true; }
    if (k.getTextCharacter() == 'b' || k.getTextCharacter() == 'B') { fxButton.triggerClick(); return true; }
    if (k == juce::KeyPress ('s', juce::ModifierKeys::commandModifier, 0)) { saveProject(); return true; }
    return false;
}

void MainComponent::timerCallback()
{
    engine.pollRecordingLog();
    t += 1.0f / 30.0f;
    const auto st = engine.getState();
    juce::String s;
    switch (st)
    {
        case AudioEngine::State::Stopped:    s = "STOPPED"; break;
        case AudioEngine::State::CountIn:    s = "COUNT-IN"; break;
        case AudioEngine::State::Recording:  s = "RECORDING"; break;
        case AudioEngine::State::Playing:    s = "PLAYING"; break;
        case AudioEngine::State::SoundCheck: s = "SOUND CHECK"; break;
        case AudioEngine::State::Calibrating: s = "HEADPHONE TEST"; break;
    }
    const double pos = engine.getPositionSec();
    s << "   " << juce::String ((int) pos / 60).paddedLeft ('0', 2) << ":" << juce::String (std::fmod (pos, 60.0), 1).paddedLeft ('0', 4)
      << "   |   " << engine.getSongName();
    transportInfo.setText (s, juce::dontSendNotification);
    transportInfo.setColour (juce::Label::textColourId, st == AudioEngine::State::Recording ? Theme::red : Theme::text);
    recButton.setToggleState (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn, juce::dontSendNotification);
    {
        const bool pl = st == AudioEngine::State::Playing;
        if (playButton.playing != pl) { playButton.playing = pl; playButton.repaint(); }
    }

    // only the background strip in the header animates every frame - keeps CPU low
    repaint (header);
    if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) repaint();

    if (++saveCounter >= 60)   // every 2 s
    {
        saveCounter = 0;
        rememberPlace();
        CrashReport::context() = JUCE_APPLICATION_NAME_STRING " v" JUCE_APPLICATION_VERSION_STRING "  (build " + juce::String (SPASIX_BUILD_NUMBER) + ")  |  audio in: "
                                 + engine.getInputDeviceName() + "  |  out: " + engine.getOutputDeviceName() + "  |  state " + juce::String ((int) engine.getState());
        if (engine.consumeMixDirty()) engine.autosaveMix();
    }
    if ((saveCounter % 8) == 0) updateNextStep();
    {
        const juce::String saveText = engine.hasUnsavedChanges() ? "Save *" : "Saved";   // checked against the saved mix every 2 s
        if (saveButton.getButtonText() != saveText) saveButton.setButtonText (saveText);
    }
    if (engine.getFinishedTakeCount() != seenTakes)
    {
        seenTakes = engine.getFinishedTakeCount();
        autoNote.clear();
        auto check = engine.consumeRecordingCheck();   // cuts / pops / clipping found while recording, with times in the log
        if (const auto sync = engine.consumeSyncNote(); sync.isNotEmpty()) { check = check.isEmpty() ? sync : sync + "   " + check; saveSettings(); }
        if (mode == Mode::Record)
        {
            if (record.finishGuitarFirstVocal()) runProducer (false, false);   // guitar first: the vocal is in - now the AI finishes the whole song
            else if (record.guitarFirstWaitingForVocal())
                autoNote = "Guitar recorded on both lines. Now press 'STEP 2: RECORD YOUR VOCAL' - the AI finishes the song after your vocal.";
            else if (record.takeHandsFreeDone()) runProducer (true, false);   // hands-free: no questions, saved where you chose before                  // hands-free: the AI Producer finishes the song
            else if (props().getBoolValue ("autoPreset", true))
            {
                // a new song take: the AI Producer does everything - fills the computer's cuts, takes the guitar out of the
                // vocal mic, your favourite preset fitted to this recording, levels, master (nothing exported, nothing asked).
                // While you build a song track by track (layering), it only picks presets so your other tracks stay as they are.
                if (engine.isLayerMode()) sound.autoPickTake();
                else runProducer (false, false);
            }
            else sound.autoLevel (true);                                         // every take starts at the standard level
        }
        if (check.isNotEmpty())
        {
            autoNote = autoNote.isEmpty() ? check : autoNote + "   " + check;
            updateNextStep();
        }
    }
    {
        fxButton.setToggleState (! engine.isFxBypassed(), juce::dontSendNotification);
        const juce::String t = engine.isFxBypassed() ? "HEARING: DRY (as recorded)" : engine.isMasterPreview() ? "HEARING: PRODUCED + MASTER" : "HEARING: PRODUCED";
        if (fxButton.getButtonText() != t) fxButton.setButtonText (t);
    }
}

void MainComponent::updateNextStep()
{
    const auto st = engine.getState();
    juce::String text, button;
    nextAction = nullptr;
    auto* page = tabs.getCurrent() >= 0 && tabs.getCurrent() < (int) modePages.size() ? modePages[(size_t) tabs.getCurrent()] : nullptr;
    const bool haveTake = engine.getSelectedTake() >= 0;

    if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn)
        text = {};   // the red recording banner says it (text under it showed through)
    else if (mode == Mode::Karaoke)
    {
        text = page == &pool ? "Your songs, takes and exports - double-click to hear them."
                             : "Find a song, sing over it - your mic sounds like a concert. Record it to keep it.";
    }
    else if (page == &style)
    {
        text = "Step 1: pick the sound of your song (or let the AI decide). It sets the presets and the master for every take.";
        button = mode == Mode::Import ? "Next: Mix" : "Next: Setup";
        nextAction = [this] { goTo (mode == Mode::Import ? (juce::Component*) &sound : (juce::Component*) &setup); };
    }
    else if (mode == Mode::Import)
    {
        if (page == &sound)
        {
            text = "1. Press Play.  2. Drag a preset or effect onto your song (or click one).  3. Compare BEFORE / AFTER.  4. Master & Export.";
            button = "Next: Master & Export";
            nextAction = [this] { goTo (&master); };
        }
        else
        {
            text = "1. AI master (sets it up - press Play to hear it).  2. Name your song and Export the final song. Files land in the Exports folder.";
            button = "Back to Mix";
            nextAction = [this] { goTo (&sound); };
        }
    }
    else if (mode == Mode::Record)
    {
        if (engine.getDeviceManager().getCurrentAudioDevice() == nullptr || engine.getInputDeviceName().isEmpty())
        {
            text = "First: choose your mic / Scarlett and your headphones.";
            button = "Guided setup";
            nextAction = [this] { guide->open(); };
        }
        else if (page == &setup)
        {
            text = "Gear ready? Go record.";
            button = "Next: Record";
            nextAction = [this] { goTo (&record); };
        }
        else if (page == &record)
        {
            text = haveTake ? (autoNote.isNotEmpty() ? autoNote : juce::String ("Got a take you like? Make it sound great on the Mix tab."))
                            : "Press the big REC button (or R) and perform.";
            button = haveTake ? "Next: Mix" : "";
            if (haveTake) nextAction = [this] { goTo (&sound); };
        }
        else if (page == &sound)
        {
            text = "Drag a preset onto each track (or press AI: best sound), compare BEFORE / AFTER, then master.";
            button = "Next: Master & Export";
            nextAction = [this] { goTo (&master); };
        }
        else
        {
            text = "1. AI master (sets it up - press Play to hear it).  2. Name your song and Export the final song.";
            button = "Back to Mix";
            nextAction = [this] { goTo (&sound); };
        }
    }

    nextText.setText (text, juce::dontSendNotification);
    nextText.setColour (juce::Label::textColourId, st == AudioEngine::State::Recording ? Theme::red : Theme::text);
    nextButton.setButtonText (button);
    nextButton.setVisible (mode != Mode::Home && button.isNotEmpty());
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
    struct DropLast { MainComponent& m; juce::Graphics& g; ~DropLast() { m.drawDrop (g); } } dropLast { *this, g };   // the drop overlay is always on top
    const auto st = engine.getState();
    if (st != AudioEngine::State::Recording && st != AudioEngine::State::CountIn) return;

    // unmistakable recording state: pulsing red frame + banner
    const float a = 0.55f + 0.45f * std::sin (t * 5.0f);
    auto b = getLocalBounds().toFloat();
    g.setColour (Theme::red.withAlpha (0.5f * a));
    g.drawRect (b, 4.0f);
    auto banner = nextBar.toFloat();
    g.setColour (Theme::red.withAlpha (0.85f));
    g.fillRoundedRectangle (banner, 8.0f);
    g.setColour (juce::Colours::white);
    g.setFont (Theme::display (17.0f));
    const double pos = engine.getPositionSec();
    const juce::String clock = juce::String ((int) pos / 60) + ":" + juce::String (std::fmod (pos, 60.0), 1).paddedLeft ('0', 4);
    g.drawText (st == AudioEngine::State::CountIn ? "COUNT-IN  " + juce::String ((int) std::ceil (engine.getCountInRemainingBeats())) + "..."
                                                  : juce::String::charToString (0x25CF) + "  RECORDING   " + clock + "      press Space or Stop to finish",
                banner, juce::Justification::centred);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg0);

    // slow drifting colour orbs behind everything
    auto b = getLocalBounds().toFloat();
    auto orb = [&] (float cx, float cy, float rad, juce::Colour c)
    {
        juce::ColourGradient grad (c.withAlpha (0.16f), cx, cy, c.withAlpha (0.0f), cx + rad, cy, true);
        g.setGradientFill (grad);
        g.fillEllipse (cx - rad, cy - rad, rad * 2, rad * 2);
    };
    orb (b.getWidth() * (0.18f + 0.04f * std::sin (t * 0.3f)), b.getHeight() * 0.25f, b.getWidth() * 0.35f, Theme::violet);
    orb (b.getWidth() * (0.82f + 0.03f * std::cos (t * 0.25f)), b.getHeight() * 0.7f, b.getWidth() * 0.32f, Theme::magenta);
    orb (b.getWidth() * 0.55f, b.getHeight() * (0.1f + 0.03f * std::sin (t * 0.4f)), b.getWidth() * 0.22f, Theme::gold);

    // header = the window's title bar: a soft colour fade blended into the studio
    {
        auto hb = header.toFloat();
        juce::ColourGradient hg (Theme::bg1.interpolatedWith (Theme::violet, 0.18f), hb.getX(), 0,
                                 Theme::bg1.interpolatedWith (Theme::magenta, 0.14f), hb.getRight(), 0, false);
        hg.addColour (0.5, Theme::bg1.interpolatedWith (Theme::gold, 0.08f));
        g.setGradientFill (hg);
        g.fillRect (hb);
        juce::ColourGradient fade (juce::Colours::black.withAlpha (0.0f), 0, hb.getY(), Theme::bg0.withAlpha (0.55f), 0, hb.getBottom(), false);
        g.setGradientFill (fade);
        g.fillRect (hb);
        juce::ColourGradient glow (Theme::violet.withAlpha (0.0f), 0, 0, Theme::gold.withAlpha (0.0f), hb.getRight(), 0, false);
        glow.addColour (0.25, Theme::violet.withAlpha (0.7f));
        glow.addColour (0.55, Theme::gold.withAlpha (0.75f));
        glow.addColour (0.8, Theme::magenta.withAlpha (0.6f));
        g.setGradientFill (glow);
        g.fillRect (hb.withTop (hb.getBottom() - 1.5f));
    }
    // header: logo
    auto h = header.toFloat().reduced (20, 0);
    auto logo = h.removeFromLeft (340);
    g.drawImage (Theme::logo(), logo.removeFromLeft (44).withSizeKeepingCentre (44, 44), juce::RectanglePlacement::centred);
    logo.removeFromLeft (12);
    juce::ColourGradient lg (Theme::gold, logo.getX(), 0, Theme::violet.brighter (0.3f), logo.getX() + 160, 0, false);
    g.setGradientFill (lg);
    g.setFont (Theme::display (32.0f));
    g.drawText ("SpasiX", logo.removeFromLeft (124), juce::Justification::centredLeft);
    g.setColour (Theme::text);
    g.setFont (Theme::display (14.0f));
    g.drawText ("STUDIO", logo.removeFromLeft (74), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.0f, true));
    g.drawText (Updater::versionText(), logo, juce::Justification::centredLeft);

    // live "on air" dot when recording
    if (engine.getState() == AudioEngine::State::Recording)
    {
        const float a = 0.55f + 0.45f * std::sin (t * 6.0f);
        auto dot = juce::Rectangle<float> (12, 12).withCentre ({ (float) windowButtons.getX() - 18.0f, header.toFloat().getCentreY() });
        Theme::drawGlow (g, dot, Theme::red, 8.0f, a);
        g.setColour (Theme::red.withAlpha (a));
        g.fillEllipse (dot);
    }

    if (mode == Mode::Home) return;

    // next-step bar
    g.setColour (Theme::panelHi.withAlpha (0.85f));
    g.fillRoundedRectangle (nextBar.toFloat(), 8.0f);
    g.setColour (Theme::violet);
    g.fillRoundedRectangle (nextBar.toFloat().removeFromLeft (4.0f), 2.0f);

    // transport bar: the same colour fade as the header, a glowing line on top
    auto tr = transport.toFloat();
    juce::ColourGradient tg (Theme::bg1.interpolatedWith (Theme::magenta, 0.12f), tr.getX(), 0,
                             Theme::bg1.interpolatedWith (Theme::violet, 0.18f), tr.getRight(), 0, false);
    tg.addColour (0.5, Theme::bg1.interpolatedWith (Theme::gold, 0.07f));
    g.setGradientFill (tg);
    g.fillRect (tr);
    juce::ColourGradient tf (Theme::bg0.withAlpha (0.5f), 0, tr.getY(), juce::Colours::black.withAlpha (0.0f), 0, tr.getBottom(), false);
    g.setGradientFill (tf);
    g.fillRect (tr);
    juce::ColourGradient tl (Theme::magenta.withAlpha (0.0f), 0, 0, Theme::violet.withAlpha (0.0f), tr.getRight(), 0, false);
    tl.addColour (0.2, Theme::magenta.withAlpha (0.55f));
    tl.addColour (0.5, Theme::gold.withAlpha (0.7f));
    tl.addColour (0.8, Theme::violet.withAlpha (0.6f));
    g.setGradientFill (tl);
    g.fillRect (tr.withHeight (1.5f));
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (64);
    transport = r.removeFromBottom (56);
    auto tabArea = r.removeFromTop (62);
    tabs.setBounds (tabArea.reduced (16, 0).withSizeKeepingCentre (juce::jmin (220 * juce::jmax (1, (int) modePages.size()), tabArea.getWidth() - 32), tabArea.getHeight()));
    nextBar = r.removeFromTop (44).reduced (16, 4);
    {
        auto nb = nextBar;
        nextButton.setBounds (nb.removeFromRight (190));
        nb.removeFromRight (12);
        nextText.setBounds (nb.withTrimmedLeft (12));
    }
    for (auto* p : pages) p->setBounds (r);
    if (guide != nullptr) guide->setBounds (getLocalBounds());
    home.setBounds (getLocalBounds().withTrimmedTop (64));

    auto h = header.reduced (20, 0);
    windowButtons.setBounds (header.withTrimmedLeft (header.getWidth() - 150).reduced (6, 10));
    windowButtons.toFront (false);
    h.removeFromRight (140);
    {
        // the header buttons, right to left, only the ones that are showing - never on top of each other
        auto place = [&h] (juce::Component& b, int w)
        {
            if (! b.isVisible()) return;
            b.setBounds (h.removeFromRight (w).withSizeKeepingCentre (w, 34));
            h.removeFromRight (10);
        };
        place (guideButton, 150);
        place (homeButton, 110);
        place (saveButton, 110);
        place (keysButton, 116);
        place (updateButton, 200);
    }
    updateOverlay.setBounds (getLocalBounds());
    producerOverlay.setBounds (getLocalBounds());
    {
        // never under the logo / version: the device line gets what is left between them
        auto d = h.removeFromRight (560).withTrimmedRight (24);
        d.setLeft (juce::jmax (d.getX(), header.getX() + 20 + 360));
        deviceInfo.setBounds (d);
        deviceInfo.setMinimumHorizontalScale (0.7f);
    }

    auto t2 = transport.reduced (16, 10);
    // the transport, always in the same place: |< start   > play / pause   [] stop   o REC
    toStartButton.setBounds (t2.removeFromLeft (96).reduced (0, 2));
    t2.removeFromLeft (6);
    playButton.setBounds (t2.removeFromLeft (120).reduced (0, 2));
    t2.removeFromLeft (6);
    stopButton.setBounds (t2.removeFromLeft (100).reduced (0, 2));
    t2.removeFromLeft (6);
    if (recButton.isVisible()) { recButton.setBounds (t2.removeFromLeft (100).reduced (0, 2)); t2.removeFromLeft (6); }
    t2.removeFromLeft (8);
    fxButton.setBounds (t2.removeFromLeft (250));
    t2.removeFromLeft (16);
    auto meters = t2.removeFromRight (200);
    t2.removeFromRight (12);
    auto vol = t2.removeFromRight (210);
    volumeLabel.setBounds (vol.removeFromLeft (58));
    volume.setBounds (vol);
    meterL.setBounds (meters.removeFromTop (meters.getHeight() / 2).reduced (0, 3));
    meterR.setBounds (meters.reduced (0, 3));
    t2.removeFromRight (12);
    transportInfo.setBounds (t2.removeFromLeft (340));
    overview.setBounds (t2);
}

// ======================================================================= home screen

void HomeScreen::resized()
{
    auto r = getLocalBounds().toFloat().reduced (60, 40);
    r.removeFromTop (r.getHeight() * 0.22f);
    auto row = r.removeFromTop (juce::jmin (340.0f, r.getHeight() * 0.8f));
    const float gap = 26.0f;
    const float w = juce::jmin (380.0f, (row.getWidth() - 3 * gap) / 4.0f);
    auto all = row.withSizeKeepingCentre (w * 4 + 3 * gap, row.getHeight());
    for (int i : { 0, 1, 3, 2 }) { cards[i] = all.removeFromLeft (w); all.removeFromLeft (gap); }   // Record, Sing over, Karaoke, Import
    poolButton.setBounds (juce::Rectangle<int> (0, (int) row.getBottom() + 36, 420, 48).withCentre ({ getWidth() / 2, (int) row.getBottom() + 60 }));
    themeBox.setBounds (getWidth() - 260, getHeight() - 56, 220, 32);
    themeLabel.setBounds (themeBox.getBounds().translated (-130, 0).withWidth (122));
    updateCheck.setBounds (40, getHeight() - 56, 200, 32);
    versionLabel.setBounds (updateCheck.getRight() + 12, getHeight() - 56, juce::jmax (100, themeLabel.getX() - updateCheck.getRight() - 24), 32);
}

void HomeScreen::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (60, 40);
    auto title = r.removeFromTop (r.getHeight() * 0.22f);
    g.setColour (Theme::text);
    g.setFont (Theme::display (34.0f));
    g.drawText ("What are we making today?", title.removeFromTop (title.getHeight() * 0.62f), juce::Justification::centredBottom);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (16.0f));
    g.drawText ("Pick one - SpasiX shows only what you need for it.", title, juce::Justification::centredTop);

    const char* titles[4] = { "Record", "Sing over a song", "Import a song or video", "Karaoke" };
    const char* subs[4] = { "Sing and play through your Scarlett.\nRecord, shape the sound with presets, master and export.",
                            "Pick an instrumental / karaoke track (audio or video).\nHear it and your voice, record your vocal over it.",
                            "Work on a finished song or a video you already have.\nAdd presets and effects, AI-master it, export it.",
                            "Your own stage: find a song, your mic live\nwith a concert voice - wired or wireless." };
    const juce::Colour cols[4] = { Theme::red, Theme::magenta, Theme::gold, Theme::cyan };
    for (int i = 0; i < 4; ++i)
    {
        auto c = cards[i];
        const bool on = hover == i;
        if (on) Theme::drawGlow (g, c, cols[i], 18.0f, 0.6f + 0.2f * std::sin (t * 3.0f));
        g.setColour (on ? Theme::panelHi : Theme::panel);
        g.fillRoundedRectangle (c, 18.0f);
        g.setColour (on ? cols[i] : Theme::line);
        g.drawRoundedRectangle (c, 18.0f, on ? 2.5f : 1.2f);

        auto inner = c.reduced (30, 26);
        auto icon = inner.removeFromTop (inner.getHeight() * 0.45f).withSizeKeepingCentre (110, 110);
        g.setColour (cols[i].withAlpha (0.18f));
        g.fillEllipse (icon);
        g.setColour (cols[i]);
        if (i == 1)
        {
            // sing over: a music note
            auto a = icon.reduced (32);
            g.fillEllipse (juce::Rectangle<float> (a.getX(), a.getBottom() - 16, 20, 16));
            g.fillRect (juce::Rectangle<float> (a.getX() + 16, a.getY(), 5, a.getHeight() - 8));
            juce::Path flag;
            flag.startNewSubPath (a.getX() + 18, a.getY() + 2);
            flag.quadraticTo (a.getRight(), a.getY() + 8, a.getRight() - 4, a.getY() + 26);
            g.strokePath (flag, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else if (i == 0)
        {
            // record: a bold dot
            const float pulse = on ? 4.0f * std::sin (t * 4.0f) : 0.0f;
            g.fillEllipse (icon.reduced (30.0f - pulse));
        }
        else if (i == 3)
        {
            // karaoke: a mic with sound waves
            Theme::drawIcon (g, Theme::Icon::OneMic, icon.reduced (18), cols[i]);
        }
        else
        {
            // import: an arrow into a tray
            juce::Path p;
            auto a = icon.reduced (30);
            p.startNewSubPath (a.getCentreX(), a.getY());
            p.lineTo (a.getCentreX(), a.getBottom() - 12);
            p.startNewSubPath (a.getCentreX() - 16, a.getBottom() - 28);
            p.lineTo (a.getCentreX(), a.getBottom() - 12);
            p.lineTo (a.getCentreX() + 16, a.getBottom() - 28);
            p.startNewSubPath (a.getX(), a.getBottom() - 6);
            p.lineTo (a.getX(), a.getBottom() + 4);
            p.lineTo (a.getRight(), a.getBottom() + 4);
            p.lineTo (a.getRight(), a.getBottom() - 6);
            g.strokePath (p, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        inner.removeFromTop (10);
        g.setColour (Theme::text);
        g.setFont (Theme::display (24.0f));
        g.drawText (titles[i], inner.removeFromTop (36), juce::Justification::centred);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.5f));
        g.drawFittedText (subs[i], inner.toNearestInt(), juce::Justification::centredTop, 3);
    }
}

void HomeScreen::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int i = 0; i < 4; ++i) if (cards[i].contains (e.position)) h = i;
    if (h != hover) { hover = h; setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor); }
}

void HomeScreen::mouseUp (const juce::MouseEvent& e)
{
    for (int i = 0; i < 4; ++i) if (cards[i].contains (e.position) && onChoose) { onChoose (i == 3 ? 4 : i); return; }
}

// ============================================================== the header is the title bar
void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    draggingWindow = false;
    auto* w = getTopLevelComponent();
    if (w == nullptr || e.eventComponent != this || ! header.contains (e.getPosition())) return;
    if (WindowFrame::isEnlarged (*w)) return;   // enlarged: double-click to restore first
    draggingWindow = true;
    windowDragger.startDraggingComponent (w, e.getEventRelativeTo (w));
}

void MainComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (! draggingWindow) return;
    if (auto* w = getTopLevelComponent()) windowDragger.dragComponent (w, e.getEventRelativeTo (w), nullptr);
}

void MainComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.eventComponent != this || ! header.contains (e.getPosition())) return;
    if (auto* w = getTopLevelComponent()) { WindowFrame::toggle (*w); windowButtons.repaint(); }
}
