#include "VideoTools.h"
#include "Pages.h"

using namespace spasix;

static juce::String formatTime (double sec)
{
    const int m = (int) (sec / 60.0);
    const double s = sec - m * 60.0;
    return juce::String (m).paddedLeft ('0', 2) + ":" + juce::String (s, 1).paddedLeft ('0', 4);
}

// ======================================================================= record button

RecordButton::RecordButton (AudioEngine& e) : juce::Button ("Record"), engine (e)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startTimerHz (40);
}

void RecordButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto st = engine.getState();
    const bool rec = st == AudioEngine::State::Recording;
    const bool count = st == AudioEngine::State::CountIn;
    auto r = getLocalBounds().toFloat();
    const float size = juce::jmin (r.getWidth(), r.getHeight());
    auto circle = r.withSizeKeepingCentre (size, size).reduced (size * 0.16f);
    const auto c = circle.getCentre();

    // pulsing rings while recording
    if (rec || count)
    {
        for (int i = 0; i < 3; ++i)
        {
            const float t = std::fmod (phase * (count ? 2.0f : 1.0f) + (float) i / 3.0f, 1.0f);
            const float rad = circle.getWidth() * 0.5f * (1.0f + 0.45f * t);
            g.setColour (Theme::red.withAlpha (0.45f * (1.0f - t)));
            g.drawEllipse (juce::Rectangle<float> (rad * 2, rad * 2).withCentre (c), 2.5f);
        }
    }
    else if (over) Theme::drawGlow (g, circle, Theme::red, 10.0f, 0.6f);

    juce::ColourGradient grad (Theme::red.brighter (0.35f), c.x, circle.getY(), Theme::red.darker (0.55f), c.x, circle.getBottom(), false);
    g.setGradientFill (grad);
    g.fillEllipse (circle);
    g.setColour (juce::Colours::white.withAlpha (down ? 0.3f : 0.15f));
    g.drawEllipse (circle.reduced (2.0f), 2.0f);

    g.setColour (juce::Colours::white);
    if (rec)
    {
        g.fillRoundedRectangle (juce::Rectangle<float> (circle.getWidth() * 0.3f, circle.getWidth() * 0.3f).withCentre (c), 5.0f);
    }
    else if (count)
    {
        g.setFont (Theme::display (circle.getHeight() * 0.42f));
        g.drawText (juce::String ((int) std::ceil (engine.getCountInRemainingBeats())), circle, juce::Justification::centred);
    }
    else
    {
        g.setFont (Theme::display (circle.getHeight() * 0.2f));
        g.drawText ("REC", circle, juce::Justification::centred);
    }
}

// ======================================================================= track lane

TrackLane::TrackLane (AudioEngine& e, int t)
    : engine (e), track (t), meter ([&e, t] { return e.getState() == AudioEngine::State::Playing ? e.getTrackOutPeak (t) : e.getInputPeak (t); })
{
    addAndMakeVisible (meter);
    startTimerHz (30);
}

void TrackLane::resized() { meter.setBounds (getLocalBounds().removeFromRight (14).reduced (0, 8)); }

