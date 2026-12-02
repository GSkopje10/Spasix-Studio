#include "spasix/Recipe.h"
#include "PartGuess.h"
#include "VideoTools.h"
#include "Pages.h"
#include "SettingsIO.h"
#include "Producer.h"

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
    timeline.setSessionOnly (true);
    timeline.setEditable (true);
    songLabel.setFont (Theme::font (12.0f, true));
    songLabel.setColour (juce::Label::textColourId, Theme::textDim);
    songName.setText (engine.getSongName(), false);
    songName.setFont (Theme::font (18.0f, true));
    songName.onReturnKey = [this] { engine.setSongName (songName.getText()); takeList.updateContent(); rebuildLanes(); };
    songName.onFocusLost = songName.onReturnKey;
    songName.setTextToShowWhenEmpty ("Song name", Theme::textDim);
    songName.setTooltip ("The song. Every take, track and export is filed under it in the Library.");
    artistName.setTextToShowWhenEmpty ("Artist", Theme::textDim);
    artistName.setTooltip ("Who is recording (you, a friend, a band) - saved with the song and every take.");
    artistName.setText (engine.getArtist(), false);
    artistName.onReturnKey = [this] { engine.setArtist (artistName.getText()); };
    artistName.onFocusLost = artistName.onReturnKey;
    sessionField.setTextToShowWhenEmpty ("Session (e.g. Living room, 2 Dec)", Theme::textDim);
    sessionField.setTooltip ("The recording session - every take you record now carries this name in the Library.");
    sessionField.onReturnKey = [this] { engine.setSessionName (sessionField.getText()); };
    sessionField.onFocusLost = sessionField.onReturnKey;
    for (auto* ed : { &artistName, &sessionField }) { ed->setFont (Theme::font (14.0f)); addAndMakeVisible (ed); }

    bpm.onChange = [this] (double) { pushTempo(); };
    // the tempo is typed in: a clear box under the knob - click, type 96, Enter
    bpm.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 92, 26);
    bpm.slider.setColour (juce::Slider::textBoxBackgroundColourId, Theme::panelHi);
    bpm.slider.setColour (juce::Slider::textBoxOutlineColourId, Theme::gold);
    bpm.slider.setColour (juce::Slider::textBoxTextColourId, Theme::text);
    bpm.slider.setTooltip ("Tempo: turn the knob, or click the number and type it (e.g. 96) and press Enter.");
    clickToggle.onClick = [this] { engine.setClick (clickToggle.getToggleState()); pushTempo(); };
    countInToggle.setToggleState (engine.isCountInOn(), juce::dontSendNotification);
    countInToggle.onClick = [this] { engine.setCountIn (countInToggle.getToggleState()); };

    // ---- click & tempo
    clickLabel.setFont (Theme::font (11.0f, true));
    clickLabel.setColour (juce::Label::textColourId, Theme::textDim);
    tapButton.setTooltip ("Tap along with the song (4 taps or more): SpasiX sets the tempo and switches the click on.");
    tapButton.onClick = [this]
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (! taps.empty() && now - taps.back() > 2000.0) taps.clear();   // a pause starts a new count
        taps.push_back (now);
        if (taps.size() > 8) taps.erase (taps.begin());
        if (taps.size() >= 3)
        {
            const double avg = (taps.back() - taps.front()) / (double) (taps.size() - 1);
            const double tempo = juce::jlimit (40.0, 220.0, 60000.0 / avg);
            bpm.slider.setValue (std::round (tempo), juce::dontSendNotification);
            if (! clickToggle.getToggleState()) { clickToggle.setToggleState (true, juce::dontSendNotification); engine.setClick (true); }
            pushTempo();
        }
        tapButton.setButtonText (taps.size() < 3 ? "Tap... (" + juce::String ((int) taps.size()) + ")" : juce::String (juce::roundToInt (bpm.slider.getValue())) + " bpm - tap again");
    };
    resetTempo.setTooltip ("Back to 90 bpm, 4/4 (double-click any knob to reset it, too).");
    resetTempo.onClick = [this]
    {
        taps.clear();
        tapButton.setButtonText ("Tap tempo");
        bpm.slider.setValue (90.0, juce::dontSendNotification);
        signatureBox.setSelectedId (4, juce::sendNotificationSync);
        pushTempo();
    };
    addAndMakeVisible (resetTempo);
    // hear the click (at the tempo and time signature you set) before you record; REC / Play take over from it
    clickListen.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    clickListen.setTooltip ("Plays the metronome on its own so you can feel the tempo first. Press again to stop - or just press REC.");
    clickListen.onClick = [this]
    {
        const bool on = ! engine.isClickPreview();
        if (on && engine.getState() != AudioEngine::State::Stopped) return;
        engine.setClickPreview (on);
        clickListen.setButtonText (on ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xa0 Stop the click")) : juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 Listen to the click")));
    };
    addAndMakeVisible (clickListen);
    findTempo.setTooltip ("Play your song for a while: SpasiX tells you the tempo you play at and how steady it is - then sets the click to it (or tells you a click isn't needed).");
    findTempo.onClick = [this] { openTempoFinder(); };
    addAndMakeVisible (findTempo);
    signatureBox.addItem ("4/4 time", 4);
    signatureBox.addItem ("3/4 time (waltz)", 3);
    signatureBox.addItem ("6/8 time", 6);
    signatureBox.addItem ("2/4 time", 2);
    signatureBox.setSelectedId (juce::jlimit (2, 6, engine.getSession().beatsPerBar), juce::dontSendNotification);
    signatureBox.onChange = [this]
    {
        auto s = engine.getSession();
        s.beatsPerBar = signatureBox.getSelectedId();
        engine.setSession (s, true);
    };
    countInBars.addItem ("1 bar count-in", 1);
    countInBars.addItem ("2 bars count-in", 2);
    countInBars.setSelectedId (engine.getCountInBars(), juce::dontSendNotification);
    countInBars.onChange = [this] { engine.setCountInBars (countInBars.getSelectedId()); };
    clickSound.addItem ("Click: wood block", 2);
    clickSound.addItem ("Click: beep", 1);
    clickSound.addItem ("Click: hi-hat", 3);
    clickSound.addItem ("Click: rim knock", 4);
    clickSound.setSelectedId (engine.getClickSound() + 1, juce::dontSendNotification);
    clickSound.onChange = [this] { engine.setClickSound (clickSound.getSelectedId() - 1); };
    clickVolume.setSliderStyle (juce::Slider::LinearHorizontal);
    clickVolume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 18);
    clickVolume.setRange (-30.0, 6.0, 0.5);
    clickVolume.setTextValueSuffix (" dB");
    clickVolume.setValue (engine.getClickVolumeDb(), juce::dontSendNotification);
    clickVolume.setTooltip ("How loud the click is in your headphones. It is never recorded.");
    clickVolume.onValueChange = [this] { engine.setClickVolumeDb ((float) clickVolume.getValue()); };
    punchToggle.setTooltip ("Only fixing the second verse? Click where it starts on the arrange, then REC: the count-in plays and the new part starts right there, in sync.");
    punchToggle.onClick = [this] { engine.setPunchFromPlayhead (punchToggle.getToggleState()); };
    for (auto* c : std::initializer_list<juce::Component*> { &tapButton, &signatureBox, &countInBars, &clickSound, &clickVolume, &clickLabel })
        addAndMakeVisible (c);
    handsFreeToggle.setToggleState (Theme::settings() != nullptr && Theme::settings()->getBoolValue ("handsFree", false), juce::dontSendNotification);
    handsFreeToggle.setTooltip ("Press REC once and just perform. When you stop playing and singing for 8 seconds, SpasiX stops by itself, "
                                "trims the silence, cleans the take, adds your VIP presets, sets the levels, masters and exports - while you put the guitar down.");
    handsFreeToggle.onClick = [this] { if (auto* p = Theme::settings()) p->setValue ("handsFree", handsFreeToggle.getToggleState()); };
    addAndMakeVisible (handsFreeToggle);
    produceButton.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.15f));
    produceButton.setTooltip ("The AI Producer finishes this take: trims, cleans, VIP presets fitted to each track, levels, master, export (+ dry).");
    produceButton.onClick = [this] { if (onProduce) onProduce(); };
    addChildComponent (produceButton);
    vocalStepButton.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.2f));
    vocalStepButton.setTooltip ("Your guitar is recorded (mic + pickup). Now point the studio mic at your mouth and sing over it - "
                                "you hear your guitar in the headphones; the vocal goes on its own track with no guitar in it.");
    vocalStepButton.onClick = [this]
    {
        if (engine.getState() != AudioEngine::State::Stopped) return;
        guitarFirstVocal = true;
        beginLayer (spasix::SourceType::Vocal, Theme::vocalInput(), "Lead Vocal", 0xffe0457b);
        stateLabel.setText ("STEP 2 - YOUR VOCAL: mic at your mouth, headphones on, press REC and sing over your guitar", juce::dontSendNotification);
    };
    addChildComponent (vocalStepButton);
    addChildComponent (punchToggle);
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
    monitorFxToggle.setTooltip ("One click: you hear yourself with a studio sound while you record - your Style's preset (EQ, compression, reverb) "
                                "chosen for each input (vocal, guitar...). Only in your headphones / speakers: the recording itself stays 100% dry, "
                                "so the AI can still produce it perfectly afterwards. Turns 'Hear myself' on too.");
    monitorFxToggle.onClick = [this]
    {
        const bool on = monitorFxToggle.getToggleState();
        if (on)
        {
            applyStudioMonitor();
            if (! engine.isMonitoring()) { monitorToggle.setToggleState (true, juce::sendNotification); }
        }
        engine.setMonitorFx (on);
    };
    autoPresetToggle.setToggleState (Theme::settings() == nullptr || Theme::settings()->getBoolValue ("autoPreset", true), juce::dontSendNotification);
    autoPresetToggle.setTooltip ("After you stop recording, the AI Producer works on the take by itself: it fills the little cuts the computer left, "
                                 "takes the guitar out of the vocal mic, puts your favourite preset on (fitted to this recording), sets the levels "
                                 "and masters it. Your dry originals are always kept - compare with BEFORE / AFTER, change anything on the Mix tab.");
    autoPresetToggle.onClick = [this] { if (auto* p = Theme::settings()) p->setValue ("autoPreset", autoPresetToggle.getToggleState()); };
    captureToggle.setToggleState (engine.isCaptureComputer(), juce::dontSendNotification);
    captureToggle.setTooltip ("Sing karaoke over YouTube: whatever the computer plays (YouTube in your browser, Spotify...) is recorded "
                              "as a backing track next to your vocal, lined up with it. Your vocal stays on its own clean track.");
    captureToggle.onClick = [this] { engine.setCaptureComputer (captureToggle.getToggleState()); };

    timeline.onAddTrack = [this] { addTrack(); };
    timeline.onStartOver = [this] (int track)
    {
        // record one track again: its recording goes (Ctrl+Z brings it back), a fresh line for it is armed
        const int sel = engine.getSelectedTake();
        if (sel < 0 || sel >= engine.getTakes().size() || track < 0 || track >= engine.getTakes()[sel].trackFiles.size()) return;
        const auto t = engine.getTakes()[sel];
        const auto name = track < t.trackNames.size() ? t.trackNames[track] : juce::String ("Track");
        const auto kind = track < t.sources.size() ? (spasix::SourceType) t.sources[track] : spasix::SourceType::Generic;
        const auto colour = track < t.colours.size() ? (juce::uint32) t.colours[track] : 0u;
        int input = 0;   // the input this kind of track recorded from in this session, if there is one
        for (auto& st : engine.getSession().tracks) if (st.source == kind) { input = st.inputChannel; break; }
        engine.deleteTrack (sel, track);
        if (engine.getTakes()[sel].trackFiles.isEmpty()) { engine.deselectTake(); rebuildLanes(); return; }
        beginLayer (kind, input, name, colour);
        rebuildLanes();
    };
    noInterfaceNote.setText ("NO AUDIO INTERFACE - recording with the laptop mic: one track, demo quality. Connect your Focusrite for real tracks.", juce::dontSendNotification);
    noInterfaceNote.setFont (Theme::font (13.5f, true));
    noInterfaceNote.setColour (juce::Label::textColourId, Theme::amber);
    findInterfaceButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    findInterfaceButton.onClick = [this] { if (onGoToSetup) onGoToSetup(); };
    addChildComponent (noInterfaceNote);
    addChildComponent (findInterfaceButton);

    recButton.onClick = [this]
    {
        const auto st = engine.getState();
        if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) engine.stop();
        else if (! engine.hasProInterface() && engine.getSession().tracks.size() > 1 && ! engine.isLayerMode())
        {
            // only the laptop mic: it can't give separate tracks - say so, then record one track if you want
            Theme::confirm ("No audio interface connected",
                            "SpasiX only hears your laptop's microphone, so voice and guitar go on ONE track and the quality stays demo level.\n\n"
                            "Connect your Focusrite and press 'Find my interface' for separate, studio-quality tracks - or record now anyway.",
                            "Record anyway (one track)",
                            [this]
                            {
                                auto s = spasix::SessionSetup::defaultsFor (spasix::RecordingMode::QuickSketch);
                                s.bpm = engine.getSession().bpm;
                                engine.setSession (s);
                                engine.setSongName (songName.getText());
                                engine.startRecording();
                            });
        }
        else
        {
            if (DelayCheck::askFirst (engine)) return;
            engine.setSongName (songName.getText());
            handsFreeHeard = false;
            handsFreeQuietSince = juce::Time::getMillisecondCounterHiRes();
            if (! engine.startRecording())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Can't record",
                                                        "Could not create the take folder in Documents/SpasiX Studio.");
        }
    };
    playButton.onClick = [this] { engine.startPlayback(); };
    stopButton.onClick = [this] { engine.stop(); };
    playButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));

    timeLabel.setFont (Theme::display (32.0f));
    timeLabel.setJustificationType (juce::Justification::centred);
    timeLabel.setColour (juce::Label::textColourId, Theme::text);
    stateLabel.setFont (Theme::font (14.0f, true));
    timingLabel.setFont (Theme::font (15.0f, true));
    timingLabel.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (timingLabel);
    stateLabel.setJustificationType (juce::Justification::centred);

    loadBacking.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    loadBacking.onClick = [this] { chooseBackingTrack (false); };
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
    deleteButton.setButtonText ("Put this take away");
    deleteButton.setTooltip ("Clears the tracks area so you can start something new. Nothing is deleted: the whole take stays in the Library (step 6).\n"
                             "To record ONE track again: right-click it > Start over.");
    newRecording.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.45f));
    newRecording.setTooltip ("A fresh, empty arrange, ready to record. Your earlier takes stay in the Pool.");
    newRecording.onClick = [this] { engine.deselectTake(); rebuildLanes(); takeList.updateContent(); };
    addAndMakeVisible (newRecording);
    swapTake.setTooltip ("Your voice ended up on the Guitar track (and the guitar on Lead Vocal)? One click puts the names, kinds and presets right - and records the right way from now on.");
    swapTake.onClick = [this]
    {
        const int sel = engine.getSelectedTake();
        const int vocalIn = engine.swapVocalGuitar (sel);
        if (vocalIn < 0) return;
        if (auto* p = Theme::settings()) p->setValue ("vocalInput", vocalIn == 1 ? 1 : 0);
        rebuildLanes();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Swapped",
            "Done - the vocal and guitar tracks are the right way round now.\nFrom now on SpasiX records your vocal from input " + juce::String (vocalIn + 1) + ".");
    };
    addAndMakeVisible (swapTake);
    layerButton.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
    layerButton.setTooltip ("Record another instrument or a harmony ON this take: you hear everything already recorded while you play, "
                            "and the new part becomes a new track of the same song (bass, keys, drums, sax, backing vocals...).");
    layerButton.onClick = [this] { if (engine.isLayerMode()) stopLayering(); else addTrack(); };
    addAndMakeVisible (layerButton);
    instrumentsButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.25f));
    instrumentsButton.setTooltip ("SpasiX's own piano, electric piano, organ, pad, strings, basses and drum kit - play them on a MIDI keyboard, "
                                  "the computer keys or the mouse, and record them as a track.");
    instrumentsButton.onClick = [this]
    {
        instruments.setVisible (! instruments.isVisible());
        if (! instruments.isVisible() && sessionBeforeLayer && ! engine.isLayerMode()) stopLayering();
        resized();
    };
    addAndMakeVisible (instrumentsButton);
    addChildComponent (instruments);
    instruments.onRecordIt = [this] (spasix::InstrumentPatch p) { recordInstrument (p); };
    instruments.onClose = [this]
    {
        instruments.setVisible (false);
        if (sessionBeforeLayer && ! engine.isLayerMode()) stopLayering();
        resized();
    };
    addAndMakeVisible (importButton);
    addAndMakeVisible (deleteButton);

    takeList.setModel (this);
    takeList.setRowHeight (54);
    takeList.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);

    for (auto* c : std::initializer_list<juce::Component*> { &songLabel, &songName, &bpm, &clickToggle, &countInToggle, &monitorToggle,
                                                             &monitorFxToggle, &autoPresetToggle, &captureToggle, &recButton, &playButton, &stopButton, &timeLabel, &stateLabel, &takeList })
        addAndMakeVisible (c);
    captureToggle.setVisible (SystemCapture::isSupported());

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
    const auto g = PartGuess::fromName (f);
    return g == "Instrument" && VideoTools::isVideo (f) ? juce::String ("Lead Vocal") : g;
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

        const juce::StringArray roleNames = PartGuess::names();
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
    // the Record tab is for what you're recording now: removing a take here keeps it safe in the Pool
    const int sel = engine.getSelectedTake();
    if (sel < 0 || ! engine.isSessionTake (sel)) return;
    engine.removeFromSession (sel);
    engine.deselectTake();   // the tracks area is empty again - ready for the next recording
    rebuildLanes();
    takeList.updateContent();
}

void RecordPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (engine.getState() != AudioEngine::State::Stopped && engine.isClickPreview()) engine.setClickPreview (false);
    if (! engine.isClickPreview()) clickListen.setButtonText (juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 Listen to the click")));
    if (engine.isMonitorFx()) applyStudioMonitor();
    monitorToggle.setToggleState (engine.isMonitoring(), juce::dontSendNotification);
    backingLabel.setText (engine.hasBackingTrack() ? "Backing: " + engine.getBackingName() : "No backing track", juce::dontSendNotification);
    backingLabel.setColour (juce::Label::textColourId, engine.hasBackingTrack() ? Theme::green : Theme::textDim);
    clearBacking.setVisible (engine.hasBackingTrack());
    backingVolume.setVisible (engine.hasBackingTrack());
    backingVolume.setValue (engine.getBackingGainDb(), juce::dontSendNotification);
    takeList.updateContent();
    if (! artistName.hasKeyboardFocus (true) && artistName.getText() != engine.getArtist()) artistName.setText (engine.getArtist(), false);
    if (engine.isLayerMode() && engine.getSelectedTake() < 0 && engine.getState() == AudioEngine::State::Stopped) stopLayering();
    resized();   // the swap button shows only for takes with a vocal and a guitar
    {
        const auto rows = recordedTakes();
        const auto it = std::find (rows.begin(), rows.end(), engine.getSelectedTake());
        if (it != rows.end()) takeList.selectRow ((int) (it - rows.begin()), true, true);
        else takeList.deselectAllRows();
    }
    takeList.repaint();
}

void RecordPage::chooseBackingTrack (bool singOver)
{
    chooser = std::make_unique<juce::FileChooser> ("Choose the instrumental / backing track (audio or video)",
                                                   juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;" + VideoTools::videoWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, singOver] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();
        if (f == juce::File()) return;
        if (VideoTools::isVideo (f))
        {
            // the video's sound becomes the backing track
            const auto wav = engine.getSongFolder().getChildFile ("Backing").getChildFile (f.getFileNameWithoutExtension() + ".wav");
            wav.getParentDirectory().createDirectory();
            const auto err = VideoTools::extractAudio (f, wav);
            if (err.isNotEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Backing track", err); return; }
            f = wav;
        }
        const auto err = engine.loadBackingTrack (f);
        if (err.isNotEmpty()) { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Backing track", err); return; }
        if (singOver && ! engine.isMonitoring())
        {
            monitorToggle.setToggleState (true, juce::dontSendNotification);
            monitorToggle.onClick();   // hear your voice with the song (asks first on Bluetooth)
        }
        if (singOver)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Ready to sing over " + fc.getResult().getFileNameWithoutExtension(),
                "The song plays in your headphones while you record, and you hear your own voice with it ('Hear myself').\n\n"
                "1.  Press Play once to check the song's volume (slider next to 'Remove').\n"
                "2.  Press REC and sing. Only your voice is recorded - clean - the song is mixed in when you export.\n"
                "3.  Too much delay on your voice? Bluetooth headphones are always a bit late: plug the headphones' cable into the "
                "Scarlett's PHONES socket for zero delay.");
    });
}