void TrackLane::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    r.removeFromRight (22);
    const auto& s = engine.getSession();
    const auto colour = track == 0 ? Theme::violet : Theme::gold;

    g.setColour (Theme::bg1);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (Theme::line);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);

    auto head = r.removeFromLeft (170).reduced (14, 10);
    g.setColour (colour);
    g.fillRoundedRectangle (head.removeFromLeft (4), 2);
    head.removeFromLeft (10);
    if (track < (int) s.tracks.size())
    {
        g.setColour (Theme::text);
        g.setFont (Theme::font (16.0f, true));
        g.drawText (juce::String (s.tracks[(size_t) track].name), head.removeFromTop (24), juce::Justification::centredLeft);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.5f));
        g.drawFittedText (toString (s.tracks[(size_t) track].source), head.removeFromTop (34).toNearestInt(), juce::Justification::topLeft, 2);
        g.drawText ("Input " + juce::String (s.tracks[(size_t) track].inputChannel + 1), head.removeFromTop (18), juce::Justification::centredLeft);
    }

    auto wave = r.reduced (8, 10);
    const auto st = engine.getState();
    const auto* loaded = engine.getLoadedTrack (track);
    if (st != AudioEngine::State::Recording && st != AudioEngine::State::CountIn && loaded != nullptr)
    {
        const double len = loaded->getNumSamples() / engine.getSampleRate();
        drawWaveform (g, wave, *loaded, colour, st == AudioEngine::State::Playing && len > 0 ? engine.getPositionSec() / len : -1.0);
    }
    else
    {
        // live scrolling input
        engine.getInputHistory (track, hist);
        const float mid = wave.getCentreY(), half = wave.getHeight() * 0.5f;
        const float dx = wave.getWidth() / (float) hist.size();
        juce::Path p;
        p.startNewSubPath (wave.getX(), mid);
        for (size_t i = 0; i < hist.size(); ++i) p.lineTo (wave.getX() + (float) i * dx, mid - std::sqrt (juce::jmin (1.0f, hist[i])) * half);
        for (size_t i = hist.size(); i-- > 0;) p.lineTo (wave.getX() + (float) i * dx, mid + std::sqrt (juce::jmin (1.0f, hist[i])) * half);
        p.closeSubPath();
        const auto c = st == AudioEngine::State::Recording ? Theme::red : colour;
        juce::ColourGradient grad (c.withAlpha (0.9f), wave.getRight(), mid, c.withAlpha (0.1f), wave.getX(), mid, false);
        g.setGradientFill (grad);
        g.fillPath (p);
        g.setColour (Theme::line);
        g.drawHorizontalLine ((int) mid, wave.getX(), wave.getRight());
    }
}

// ======================================================================= record page

RecordPage::RecordPage (AudioEngine& e) : engine (e), recButton (e)
{
    timeline.setRecordingsOnly (true);
    songLabel.setFont (Theme::font (12.0f, true));
    songLabel.setColour (juce::Label::textColourId, Theme::textDim);
    songName.setText (engine.getSongName(), false);
    songName.setFont (Theme::font (18.0f, true));
    songName.onReturnKey = [this] { engine.setSongName (songName.getText()); takeList.updateContent(); rebuildLanes(); };
    songName.onFocusLost = songName.onReturnKey;

    bpm.onChange = [this] (double) { pushTempo(); };
    clickToggle.onClick = [this] { engine.setClick (clickToggle.getToggleState()); pushTempo(); };
    countInToggle.setToggleState (engine.isCountInOn(), juce::dontSendNotification);
    countInToggle.onClick = [this] { engine.setCountIn (countInToggle.getToggleState()); };
    monitorToggle.setToggleState (engine.isMonitoring(), juce::dontSendNotification);
    monitorToggle.onClick = [this]
    {
        const bool on = monitorToggle.getToggleState();
        if (on && engine.isFeedbackRisk())
        {
            monitorToggle.setToggleState (false, juce::dontSendNotification);
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Hear myself",
                "The laptop mic would hear itself through the laptop speakers - that's the echo / howling.\n\nPlug in headphones first.");
            return;
        }
        if (on && engine.isBluetoothOutput())
        {
            monitorToggle.setToggleState (false, juce::dontSendNotification);
            const float ms = engine.getMeasuredLatencyMs();
            Theme::confirm ("Hear yourself on Bluetooth",
                "Bluetooth headphones play everything about " + juce::String (ms > 0 ? juce::roundToInt (ms) : 220)
                    + " ms late, so you'll hear your own voice slightly behind you - like a short echo.\n\n"
                      "Your recording is NOT affected: SpasiX lines every take up using your headphone delay.\n"
                      "If the echo throws you off, switch this off again or lift one ear cup.",
                "Hear myself anyway", [this]
                {
                    engine.setMonitoring (true);
                    monitorToggle.setToggleState (true, juce::dontSendNotification);
                });
            return;
        }
        engine.setMonitoring (on);
    };
    monitorFxToggle.setToggleState (engine.isMonitorFx(), juce::dontSendNotification);
    monitorFxToggle.onClick = [this] { engine.setMonitorFx (monitorFxToggle.getToggleState()); };

    recButton.onClick = [this]
    {
        const auto st = engine.getState();
        if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) engine.stop();
        else
        {
            engine.setSongName (songName.getText());
            if (! engine.startRecording())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Can't record",
                                                        "Could not create the take folder in Documents/SpasiX Studio.");
        }
    };
    playButton.onClick = [this] { engine.startPlayback(); };
    stopButton.onClick = [this] { engine.stop(); };
    playButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));

    timeLabel.setFont (Theme::display (40.0f));
    timeLabel.setJustificationType (juce::Justification::centred);
    timeLabel.setColour (juce::Label::textColourId, Theme::text);
    stateLabel.setFont (Theme::font (14.0f, true));
    stateLabel.setJustificationType (juce::Justification::centred);

    loadBacking.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    loadBacking.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose a backing track", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                       "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
        {
            const auto f = fc.getResult();
            if (f == juce::File()) return;
            const auto err = engine.loadBackingTrack (f);
            if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Backing track", err);
        });
    };
    clearBacking.onClick = [this] { engine.clearBackingTrack(); };
    backingLabel.setFont (Theme::font (13.0f));
    backingVolume.setSliderStyle (juce::Slider::LinearHorizontal);
    backingVolume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 18);
    backingVolume.setRange (-30.0, 6.0, 0.5);
    backingVolume.setTextValueSuffix (" dB");
    backingVolume.setValue (engine.getBackingGainDb(), juce::dontSendNotification);
    backingVolume.onValueChange = [this] { engine.setBackingGainDb ((float) backingVolume.getValue()); };
    for (auto* c : std::initializer_list<juce::Component*> { &loadBacking, &clearBacking, &backingLabel, &backingVolume })
        addAndMakeVisible (c);

    addAndMakeVisible (timeline);
    importButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    importButton.onClick = [this] { importAudio(); };
    deleteButton.onClick = [this] { deleteTake(); };
    addAndMakeVisible (importButton);
    addAndMakeVisible (deleteButton);

    takeList.setModel (this);
    takeList.setRowHeight (54);
    takeList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    for (auto* c : std::initializer_list<juce::Component*> { &songLabel, &songName, &bpm, &clickToggle, &countInToggle, &monitorToggle,
                                                             &monitorFxToggle, &recButton, &playButton, &stopButton, &timeLabel, &stateLabel, &takeList })
        addAndMakeVisible (c);

    engine.addChangeListener (this);
    rebuildLanes();
    changeListenerCallback (nullptr);
    startTimerHz (20);
}

RecordPage::~RecordPage() { engine.removeChangeListener (this); }

void RecordPage::pushTempo()
{
    auto s = engine.getSession();
    // with the click off you play in free time: no grid, no count-in, no timing judgement
    s.bpm = clickToggle.getToggleState() ? bpm.slider.getValue() : 0.0;
    engine.setSession (s);
}

void RecordPage::rebuildLanes() { resized(); }

static juce::String guessRole (const juce::File& f)
{
    const auto n = f.getFileNameWithoutExtension().toLowerCase();
    if (n.contains ("vox") || n.contains ("vocal") || n.contains ("voice") || n.contains ("lead")) return "Lead Vocal";
    if (n.contains ("gtr") || n.contains ("guitar")) return "Guitar";
    if (n.contains ("beat") || n.contains ("instrumental") || n.contains ("backing") || n.contains ("karaoke") || n.contains ("mix")) return "Backing / beat";
    return VideoTools::isVideo (f) ? "Lead Vocal" : "Instrument";
}

void RecordPage::importAudio()
{
    chooser = std::make_unique<juce::FileChooser> ("Import your recordings (vocals, guitar, beats...)",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;" + VideoTools::videoWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
                          [this] (const juce::FileChooser& fc)
    {
        auto files = fc.getResults();
        if (files.isEmpty()) return;
        while (files.size() > 8) files.removeLast();

        const juce::StringArray roleNames { "Full song (stereo)", "Lead Vocal", "Guitar", "Instrument", "Backing / beat" };
        auto* w = new juce::AlertWindow ("Import into a new take",
                                         "What is on each file? SpasiX puts each one on the timeline, in sync.\n"
                                         "Full song: a finished mix - you hear it, shape it on the Master tab and export it.\n"
                                         "Vocal / guitar / instrument: separate tracks - each gets its own presets, AI chain and mix controls.\n"
                                         "Videos: SpasiX edits their sound - export from the Master tab to get the video back with the new sound.",
                                         juce::MessageBoxIconType::QuestionIcon);
        for (int i = 0; i < files.size(); ++i)
        {
            w->addComboBox ("f" + juce::String (i), roleNames, files[i].getFileName());
            if (auto* cb = w->getComboBoxComponent ("f" + juce::String (i)))
            {
                // one file with no hint in its name is almost always a whole song
                auto role = guessRole (files[i]);
                if (files.size() == 1 && (role == "Instrument" || VideoTools::isVideo (files[i]))) role = "Full song (stereo)";
                cb->setSelectedItemIndex (juce::jmax (0, roleNames.indexOf (role)));
            }
        }
        w->addButton ("Import", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, files] (int result)
        {
            if (result != 1) return;
            juce::StringArray roles;
            for (int i = 0; i < files.size(); ++i)
                if (auto* cb = w->getComboBoxComponent ("f" + juce::String (i))) roles.add (cb->getText());
            stateLabel.setText ("IMPORTING...", juce::dontSendNotification);
            juce::MouseCursor::showWaitCursor();
            const auto err = engine.importAudioAsTake (files, roles);
            juce::MouseCursor::hideWaitCursor();
            if (err.isEmpty() && onImported) onImported (roles.size() == 1 && roles[0].startsWith ("Full song") ? files[0] : juce::File());
            if (err.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import", err);
        }), true);
    });
}