void RecordPage::singOverYouTube()
{
    if (! SystemCapture::isSupported())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sing over YouTube", "Recording the computer's sound works on Windows.");
        return;
    }
    engine.clearBackingTrack();
    engine.setCaptureComputer (true);
    captureToggle.setToggleState (true, juce::dontSendNotification);
    if (! engine.isMonitoring())
    {
        monitorToggle.setToggleState (true, juce::dontSendNotification);
        monitorToggle.onClick();   // hear your voice with the song (asks first on Bluetooth)
    }
    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Sing over YouTube",
        "1.  Open the song on YouTube in your browser (a karaoke / instrumental version works best). Don't press play yet.\n"
        "2.  Press the red REC here, then press PLAY on YouTube and sing.\n"
        "3.  Press Stop when you're done.\n\n"
        "Your vocal is recorded clean on its own track, and the YouTube sound becomes a 'Backing (YouTube)' track under it, "
        "lined up with your voice - so you can add presets to your vocal, set the balance and export the whole song.\n\n"
        "Tip: close other sounds (notifications, other tabs) - everything the computer plays is recorded. "
        "Turn this off again with 'Also record YouTube / the computer's sound' on the Record tab.");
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
    // the Record tab shows only what you're recording now - an older take opened elsewhere is put away here
    if (isShowing() && engine.getState() == AudioEngine::State::Stopped && ! engine.isLayerMode())
    {
        const int sel = engine.getSelectedTake();
        if (sel >= 0 && ! engine.isSessionTake (sel)) engine.deselectTake();
    }
    if (engine.hasProInterface() != proInterface)
    {
        proInterface = engine.hasProInterface();
        noInterfaceNote.setVisible (! proInterface);
        findInterfaceButton.setVisible (! proInterface);
        // no interface: one laptop track - nothing to add
        if (proInterface) timeline.onAddTrack = [this] { addTrack(); }; else timeline.onAddTrack = nullptr;
        resized();
    }
    followInterface();
    if (engine.getState() == AudioEngine::State::Stopped)
    {
        checkInputs();
        const auto note = engine.takeCaptureNote();
        if (note.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "YouTube / computer sound", note);
    }
    captureToggle.setToggleState (engine.isCaptureComputer(), juce::dontSendNotification);
    const auto st = engine.getState();
    // hands-free: once you've played, 8 seconds of quiet ends the take by itself
    if (st == AudioEngine::State::Recording && handsFreeToggle.getToggleState())
    {
        float loudest = 0.0f;
        for (int t = 0; t < (int) engine.getSession().tracks.size() && t < AudioEngine::maxTracks; ++t) loudest = juce::jmax (loudest, engine.getInputPeak (t));
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (loudest > juce::Decibels::decibelsToGain (-38.0f)) { handsFreeHeard = true; handsFreeQuietSince = now; }
        else if (handsFreeHeard && now - handsFreeQuietSince > 8000.0)
        {
            handsFreeHeard = false;
            handsFreeDone = true;
            engine.stop();
        }
    }
    else if (st != AudioEngine::State::Recording && st != AudioEngine::State::CountIn) handsFreeHeard = false;
    timeLabel.setText (formatTime (engine.getPositionSec()), juce::dontSendNotification);
    juce::String s;
    juce::Colour c = Theme::textDim;
    switch (st)
    {
        case AudioEngine::State::Stopped:
            if (engine.isLayerMode() && engine.getSelectedTake() >= 0 && ! engine.getSession().tracks.empty())
            { s = "ADDING " + juce::String (engine.getSession().tracks[0].name).toUpperCase() + " TO TAKE " + juce::String (engine.getTakes()[engine.getSelectedTake()].number) + " - press REC"; c = Theme::gold; }
            else s = engine.getSelectedTake() >= 0 ? "TAKE " + juce::String (engine.getTakes()[engine.getSelectedTake()].number) + " LOADED" : "READY";
            break;
        case AudioEngine::State::CountIn:    s = "COUNT-IN"; c = Theme::amber; break;
        case AudioEngine::State::Recording:  s = engine.isLayering() ? "RECORDING " + juce::String (engine.getSession().tracks.empty() ? "" : engine.getSession().tracks[0].name).toUpperCase() + "  over the take" : engine.isCapturingComputerNow() ? (engine.getComputerLevel() > 0.003f ? "RECORDING  +  YOUTUBE SOUND" : "RECORDING  -  press play on YouTube") : "RECORDING"; c = Theme::red; break;
        case AudioEngine::State::Playing:    s = "PLAYING"; c = Theme::green; break;
        case AudioEngine::State::SoundCheck: s = "SOUND CHECK"; c = Theme::cyan; break;
        case AudioEngine::State::Calibrating: s = "HEADPHONE TEST"; c = Theme::cyan; break;
    }
    stateLabel.setText (s, juce::dontSendNotification);
    stateLabel.setColour (juce::Label::textColourId, c);
    // live timing against the click
    {
        juce::String tt;
        juce::Colour tc = Theme::textDim;
        const bool clickRec = st == AudioEngine::State::Recording && engine.isClickOn() && engine.getSession().bpm > 0;
        if (clickRec && engine.getTimingHits() >= 3)
        {
            const float ms = engine.getTimingOffsetMs();
            const int r = juce::roundToInt (ms);
            if (std::abs (ms) <= 20.0f)      { tt = "TIMING: right on the beat (" + juce::String (r > 0 ? "+" : "") + juce::String (r) + " ms)"; tc = Theme::green; }
            else if (std::abs (ms) <= 45.0f) { tt = ms < 0 ? "TIMING: a little ahead - relax (" + juce::String (r) + " ms)" : "TIMING: a little behind - push (+" + juce::String (r) + " ms)"; tc = Theme::amber; }
            else                             { tt = ms < 0 ? "TIMING: rushing - lean back (" + juce::String (r) + " ms)" : "TIMING: dragging - move forward (+" + juce::String (r) + " ms)"; tc = Theme::red; }
        }
        else if (clickRec) tt = "TIMING: listening...";
        timingLabel.setText (tt, juce::dontSendNotification);
        timingLabel.setColour (juce::Label::textColourId, tc);
    }
}