void RecordPage::deleteTake()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0) return;
    const auto t = engine.getTakes()[sel];
    Theme::confirm ("Delete Take " + juce::String (t.number) + "?",
                    "The recording, its AI stems and analysis will be removed from your computer. This can't be undone.",
                    "Delete", [this, folder = t.folder]
    {
        engine.stop();
        folder.deleteRecursively();
        engine.scanTakesOnDisk();
        if (engine.getTakes().size() > 0) engine.selectTake (engine.getTakes().size() - 1);
    });
}

void RecordPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    monitorToggle.setToggleState (engine.isMonitoring(), juce::dontSendNotification);
    backingLabel.setText (engine.hasBackingTrack() ? "Backing: " + engine.getBackingName() : "No backing track", juce::dontSendNotification);
    backingLabel.setColour (juce::Label::textColourId, engine.hasBackingTrack() ? Theme::green : Theme::textDim);
    clearBacking.setVisible (engine.hasBackingTrack());
    backingVolume.setVisible (engine.hasBackingTrack());
    backingVolume.setValue (engine.getBackingGainDb(), juce::dontSendNotification);
    takeList.updateContent();
    {
        const auto rows = recordedTakes();
        const auto it = std::find (rows.begin(), rows.end(), engine.getSelectedTake());
        if (it != rows.end()) takeList.selectRow ((int) (it - rows.begin()), true, true);
        else takeList.deselectAllRows();
    }
    takeList.repaint();
}

void RecordPage::checkInputs()
{
    const auto chk = engine.takeInputCheck();
    if (! chk.pending || chk.take < 0 || chk.take >= engine.getTakes().size()) return;
    const auto take = engine.getTakes()[chk.take];
    const auto& sess = engine.getSession();
    auto inputOf = [&] (int t) { return "Input " + juce::String ((t < (int) sess.tracks.size() ? sess.tracks[(size_t) t].inputChannel : t) + 1); };
    auto nameOf = [&] (int t) { return t < take.trackNames.size() ? take.trackNames[t] : "Track " + juce::String (t + 1); };

    if (! chk.thin.empty() || ! chk.quiet.empty())
    {
        const int t = ! chk.thin.empty() ? chk.thin.front() : chk.quiet.front();
        const bool thin = ! chk.thin.empty();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
            thin ? "Your vocal sounds thin (like a phone)" : "Your vocal was recorded very quietly",
            juce::String (thin ? "The '" + nameOf (t) + "' track (" + inputOf (t) + ") has almost no low end or no top end - the way an old phone sounds.\n"
                                 "That comes from the hook-up, not from SpasiX (recordings are dry). Check:\n\n"
                               : "The '" + nameOf (t) + "' track (" + inputOf (t) + ") is very quiet, so it will sound weak and noisy when it's turned up.\n\n")
            + "1.  Is the vocal mic really in " + inputOf (t) + "? If it's in the other input, press SWAP in Setup.\n"
              "2.  INST must be OFF on the mic's input (the INST light on the Scarlett). INST is only for the guitar.\n"
              "3.  Condenser mic: 48V ON.  SM7B / SM58: 48V OFF.\n"
              "4.  Turn the mic's GAIN knob up until the ring is green when you sing loud. Sing 5-15 cm from the mic.\n"
              "5.  In Setup, 'Record from' must be the Scarlett (Analogue 1 + 2), not the headphones' or laptop's mic.\n\n"
              "Then press Sound Check in Setup and sing - the vocal meter should move well.");
        if (chk.silent.empty() || chk.active.empty()) return;
    }
    if (chk.active.size() == 1)
    {
        const int a = chk.active.front();
        juce::StringArray silent;
        for (int t : chk.silent) silent.add (nameOf (t) + " (" + inputOf (t) + ")");
        auto* w = new juce::AlertWindow ("Only " + inputOf (a) + " had sound",
            "This take only has sound on " + inputOf (a) + " - the '" + nameOf (a) + "' track.\n"
            + silent.joinIntoString (", ") + " recorded silence.\n\nWhat was plugged into " + inputOf (a) + "?\n"
            "SpasiX will name and treat the track correctly, remove the silent one, and record the same way next time.",
            juce::MessageBoxIconType::QuestionIcon);
        w->addButton ("My guitar", 1);
        w->addButton ("My voice / mic", 2);
        w->addButton ("Leave it", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        const int takeIndex = chk.take;
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, takeIndex, a] (int r)
        {
            if (r == 1) engine.keepOnlyTrack (takeIndex, a, spasix::SourceType::AcousticGuitarDI, "Guitar");
            else if (r == 2) engine.keepOnlyTrack (takeIndex, a, spasix::SourceType::Vocal, "Lead Vocal");
        }), true);
    }
    else
    {
        juce::StringArray silent;
        for (int t : chk.silent) silent.add (nameOf (t));
        const auto list = chk.silent;
        const int takeIndex = chk.take;
        Theme::confirm ("Silent track", silent.joinIntoString (", ") + " recorded silence (nothing plugged in, or the gain is down). Remove it from this take?",
                        "Remove", [this, takeIndex, list]
                        {
                            for (auto it = list.rbegin(); it != list.rend(); ++it) engine.deleteTrack (takeIndex, *it);
                        });
    }
}

void RecordPage::timerCallback()
{
    if (engine.getState() == AudioEngine::State::Stopped) checkInputs();
    const auto st = engine.getState();
    timeLabel.setText (formatTime (engine.getPositionSec()), juce::dontSendNotification);
    juce::String s;
    juce::Colour c = Theme::textDim;
    switch (st)
    {
        case AudioEngine::State::Stopped:    s = engine.getSelectedTake() >= 0 ? "TAKE " + juce::String (engine.getTakes()[engine.getSelectedTake()].number) + " LOADED" : "READY"; break;
        case AudioEngine::State::CountIn:    s = "COUNT-IN"; c = Theme::amber; break;
        case AudioEngine::State::Recording:  s = "RECORDING"; c = Theme::red; break;
        case AudioEngine::State::Playing:    s = "PLAYING"; c = Theme::green; break;
        case AudioEngine::State::SoundCheck: s = "SOUND CHECK"; c = Theme::cyan; break;
        case AudioEngine::State::Calibrating: s = "HEADPHONE TEST"; c = Theme::cyan; break;
    }
    stateLabel.setText (s, juce::dontSendNotification);
    stateLabel.setColour (juce::Label::textColourId, c);
}

// imported finished songs live on the Song tab; Record lists recordings (and imported multitracks)
std::vector<int> RecordPage::recordedTakes() const
{
    std::vector<int> out;
    for (int i = 0; i < engine.getTakes().size(); ++i) if (! engine.getTakes()[i].trackFiles.isEmpty()) out.push_back (i);
    return out;
}

int RecordPage::getNumRows() { return (int) recordedTakes().size(); }

void RecordPage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto rows = recordedTakes();
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& t = engine.getTakes().getReference (rows[(size_t) row]);
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (4, 3);
    g.setColour (selected ? Theme::violet.withAlpha (0.28f) : Theme::bg1);
    g.fillRoundedRectangle (r, 8.0f);
    if (selected) { g.setColour (Theme::violet); g.drawRoundedRectangle (r, 8.0f, 1.2f); }

    auto inner = r.reduced (12, 6);
    // best score among analysed tracks
    int score = -1;
    for (auto& rep : t.reports) if (rep.has_value()) score = score < 0 ? rep->score : juce::jmin (score, rep->score);
    if (score >= 0)
    {
        auto b = inner.removeFromRight (46).withSizeKeepingCentre (46, 26);
        const auto c = score >= 80 ? Theme::green : (score >= 55 ? Theme::amber : Theme::red);
        g.setColour (c.withAlpha (0.2f)); g.fillRoundedRectangle (b, 13.0f);
        g.setColour (c); g.setFont (Theme::font (13.0f, true));
        g.drawText (juce::String (score), b, juce::Justification::centred);
    }
    g.setColour (Theme::text);
    g.setFont (Theme::font (15.0f, true));
    g.drawText ("Take " + juce::String (t.number), inner.removeFromTop (22), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.5f));
    g.drawText (formatTime (t.lengthSec) + "   " + t.recorded.toString (true, true, false), inner, juce::Justification::centredLeft);
}