// imported finished songs live on the Song tab; Record lists recordings (and imported multitracks)
std::vector<int> RecordPage::recordedTakes() const
{
    std::vector<int> out;
    for (int i = 0; i < engine.getTakes().size(); ++i) if (! engine.getTakes()[i].trackFiles.isEmpty() && engine.isSessionTake (i)) out.push_back (i);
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
    juce::ignoreUnused (this);   // the Record tab only shows this session's recordings (the timeline hides anything else)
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
    Theme::drawPanel (g, lanePanel.toFloat(), "Tracks", Theme::gold);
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
    controlPanel = mainArea.removeFromTop (156);   // one compact strip: the tracks are what matters - they get the room
    mainArea.removeFromTop (10);
    lanePanel = mainArea;

    {
        // song + backing  |  options (3 columns)  |  tempo  |  REC  |  time, click & tempo
        auto c = controlPanel.reduced (18, 8);
        c.removeFromTop (24);
        auto left = c.removeFromLeft (260);
        songLabel.setVisible (false);
        songName.setBounds (left.removeFromTop (30));
        left.removeFromTop (6);
        artistName.setBounds (left.removeFromTop (28));
        left.removeFromTop (6);
        sessionField.setBounds (left.removeFromTop (28));
        c.removeFromLeft (16);

        auto toggles = c.removeFromLeft (juce::jlimit (420, 640, c.getWidth() - 640));
        const int tw = toggles.getWidth() / 3;
        auto colA = toggles.removeFromLeft (tw), colB = toggles.removeFromLeft (tw), colC = toggles;
        for (auto* t : { &clickToggle, &countInToggle, &monitorToggle }) { t->setBounds (colA.removeFromTop (26)); colA.removeFromTop (8); }
        for (auto* t : { &monitorFxToggle, &autoPresetToggle, &handsFreeToggle }) { t->setBounds (colB.removeFromTop (26)); colB.removeFromTop (8); }
        captureToggle.setBounds (colC.removeFromTop (26));
        colC.removeFromTop (6);
        auto br = colC.removeFromTop (28);
        loadBacking.setBounds (br.removeFromLeft (juce::jmin (160, br.getWidth() - 40)));
        br.removeFromLeft (6);
        clearBacking.setBounds (br);
        colC.removeFromTop (2);
        backingLabel.setBounds (colC.removeFromTop (16));
        backingVolume.setBounds (colC.removeFromTop (18));
        bpm.setBounds (c.removeFromLeft (100).withSizeKeepingCentre (96, juce::jmin (124, c.getHeight() + 8)));

        auto recArea = c.removeFromLeft (118);
        recButton.setBounds (recArea.withSizeKeepingCentre (108, 108));
        auto right = c.reduced (8, 0);
        {
            auto top = right.removeFromTop (26);
            timeLabel.setBounds (top.removeFromLeft (120));
            stateLabel.setBounds (top);
            timingLabel.setBounds (right.removeFromTop (14));
        }
        right.removeFromTop (4);
        {
            // click & tempo: every box wide enough to read
            auto ct = right;
            clickLabel.setVisible (false);
            auto r1 = ct.removeFromTop (28);
            tapButton.setVisible (false);
            resetTempo.setBounds (r1.removeFromLeft (70)); r1.removeFromLeft (6);
            findTempo.setBounds (r1.removeFromLeft (124)); r1.removeFromLeft (6);
            signatureBox.setBounds (r1.removeFromLeft (juce::jmax (90, r1.getWidth() / 2 - 3))); r1.removeFromLeft (6);
            countInBars.setBounds (r1);
            ct.removeFromTop (6);
            auto r2 = ct.removeFromTop (28);
            clickListen.setBounds (r2.removeFromLeft (juce::jmin (170, r2.getWidth() / 2))); r2.removeFromLeft (6);
            clickSound.setBounds (r2.removeFromLeft (juce::jmax (90, r2.getWidth() / 2))); r2.removeFromLeft (6);
            clickVolume.setBounds (r2);
            ct.removeFromTop (4);
            punchToggle.setVisible (engine.isLayerMode());
            punchToggle.setBounds (ct.removeFromTop (22));
        }
        playButton.setVisible (false);   // Play / Pause / Stop live in the bar at the bottom, the same on every tab
        stopButton.setVisible (false);
    }
    timeline.setVisible (! instruments.isVisible());
    if (instruments.isVisible())
    {
        // the instruments get the whole tracks area: big keys and pads, every sound in reach ("Back to tracks" returns)
        instruments.setBounds (lanePanel);
    }
    {
        auto l = lanePanel.reduced (20, 14);
        auto head = l.removeFromTop (30);
        if (! proInterface)
        {
            head.removeFromLeft (120);   // the panel title
            findInterfaceButton.setBounds (head.removeFromRight (170).reduced (0, 2));
            head.removeFromRight (10);
            noInterfaceNote.setBounds (head);
        }
        timeline.setBounds (l);
    }
    auto tp = takePanel.reduced (12, 14).withTrimmedTop (34);
    deleteButton.setBounds (tp.removeFromBottom (34));
    tp.removeFromBottom (8);
    newRecording.setBounds (tp.removeFromBottom (40));
    tp.removeFromBottom (8);
    {
        bool both = false;
        const int sel = engine.getSelectedTake();
        if (sel >= 0 && sel < engine.getTakes().size())
        {
            bool v = false, g = false;
            const auto takeCopy = engine.getTakes()[sel];   // a real copy: never loop over a temporary's member
            for (auto src : takeCopy.sources) { v |= src == (int) spasix::SourceType::Vocal; g |= src == (int) spasix::SourceType::AcousticGuitarDI || src == (int) spasix::SourceType::AcousticGuitarMic || src == (int) spasix::SourceType::ElectricGuitarDI; }
            both = v && g;
        }
        swapTake.setVisible (both);
        if (both) { swapTake.setBounds (tp.removeFromBottom (34)); tp.removeFromBottom (8); }
    }
    {
        const int sel = engine.getSelectedTake();
        const bool canLayer = engine.isLayerMode() || (sel >= 0 && sel < engine.getTakes().size() && ! engine.getTakes()[sel].trackFiles.isEmpty());
        layerButton.setVisible (canLayer);
        produceButton.setVisible (canLayer && ! engine.isLayerMode());
        if (produceButton.isVisible()) { produceButton.setBounds (tp.removeFromBottom (40)); tp.removeFromBottom (8); }
        const bool vocalNext = guitarFirstWaitingForVocal();
        vocalStepButton.setVisible (vocalNext);
        if (vocalNext) { vocalStepButton.setBounds (tp.removeFromBottom (52)); tp.removeFromBottom (8); }
        layerButton.setButtonText (engine.isLayerMode() ? "Done adding parts" : "+ Add a part to this take");
        if (canLayer) { layerButton.setBounds (tp.removeFromBottom (40)); tp.removeFromBottom (8); }
    }
    instrumentsButton.setButtonText (instruments.isVisible() ? "Hide the instruments" : "Play an instrument (keys, bass, drums)");
    instrumentsButton.setBounds (tp.removeFromBottom (40));
    tp.removeFromBottom (8);
    importButton.setBounds (tp.removeFromBottom (34));
    tp.removeFromBottom (8);
    takeList.setBounds (tp);
}

namespace
{
    /** "Find my tempo": you play, SpasiX listens and says the tempo and how steady it is - live. */
    class TempoFinder : public juce::Component, private juce::Timer
    {
    public:
        TempoFinder (AudioEngine& e, std::function<void (double)> useIt) : engine (e), use (std::move (useIt))
        {
            useButton.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.5f));
            useButton.onClick = [this] { if (result.bpm > 0 && use) use (std::round (result.bpm)); close(); };
            again.onClick = [this] { engine.setTempoListen (true); result = {}; };
            done.onClick = [this] { close(); };
            for (auto* b : { &useButton, &again, &done }) addAndMakeVisible (b);
            setSize (600, 380);
            engine.setTempoListen (true);
            startTimer (1000);
        }
        ~TempoFinder() override { engine.setTempoListen (false); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (Theme::panel);
            auto r = getLocalBounds().reduced (24);
            g.setColour (Theme::text);
            g.setFont (Theme::display (20.0f));
            g.drawText ("Find my tempo", r.removeFromTop (30), juce::Justification::centredLeft);
            g.setFont (Theme::font (14.5f));
            g.setColour (Theme::textDim);
            g.drawFittedText ("Play your song now, the way you'll record it (no click). After about 15 seconds of strumming SpasiX knows "
                              "your tempo - keep playing and it gets surer. Intros played freely don't count much: the chords do.",
                              r.removeFromTop (60), juce::Justification::topLeft, 3, 1.0f);
            r.removeFromTop (16);
            const double secs = (double) engine.getTempoAudio().size() / juce::jmax (1.0, engine.getSampleRate());
            g.setColour (Theme::cyan);
            g.setFont (Theme::font (13.0f, true));
            g.drawText (engine.isTempoListening() ? "Listening... " + juce::String ((int) secs) + " s" : "Stopped", r.removeFromTop (20), juce::Justification::centredLeft);
            r.removeFromTop (8);
            g.setFont (Theme::display (40.0f));
            g.setColour (result.bpm > 0 ? Theme::gold : Theme::textDim);
            g.drawText (result.bpm > 0 ? juce::String (juce::roundToInt (result.bpm)) + " bpm" : juce::String ("-- bpm"), r.removeFromTop (54), juce::Justification::centredLeft);
            g.setFont (Theme::font (15.0f, true));
            juce::String feel;
            juce::Colour c = Theme::textDim;
            using F = spasix::TempoReport::Feel;
            if (result.bpm <= 0) feel = result.attacks < 6 ? "Keep playing - strum some chords..." : "Not sure yet - keep going.";
            else if (result.feel == F::Steady) { feel = "Very steady (your strums land within " + juce::String (juce::roundToInt (result.typicalMissMs)) + " ms of the beat) - the click will feel natural."; c = Theme::green; }
            else if (result.feel == F::FairlySteady) { feel = "Fairly steady (about " + juce::String (juce::roundToInt (result.typicalMissMs)) + " ms off the beat) - a click helps you stay tight."; c = Theme::amber; }
            else { feel = "Free time - you breathe with the song (about " + juce::String (juce::roundToInt (result.typicalMissMs)) + " ms off a steady beat). "
                          "Great for a solo ballad: record WITHOUT the click, the other parts follow your guitar."; c = Theme::magenta; }
            g.setColour (c);
            g.drawFittedText (feel, r.removeFromTop (60), juce::Justification::topLeft, 3, 1.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24).removeFromBottom (36);
            done.setBounds (r.removeFromRight (110)); r.removeFromRight (10);
            again.setBounds (r.removeFromRight (130)); r.removeFromRight (10);
            useButton.setBounds (r.removeFromRight (200));
        }

    private:
        void timerCallback() override
        {
            const auto a = engine.getTempoAudio();
            if (a.size() > (size_t) (engine.getSampleRate() * 6.0))
                result = spasix::analyseTempo (a.data(), (int) a.size(), engine.getSampleRate());
            useButton.setEnabled (result.bpm > 0);
            useButton.setButtonText (result.bpm > 0 ? "Use " + juce::String (juce::roundToInt (result.bpm)) + " bpm for the click" : juce::String ("Use this tempo"));
            if (engine.getState() != AudioEngine::State::Stopped) engine.setTempoListen (false);
            repaint();
        }
        void close() { engine.setTempoListen (false); if (auto* dw = findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState (0); }

        AudioEngine& engine;
        std::function<void (double)> use;
        spasix::TempoReport result;
        juce::TextButton useButton { "Use this tempo" }, again { "Start again" }, done { "Done" };
    };
}

void RecordPage::openTempoFinder()
{
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();
    juce::DialogWindow::LaunchOptions o;
    juce::Component::SafePointer<RecordPage> safe (this);
    o.content.setOwned (new TempoFinder (engine, [safe] (double bpmValue)
    {
        if (safe == nullptr) return;
        safe->bpm.setValueSilently (bpmValue);
        safe->pushTempo();
    }));
    o.dialogTitle = "Find my tempo";
    o.dialogBackgroundColour = Theme::panelHi;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void RecordPage::startLayering()
{
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size() || engine.getTakes()[sel].trackFiles.isEmpty()) return;
    if (engine.getTakes()[sel].trackFiles.size() >= AudioEngine::maxTracks)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "This take is full",
                                                "A take holds up to " + juce::String (AudioEngine::maxTracks) + " tracks.");
        return;
    }
    auto* w = new juce::AlertWindow ("Add a part to Take " + juce::String (engine.getTakes()[sel].number),
                                     "You'll hear everything already recorded while you play. The new part becomes its own track.",
                                     juce::MessageBoxIconType::NoIcon);
    juce::StringArray kinds;
    std::vector<spasix::SourceType> kindList;
    kinds.add ("Guitar on mic + pickup  (the same guitar, 2 lines)");
    kindList.push_back (spasix::SourceType::AcousticGuitarMic);   // marker for the pair (index 0)
    for (auto o : spasix::allSourceTypes)
        if (o != spasix::SourceType::OneMicCombined && o != spasix::SourceType::PhoneOrLaptopMic)
        {
            kinds.add (o == spasix::SourceType::Generic ? "Other instrument" : spasix::toString (o));
            kindList.push_back (o);
        }
    w->addComboBox ("kind", kinds, "What are you recording?");
    auto inputs = engine.getInputChannelNames();
    juce::StringArray inputNames;
    for (int i = 0; i < inputs.size(); ++i) inputNames.add ("Input " + juce::String (i + 1) + ":  " + inputs[i]);
    if (inputNames.isEmpty()) inputNames.add ("Input 1");
    const int instrumentItem = inputNames.size();
    inputNames.add ("SpasiX instrument (play it here: piano, bass, drums...)");
    w->addComboBox ("input", inputNames, "Plugged into");
    w->addTextEditor ("name", "", "Track name (optional):");
    w->addButton ("Ready to record", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    // a sensible start: the second input (the first usually holds the vocal mic)
    if (auto* c = w->getComboBoxComponent ("input")) c->setSelectedItemIndex (juce::jmin (1, inputNames.size() - 1), juce::dontSendNotification);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, kindList, instrumentItem] (int r)
    {
        if (r != 1) return;
        const int kindIndex = w->getComboBoxComponent ("kind")->getSelectedItemIndex();
        if (kindIndex == 0)
        {
            // the guitar pair: mic on the vocal input, pickup on the other one
            const int micIn = Theme::vocalInput(), pickupIn = micIn == 0 ? 1 : 0;
            spasix::TrackSetup mic, pk;
            mic.name = "Guitar - mic"; mic.inputChannel = micIn; mic.source = spasix::SourceType::AcousticGuitarMic; mic.colour = 0xffd4a537;
            pk.name = "Guitar - pickup"; pk.inputChannel = pickupIn; pk.source = spasix::SourceType::AcousticGuitarDI; pk.colour = 0xfff08c2e;
            beginLayerTracks ({ mic, pk }, "GUITAR ON MIC + PICKUP");
            resized();
            return;
        }
        const auto kind = kindList[(size_t) juce::jlimit (0, (int) kindList.size() - 1, kindIndex)];
        const int pickedInput = juce::jmax (0, w->getComboBoxComponent ("input")->getSelectedItemIndex());
        const int input = pickedInput == instrumentItem ? AudioEngine::instrumentInput : pickedInput;
        auto name = w->getTextEditorContents ("name").trim();
        if (name.isEmpty())
            name = kind == spasix::SourceType::Vocal ? "Lead Vocal" : kind == spasix::SourceType::BackingVocal ? "Backing Vocal"
                 : kind == spasix::SourceType::Bass ? "Bass" : kind == spasix::SourceType::Drums ? "Drums" : kind == spasix::SourceType::Keys ? "Keys"
                 : kind == spasix::SourceType::Horns ? "Sax" : kind == spasix::SourceType::ElectricGuitarDI || kind == spasix::SourceType::ElectricGuitarMic ? "Electric Guitar"
                 : spasix::isGuitar (kind) ? "Guitar 2" : "Instrument";
        beginLayer (kind, input, name);
        if (input == AudioEngine::instrumentInput && ! instruments.isVisible()) { instruments.setVisible (true); resized(); }
    }), true);
}

void RecordPage::beginLayerTracks (const std::vector<spasix::TrackSetup>& tracks, const juce::String& what)
{
    // several new lanes on this take at once (e.g. one guitar on its mic and its pickup)
    if (! sessionBeforeLayer) sessionBeforeLayer = engine.getSession();
    auto s = engine.getSession();
    s.tracks = tracks;
    s.bleedCancel = false;
    engine.setSession (s, true);
    const int sel = engine.getSelectedTake();
    if (sel >= 0 && sel < engine.getTakes().size() && ! engine.getTakes()[sel].trackFiles.isEmpty())
    {
        engine.addToSession (sel);
        engine.setLayerMode (true);
    }
    stateLabel.setText ("ADDING " + what + " - press REC (you hear the tracks already there)", juce::dontSendNotification);
    resized();
}