void RecordPage::visibilityChanged()
{
    // imported songs live on the Song tab: coming back here shows your latest recording
    if (! isVisible() || engine.getState() != AudioEngine::State::Stopped) return;
    const auto rows = recordedTakes();
    const int sel = engine.getSelectedTake();
    if (sel >= 0 && std::find (rows.begin(), rows.end(), sel) == rows.end() && ! rows.empty()) engine.selectTake (rows.back());
}

void RecordPage::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    const auto rows = recordedTakes();
    if (row >= 0 && row < (int) rows.size() && engine.getState() == AudioEngine::State::Stopped) engine.selectTake (rows[(size_t) row]);
}

void RecordPage::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    const auto rows = recordedTakes();
    if (row >= 0 && row < (int) rows.size() && engine.selectTake (rows[(size_t) row])) engine.startPlayback();
}

void RecordPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, controlPanel.toFloat(), "Session", Theme::violet);
    Theme::drawPanel (g, lanePanel.toFloat(), "Arrange  -  click anywhere to jump there", Theme::gold);
    Theme::drawPanel (g, takePanel.toFloat(), "Takes", Theme::cyan);

    if (engine.getTakes().isEmpty())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (13.5f));
        g.drawFittedText ("No takes yet.\nPress REC - every take is saved automatically in Documents/SpasiX Studio.",
                          takePanel.reduced (20).withTrimmedTop (40), juce::Justification::centredTop, 4);
    }
}

void RecordPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    takePanel = r.removeFromRight (300).withTrimmedLeft (12);
    auto mainArea = r;
    controlPanel = mainArea.removeFromTop (270);
    mainArea.removeFromTop (12);
    lanePanel = mainArea;

    {
        auto c = controlPanel.reduced (20, 14);
        c.removeFromTop (30);
        auto backingRow = c.removeFromBottom (32);
        loadBacking.setBounds (backingRow.removeFromLeft (190));
        backingRow.removeFromLeft (10);
        clearBacking.setBounds (backingRow.removeFromLeft (90));
        backingRow.removeFromLeft (10);
        backingLabel.setBounds (backingRow.removeFromLeft (300));
        backingVolume.setBounds (backingRow.removeFromLeft (260));
        c.removeFromBottom (6);
        auto left = c.removeFromLeft (300);
        songLabel.setBounds (left.removeFromTop (18));
        songName.setBounds (left.removeFromTop (36));
        left.removeFromTop (10);
        auto toggles = left;
        for (auto* t : { &clickToggle, &countInToggle, &monitorToggle, &monitorFxToggle })
            t->setBounds (toggles.removeFromTop (28));
        bpm.setBounds (c.removeFromLeft (120).withSizeKeepingCentre (110, 120));

        auto transport = c;
        auto recArea = transport.removeFromLeft (170);
        recButton.setBounds (recArea.withSizeKeepingCentre (160, 160));
        auto right = transport.reduced (10, 10);
        timeLabel.setBounds (right.removeFromTop (60));
        stateLabel.setBounds (right.removeFromTop (24));
        right.removeFromTop (10);
        auto btns = right.removeFromTop (40).withSizeKeepingCentre (240, 40);
        playButton.setBounds (btns.removeFromLeft (115));
        btns.removeFromLeft (10);
        stopButton.setBounds (btns);
    }
    {
        auto l = lanePanel.reduced (20, 14);
        l.removeFromTop (30);
        timeline.setBounds (l);
    }
    auto tp = takePanel.reduced (12, 14).withTrimmedTop (34);
    deleteButton.setBounds (tp.removeFromBottom (34));
    tp.removeFromBottom (8);
    importButton.setBounds (tp.removeFromBottom (34));
    tp.removeFromBottom (8);
    takeList.setBounds (tp);
}