void RecordPage::beginLayer (spasix::SourceType kind, int input, const juce::String& name, juce::uint32 colour)
{
    if (! sessionBeforeLayer) sessionBeforeLayer = engine.getSession();
    auto s = engine.getSession();
    spasix::TrackSetup tr;
    tr.name = name.toStdString();
    tr.inputChannel = input;
    tr.source = kind;
    tr.colour = colour;
    s.tracks = { tr };
    s.bleedCancel = false;
    engine.setSession (s, true);   // the song's effects stay on its tracks
    const int sel = engine.getSelectedTake();
    const bool onTake = sel >= 0 && sel < engine.getTakes().size() && ! engine.getTakes()[sel].trackFiles.isEmpty();
    if (onTake)
    {
        engine.addToSession (sel);
        engine.setLayerMode (true);
    }
    stateLabel.setText ((onTake ? "ADDING " : "READY TO RECORD ") + name.toUpperCase() + " - press REC", juce::dontSendNotification);
    resized();
}

void RecordPage::recordInstrument (spasix::InstrumentPatch patch)
{
    using P = spasix::InstrumentPatch;
    const auto kind = patch == P::DrumKit ? spasix::SourceType::Drums
                    : patch == P::SynthBass || patch == P::FingerBass ? spasix::SourceType::Bass : spasix::SourceType::Keys;
    beginLayer (kind, AudioEngine::instrumentInput, spasix::toString (patch));
}

bool RecordPage::guitarFirstWaitingForVocal() const
{
    if (engine.isLayerMode() || engine.getState() != AudioEngine::State::Stopped) return false;
    if (engine.getSession().mode != spasix::RecordingMode::GuitarFirst) return false;
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size()) return false;
    const auto take = engine.getTakes()[sel];
    if (take.trackFiles.isEmpty()) return false;
    bool guitar = false, vocal = false;
    for (auto src : take.sources)
    {
        vocal  |= src == (int) spasix::SourceType::Vocal;
        guitar |= src == (int) spasix::SourceType::AcousticGuitarMic || src == (int) spasix::SourceType::AcousticGuitarDI;
    }
    return guitar && ! vocal;
}

bool RecordPage::finishGuitarFirstVocal()
{
    if (! guitarFirstVocal || engine.getState() != AudioEngine::State::Stopped) return false;
    guitarFirstVocal = false;
    stopLayering();
    return true;
}

void RecordPage::stopLayering()
{
    if (engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn) return;
    engine.setLayerMode (false);
    if (sessionBeforeLayer) engine.setSession (*sessionBeforeLayer, true);
    sessionBeforeLayer.reset();
    resized();
}

// ================================================================ + Add track

namespace
{
    struct PollTimer : juce::Timer
    {
        std::function<void()> tick;
        void timerCallback() override { if (tick) tick(); }
    };

    juce::String defaultTrackName (spasix::SourceType kind)
    {
        using S = spasix::SourceType;
        switch (kind)
        {
            case S::Vocal:             return "Lead Vocal";
            case S::BackingVocal:      return "Backing Vocal";
            case S::Bass:              return "Bass";
            case S::Drums:             return "Drums";
            case S::Keys:              return "Keys";
            case S::Horns:             return "Sax";
            case S::ElectricGuitarDI:
            case S::ElectricGuitarMic: return "Electric Guitar";
            case S::AcousticGuitarDI:
            case S::AcousticGuitarMic: return "Acoustic Guitar";
            default:                   return "Instrument";
        }
    }
}

void RecordPage::followInterface()
{
    // only between recordings, never while you build a song track by track
    if (engine.getState() != AudioEngine::State::Stopped || engine.isLayerMode()) return;
    auto* props = Theme::settings();
    const auto& now = engine.getSession();
    const bool laptopSession = now.tracks.size() == 1 && (now.mode == spasix::RecordingMode::QuickSketch || now.mode == spasix::RecordingMode::OneMic);
    if (! proInterface && ! laptopSession)
    {
        // the laptop's mic can't give separate tracks: one track, and your own setup is kept for when the interface is back
        if (props != nullptr) { props->setValue ("sessionBeforeLaptop", juce::JSON::toString (SettingsIO::toVar (now), true)); props->saveIfNeeded(); }
        auto s = spasix::SessionSetup::defaultsFor (spasix::RecordingMode::QuickSketch);
        s.tracks[0].name = "Laptop mic";
        s.bpm = now.bpm;
        engine.setSession (s);
        stateLabel.setText ("LAPTOP MIC - ONE TRACK", juce::dontSendNotification);
    }
    else if (proInterface && laptopSession && props != nullptr && props->containsKey ("sessionBeforeLaptop"))
    {
        // the interface is back: your tracks are back
        auto s = SettingsIO::sessionFromVar (juce::JSON::parse (props->getValue ("sessionBeforeLaptop")));
        props->removeValue ("sessionBeforeLaptop");
        props->saveIfNeeded();
        if (! s.tracks.empty()) { s.bpm = now.bpm; engine.setSession (s); stateLabel.setText ("INTERFACE FOUND - YOUR TRACKS ARE BACK", juce::dontSendNotification); }
    }
}

void RecordPage::applyStudioMonitor()
{
    const auto& s = engine.getSession();
    for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
    {
        const auto src = s.tracks[(size_t) t].source;
        const auto* preset = Producer::bestPresetFor (src == spasix::SourceType::PhoneOrLaptopMic ? spasix::SourceType::Vocal : src, s.bpm);
        auto cs = preset != nullptr ? preset->settings : spasix::ChannelSettings();
        // a touch less space than the finished song: inspiring, but your timing stays easy to hear
        cs.reverbSend = juce::jmin (cs.reverbSend, 0.25f);
        for (auto& m : cs.inserts) if (m.type == spasix::ModuleType::Reverb || m.type == spasix::ModuleType::Delay) m.mix = juce::jmin (m.mix, 0.16f);
        cs.faderDb = 0.0f;
        cs.mute = false;
        engine.setMonitorSettings (t, cs);
    }
}

void RecordPage::addTrack()
{
    if (engine.getState() != AudioEngine::State::Stopped) return;
    const int sel = engine.getSelectedTake();
    const bool onTake = sel >= 0 && sel < engine.getTakes().size() && ! engine.getTakes()[sel].trackFiles.isEmpty();
    const int existing = onTake ? engine.getTakes()[sel].trackFiles.size() : (int) engine.getSession().tracks.size();
    if (existing >= AudioEngine::maxTracks)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Full", "A song holds up to " + juce::String (AudioEngine::maxTracks) + " tracks.");
        return;
    }

    auto* w = new juce::AlertWindow ("Add a track",
        onTake ? "Record a new instrument or voice on its own track. You'll hear everything already recorded while you play.\n"
                 "Play or sing into the new input now - SpasiX listens for 3 seconds and marks the inputs that hear something."
               : "A new line for your session - each instrument or voice on its own track, all recorded together when you press REC.\n"
                 "Play or sing into the new input now - SpasiX listens for 3 seconds and marks the inputs that hear something.",
        juce::MessageBoxIconType::NoIcon);

    std::vector<spasix::SourceType> kindList;
    juce::StringArray kinds;
    // first: the same guitar on the studio mic AND the pickup - two lanes of one guitar, recorded together
    kinds.add ("Guitar on mic + pickup  (the same guitar, 2 lines)");
    kindList.push_back (spasix::SourceType::AcousticGuitarMic);   // marker for the pair (index 0)
    for (auto o : spasix::allSourceTypes)
        if (o != spasix::SourceType::OneMicCombined && o != spasix::SourceType::PhoneOrLaptopMic)
        {
            kinds.add (o == spasix::SourceType::Generic ? "Other instrument" : spasix::toString (o));
            kindList.push_back (o);
        }
    w->addComboBox ("kind", kinds, "What are you recording?");

    // the inputs, with who already uses them
    const auto names = engine.getInputChannelNames();
    const auto& sess = engine.getSession();
    juce::StringArray inputs;
    std::vector<bool> used;
    for (int i = 0; i < names.size(); ++i)
    {
        juce::String who;
        if (! onTake) for (auto& tr : sess.tracks) if (tr.inputChannel == i) who = juce::String (tr.name);
        inputs.add ("Input " + juce::String (i + 1) + ":  " + names[i] + (who.isNotEmpty() ? "   (used by " + who + ")" : juce::String()));
        used.push_back (who.isNotEmpty());
    }
    const int instrumentItem = inputs.size();
    inputs.add ("SpasiX instrument (keys, bass, drums played here)");
    w->addComboBox ("input", inputs, "Plugged into");
    int firstFree = 0;
    while (firstFree < (int) used.size() && used[(size_t) firstFree]) ++firstFree;
    if (auto* c = w->getComboBoxComponent ("input")) c->setSelectedItemIndex (juce::jmin (firstFree, inputs.size() - 1), juce::dontSendNotification);

    w->addTextEditor ("name", "", "Track name (optional):");
    static const std::pair<const char*, juce::uint32> cols[] = { { "The instrument's colour", 0 }, { "Violet", 0xff8b5cf6 }, { "Gold", 0xffd4a537 }, { "Rose", 0xffe0457b },
                                                                { "Red", 0xffe5484d }, { "Orange", 0xfff08c2e }, { "Green", 0xff2fb67c }, { "Teal", 0xff21b5b0 },
                                                                { "Blue", 0xff3b82f6 }, { "Pink", 0xfff472b6 }, { "Grey", 0xff9aa0ae } };
    juce::StringArray colNames;
    for (auto& c : cols) colNames.add (c.first);
    w->addComboBox ("colour", colNames, "Colour");
    w->addButton (onTake ? "Ready to record" : "Add track", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    // listen to every input for 3 s and mark the ones that hear something (and what it sounds like)
    if (names.size() > 0)
    {
        engine.startInputScan (3.0);
        auto* poll = new PollTimer();
        scanWatcher.reset (poll);
        juce::Component::SafePointer<juce::AlertWindow> safeW (w);
        auto* eng = &engine;
        poll->tick = [safeW, eng, names, used, kindList, poll]
        {
            if (safeW == nullptr) { poll->stopTimer(); return; }
            if (! eng->isInputScanReady()) return;
            poll->stopTimer();
            auto* in = safeW->getComboBoxComponent ("input");
            auto* kind = safeW->getComboBoxComponent ("kind");
            if (in == nullptr) return;
            int best = -1; float bestDb = -100.0f; spasix::SourceType bestKind = spasix::SourceType::Generic;
            for (auto& [idx, g] : eng->getInputScan())
            {
                if (idx < 0 || idx >= names.size()) continue;
                auto text = in->getItemText (idx);
                if (! g.active) continue;
                text << "   - HEARS SOUND";
                in->changeItemText (idx + 1, text);
                if (! used[(size_t) idx] && g.peakDb > bestDb) { best = idx; bestDb = g.peakDb; bestKind = g.source; }
            }
            if (best >= 0)
            {
                in->setSelectedItemIndex (best, juce::dontSendNotification);
                juce::ignoreUnused (bestKind, kind);   // the instrument is what YOU pick - a guess once named a guitar pickup "Bass"
            }
        };
        poll->startTimer (150);
    }

    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, kindList, instrumentItem, onTake] (int r)
    {
        juce::MessageManager::callAsync ([this] { scanWatcher.reset(); });
        if (r != 1) return;
        const int kindIndex = w->getComboBoxComponent ("kind")->getSelectedItemIndex();
        if (kindIndex == 0)
        {
            // the guitar pair: mic on the vocal input, pickup on the other one
            const int micIn = Theme::vocalInput(), pickupIn = micIn == 0 ? 1 : 0;
            spasix::TrackSetup mic, pk;
            mic.name = "Guitar - mic"; mic.inputChannel = micIn; mic.source = spasix::SourceType::AcousticGuitarMic; mic.colour = 0xffd4a537;
            pk.name = "Guitar - pickup"; pk.inputChannel = pickupIn; pk.source = spasix::SourceType::AcousticGuitarDI; pk.colour = 0xfff08c2e;
            if (onTake) beginLayerTracks ({ mic, pk }, "GUITAR ON MIC + PICKUP");
            else
            {
                auto s2 = engine.getSession();
                s2.tracks.push_back (mic); s2.tracks.push_back (pk);
                if (s2.tracks.size() > 2) s2.mode = spasix::RecordingMode::Band;
                engine.setSession (s2, true);
                stateLabel.setText ("ADDED THE GUITAR ON MIC + PICKUP - press REC to record", juce::dontSendNotification);
            }
            resized();
            return;
        }
        const auto kind = kindList[(size_t) juce::jlimit (0, (int) kindList.size() - 1, kindIndex)];
        const int picked = juce::jmax (0, w->getComboBoxComponent ("input")->getSelectedItemIndex());
        const int input = picked == instrumentItem ? AudioEngine::instrumentInput : picked;
        auto name = w->getTextEditorContents ("name").trim();
        if (name.isEmpty())
        {
            // "Bass", then "Bass 2", "Bass 3"... never two tracks with the same name
            const auto base = defaultTrackName (kind);
            juce::StringArray taken;
            if (onTake) taken = engine.getTakes()[engine.getSelectedTake()].trackNames;
            else for (auto& t : engine.getSession().tracks) taken.add (juce::String (t.name));
            name = base;
            for (int k = 2; taken.contains (name); ++k) name = base + " " + juce::String (k);
        }
        const auto colour = cols[(size_t) juce::jlimit (0, 10, w->getComboBoxComponent ("colour")->getSelectedItemIndex())].second;
        if (onTake)
        {
            beginLayer (kind, input, name, colour);
        }
        else
        {
            auto s = engine.getSession();
            spasix::TrackSetup tr;
            tr.name = name.toStdString(); tr.inputChannel = input; tr.source = kind; tr.colour = colour;
            s.tracks.push_back (tr);
            if (s.tracks.size() > 2) s.mode = spasix::RecordingMode::Band;   // more than voice + guitar: the full studio
            engine.setSession (s, true);
            stateLabel.setText ("ADDED " + name.toUpperCase() + " - press REC to record every track together", juce::dontSendNotification);
        }
        if (input == AudioEngine::instrumentInput && ! instruments.isVisible()) instruments.setVisible (true);
        resized();
    }), true);
}

void RecordPage::paintOverChildren (juce::Graphics& g)
{
    // the tempo number is a field you type into: a gold box around it says so
    if (bpm.isVisible())
    {
        auto b = bpm.getBounds().toFloat();
        auto box = juce::Rectangle<float> (b.getX() + 10.0f, b.getBottom() - 18.0f - 26.0f, b.getWidth() - 20.0f, 24.0f);
        g.setColour (Theme::gold.withAlpha (0.8f));
        g.drawRoundedRectangle (box, 6.0f, 1.4f);
    }
}
