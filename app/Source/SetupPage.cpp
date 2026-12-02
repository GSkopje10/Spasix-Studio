#include <map>
#include "Pages.h"

using namespace spasix;

// ======================================================================= mode card

ModeCard::ModeCard (RecordingMode m) : mode (m)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startTimerHz (40);
}

void ModeCard::timerCallback()
{
    const float target = selected ? 1.0f : (hover ? 0.45f : 0.0f);
    glow += (target - glow) * 0.18f;
    phase += 0.04f;
    repaint();
}

void ModeCard::paint (juce::Graphics& g)
{
    if (! available) g.beginTransparencyLayer (0.38f);   // needs the interface: greyed out
    auto r = getLocalBounds().toFloat().reduced (10.0f);
    const auto accent = Theme::accentFor (mode);

    if (glow > 0.01f) Theme::drawGlow (g, r, accent, 12.0f + 3.0f * std::sin (phase), glow);
    Theme::drawPanel (g, r);
    if (selected)
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 2.0f);
    }

    auto inner = r.reduced (14.0f, 12.0f);
    Theme::drawIcon (g, Theme::iconFor (mode), inner.removeFromTop (54.0f).withSizeKeepingCentre (90.0f, 54.0f), selected ? accent : Theme::textDim);
    inner.removeFromTop (6);
    g.setColour (selected ? accent : Theme::text);
    g.setFont (Theme::display (19.0f));
    const char* title = mode == RecordingMode::Band ? "Full studio / band" : mode == RecordingMode::SplitRig ? "Vocals + Guitar" : mode == RecordingMode::VocalOnly ? "Vocals only"
                      : mode == RecordingMode::GuitarOnly ? "Guitar only" : mode == RecordingMode::GuitarFirst ? "Guitar first, then vocal" : mode == RecordingMode::OneMic ? "One mic for both" : "Laptop mic";
    const char* sub = mode == RecordingMode::Band ? "Any instruments, as many tracks as you need - record together, then add parts"
                    : mode == RecordingMode::SplitRig ? "Vocal mic and guitar on two Scarlett inputs - two clean tracks"
                    : mode == RecordingMode::VocalOnly ? "Just your voice (or sing over a backing track)"
                    : mode == RecordingMode::GuitarOnly ? "Just the guitar - add vocals in the next take"
                    : mode == RecordingMode::GuitarFirst ? "Best quality: guitar on mic + pickup (2 lines), then your vocal alone"
                    : mode == RecordingMode::OneMic ? "Voice and guitar together on one mic"
                                                    : "No interface needed - one track, demo quality";
    g.drawFittedText (title, inner.removeFromTop (26).toNearestInt(), juce::Justification::centred, 1, 0.55f);   // the whole name, squeezed - never "Guitar first, th..."
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (14.5f));
    g.drawFittedText (available ? juce::String (sub) : juce::String ("Connect your audio interface to use this"), inner.toNearestInt(), juce::Justification::centredTop, 3, 1.0f);
    if (! available) g.endTransparencyLayer();
}

// ======================================================================= headphone delay test

LatencyTest::LatencyTest (AudioEngine& e) : engine (e)
{
    start.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    start.onClick = [this] { engine.startLatencyTest(); grabKeyboardFocus(); };
    tap.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    tap.onClick = [this] { engine.registerTap(); flash = 1.0f; };
    tap.setTriggeredOnMouseDown (true);

    delay.setRange (0.0, 500.0, 1.0);
    delay.setTextValueSuffix (" ms");
    delay.setColour (juce::Slider::thumbColourId, Theme::gold);
    delay.setColour (juce::Slider::trackColourId, Theme::goldDeep);
    delay.setTextBoxStyle (juce::Slider::TextBoxRight, false, 80, 26);
    const float current = engine.getMeasuredLatencyMs();
    delay.setValue (current >= 0 ? current : (engine.isBluetoothOutput() ? 220.0 : 0.0), juce::dontSendNotification);
    seenResult = engine.getLatencyTestResultMs();

    typical.onClick = [this] { setCandidate (220.0f); };
    wired.onClick   = [this] { setCandidate (0.0f); };
    accept.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.5f));
    accept.onClick = [this]
    {
        engine.setMeasuredLatencyMs ((float) delay.getValue());   // saved by the main window and used on every launch
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState (1);
    };
    for (auto* c : std::initializer_list<juce::Component*> { &start, &tap, &delay, &typical, &wired, &accept }) addAndMakeVisible (c);
    setWantsKeyboardFocus (true);
    setSize (600, 470);
    startTimerHz (40);
}

void LatencyTest::setCandidate (float ms) { delay.setValue (ms, juce::dontSendNotification); repaint(); }

void LatencyTest::timerCallback()
{
    const float r = engine.getLatencyTestResultMs();
    if (std::abs (r - seenResult) > 0.01f)
    {
        seenResult = r;
        if (r >= 0) setCandidate (r);
    }
    repaint();
}

bool LatencyTest::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress::spaceKey) { engine.registerTap(); flash = 1.0f; return true; }
    if (k == juce::KeyPress::returnKey) { accept.triggerClick(); return true; }
    return false;
}

void LatencyTest::launch (AudioEngine& e)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new LatencyTest (e));
    o.dialogTitle = "Headphone delay";
    o.dialogBackgroundColour = Theme::panelHi;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

// ======================================================================= recording delay test (wired)

DelayCheck::DelayCheck (AudioEngine& e) : engine (e)
{
    start.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    start.onClick = [this] { ran = true; engine.startDelayCheck(); };
    done.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.5f));
    done.onClick = [this]
    {
        if (engine.isDelayChecking()) engine.stop();
        if (auto* dw = findParentComponentOfClass<juce::DialogWindow>()) dw->exitModalState (1);
    };
    addAndMakeVisible (start);
    addAndMakeVisible (done);
    setSize (620, 430);
    startTimerHz (20);
}

void DelayCheck::timerCallback()
{
    start.setEnabled (! engine.isDelayChecking());
    repaint();
}

void DelayCheck::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    auto r = getLocalBounds().reduced (24);
    g.setColour (Theme::text);
    g.setFont (Theme::display (20.0f));
    g.drawText ("Measure the recording delay", r.removeFromTop (30), juce::Justification::centredLeft);
    r.removeFromTop (8);
    g.setFont (Theme::font (15.0f));
    g.setColour (Theme::textDim);
    g.drawFittedText ("Every computer takes a little time to play a sound and to hear one back. On Windows Audio the driver "
                      "often reports it 100+ ms too short - that's why a part you record over a track can land late.\n\n"
                      "1.  Hold one side of your headphones right against your vocal mic\n"
                      "     (or turn on Loopback in Focusrite Control - then nothing needs to be held).\n"
                      "2.  Headphone volume at a normal level.\n"
                      "3.  Press Start: you hear 6 short hisses. Stay quiet for 5 seconds.",
                      r.removeFromTop (190), juce::Justification::topLeft, 10, 1.0f);
    r.removeFromTop (60);
    const float res = engine.getDelayCheckResultMs();
    juce::String msg; juce::Colour c = Theme::textDim;
    if (engine.isDelayChecking()) { msg = "Listening..."; c = Theme::cyan; }
    else if (ran && res > 0)
    {
        msg = "Your recording delay: " + juce::String (res, 1) + " ms - measured on " + engine.getDelayCheckInput()
            + ".\nEvery part you record now lands exactly on time.";
        c = Theme::green;
    }
    else if (ran && res < -1.5f)
    {
        msg = "Didn't hear the hisses on any input. Hold the headphones closer to the mic, turn them up a little, and Start again.";
        c = Theme::amber;
    }
    else if (engine.getRoundTripMs() > 0) msg = "Measured before: " + juce::String (engine.getRoundTripMs(), 1) + " ms (for this setup).";
    g.setColour (c);
    g.setFont (Theme::font (16.0f, true));
    g.drawFittedText (msg, r.removeFromTop (56), juce::Justification::centredLeft, 3, 1.0f);
}

void DelayCheck::resized()
{
    auto r = getLocalBounds().reduced (24).removeFromBottom (40);
    done.setBounds (r.removeFromRight (140));
    r.removeFromRight (12);
    start.setBounds (r.removeFromRight (200));
}

void DelayCheck::launch (AudioEngine& e)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new DelayCheck (e));
    o.dialogTitle = "Recording delay";
    o.dialogBackgroundColour = Theme::panelHi;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

bool DelayCheck::askFirst (AudioEngine& e)
{
    static juce::String askedFor;
    if (! e.isLayerMode() || ! e.delayIsUncertain() || e.getRoundTripMs() > 0 || askedFor == e.deviceKey()) return false;
    askedFor = e.deviceKey();
    auto* engine = &e;
    Theme::confirm ("Measure your delay first? (5 seconds)",
                    "You're recording over a track on the Windows Audio driver, which hides part of the delay - "
                    "your new part can land 100+ ms late (out of time with the click and the track).\n\n"
                    "A 5-second test fixes this for good. Or press REC again to record anyway.",
                    "Measure now", [engine] { DelayCheck::launch (*engine); });
    return true;
}

void LatencyTest::paint (juce::Graphics& g)
{
    g.fillAll (Theme::panel);
    auto r = getLocalBounds().reduced (24);
    g.setColour (Theme::text);
    g.setFont (Theme::display (18.0f));
    g.drawText ("HOW LATE ARE YOUR HEADPHONES?", r.removeFromTop (28), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (14.0f));
    g.drawFittedText ("Option 1: press Start and tap (or press Space) when you HEAR each of the 10 clicks.\n"
                      "Option 2: just set the value yourself below. Either way press \"Use this delay\" - SpasiX remembers it every time you open the app.",
                      r.removeFromTop (64), juce::Justification::topLeft, 4);

    r.removeFromTop (60);   // buttons
    auto dots = r.removeFromTop (30);
    const bool running = engine.getState() == AudioEngine::State::Calibrating;
    const int played = engine.getLatencyTestClicksPlayed();
    for (int i = 0; i < 10; ++i)
    {
        auto d = juce::Rectangle<float> (16, 16).withCentre ({ (float) dots.getX() + 20.0f + (float) i * 34.0f, (float) dots.getCentreY() });
        g.setColour (running && i < played ? Theme::gold : Theme::line);
        g.fillEllipse (d);
    }
    if (flash > 0.01f)
    {
        Theme::drawGlow (g, tap.getBounds().toFloat(), Theme::gold, 10.0f, flash);
        flash *= 0.85f;
    }

    r.removeFromTop (8);
    const float res = engine.getLatencyTestResultMs();
    g.setFont (Theme::font (15.0f, true));
    auto line = r.removeFromTop (40);
    if (running)        { g.setColour (Theme::cyan);  g.drawText ("Listening for your taps... " + juce::String (engine.getLatencyTestTaps()) + " taps", line, juce::Justification::centredLeft); }
    else if (res >= 0)  { g.setColour (Theme::green); g.drawFittedText ("Test result: " + juce::String (juce::roundToInt (res)) + " ms - adjust below if you like, then press Use this delay.", line, juce::Justification::centredLeft, 2); }
    else if (res < -1)  { g.setColour (Theme::amber); g.drawFittedText ("Only a few taps landed. No problem - try again, or set the delay yourself below.", line, juce::Justification::centredLeft, 2); }

    r.removeFromTop (4);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("HEADPHONE DELAY", r.removeFromTop (18), juce::Justification::centredLeft);
    r.removeFromTop (78);   // slider + presets
    const float cur = engine.getMeasuredLatencyMs();
    g.setFont (Theme::font (13.0f));
    g.drawText (cur >= 0 ? "Currently in use: " + juce::String (juce::roundToInt (cur)) + " ms" : "No delay saved yet.", r.removeFromTop (20), juce::Justification::centredLeft);
}

void LatencyTest::resized()
{
    auto r = getLocalBounds().reduced (24);
    r.removeFromTop (100);
    auto b = r.removeFromTop (48);
    start.setBounds (b.removeFromLeft (160));
    b.removeFromLeft (16);
    tap.setBounds (b.removeFromLeft (220));
    r.removeFromTop (30 + 8 + 40 + 4 + 18);
    delay.setBounds (r.removeFromTop (32));
    r.removeFromTop (8);
    auto p = r.removeFromTop (34);
    typical.setBounds (p.removeFromLeft (220));
    p.removeFromLeft (10);
    wired.setBounds (p.removeFromLeft (120));
    r.removeFromTop (28);
    accept.setBounds (r.removeFromTop (44).removeFromRight (220));
}

// ======================================================================= setup page

static int sessionSignature (const SessionSetup& s)
{
    int sig = (int) s.mode + 1;
    for (auto& t : s.tracks) sig = sig * 31 + (int) t.source * 7 + t.inputChannel;
    return sig;
}

SetupPage::SetupPage (AudioEngine& e) : engine (e)
{
    for (auto m : { RecordingMode::GuitarFirst, RecordingMode::Band, RecordingMode::SplitRig, RecordingMode::VocalOnly, RecordingMode::GuitarOnly, RecordingMode::OneMic, RecordingMode::QuickSketch })
    {
        auto* c = cards.add (new ModeCard (m));
        c->onClick = [this, m] { selectMode (m); };
        c->onBlocked = []
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Connect your audio interface first",
                "This needs your Focusrite (or another audio interface / USB mic): each mic and instrument gets its own track.\n\n"
                "Plug it in with the USB cable and press 'Find my interface' below. Until then you can record with 'Laptop / internal mic' - one track, demo quality.");
        };
        addAndMakeVisible (c);
    }

    autoButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    autoButton.onClick = [this]
    {
        deviceStatus.setText (engine.autoSetup(), juce::dontSendNotification);
        refreshDevices();
        rebuildRows();
    };
    advancedButton.onClick = [this]
    {
        auto* sel = new juce::AudioDeviceSelectorComponent (engine.getDeviceManager(), 1, 8, 2, 2, false, false, false, false);
        sel->setSize (560, 460);
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (sel);
        o.dialogTitle = "Audio Settings";
        o.dialogBackgroundColour = Theme::panelHi;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    };
    latencyButton.onClick = [this] { if (engine.isBluetoothOutput()) LatencyTest::launch (engine); else DelayCheck::launch (engine); };
    useScarlett.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.5f));
    useScarlett.onClick = [this]
    {
        deviceStatus.setText (engine.autoSetup(), juce::dontSendNotification);
        refreshDevices();
        rebuildRows();
        updateScarlett (false);
    };
    searchAgain.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    searchAgain.onClick = [this]
    {
        updateScarlett (true);
        if (scarlett == Scarlett::FoundNotUsed) useScarlett.triggerClick();
    };
    getDriver.onClick = [] { juce::URL ("https://downloads.focusrite.com/focusrite").launchInDefaultBrowser(); };

    inputDevice.onChange = [this]
    {
        const auto name = inputDevice.getText();
        if (name.isEmpty() || name == engine.getInputDeviceName()) return;
        if (AudioEngine::isHeadsetMicName (name))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Headset microphone",
                "Recording from the headphones' microphone makes Windows switch them into 'phone call' mode: "
                "both your recording and what you hear will sound thin and muffled.\n\n"
                "Use the Scarlett (or the laptop mic for quick ideas) and keep the headphones for listening.");
        const auto err = engine.setInputDevice (name);
        if (err.isNotEmpty()) deviceStatus.setText (err, juce::dontSendNotification);
        refreshDevices();
        rebuildRows();
    };
    refreshButton.setTooltip ("Headphones switched on after SpasiX started, or the Scarlett plugged back in? Look for them again.");
    refreshButton.onClick = [this]
    {
        engine.rescanDevicesNow();
        refreshDevices();
        updateScarlett (true);
        const auto midi = engine.enableMidiInputs();   // a MIDI keyboard plugged in just now
        const int inputs = engine.getInputChannelNames().size();
        deviceStatus.setText ("Devices refreshed - " + juce::String (inputs) + " input" + (inputs == 1 ? "" : "s") + " on your interface"
                              + (midi.isEmpty() ? juce::String() : ", MIDI: " + midi.joinIntoString (", ")) + ". Pick your headphones in 'Listen on'.",
                              juce::dontSendNotification);
    };
    outputDevice.onChange = [this]
    {
        const auto name = outputDevice.getText();
        if (name.isEmpty() || name == engine.getOutputDeviceName()) return;
        if (AudioEngine::isHandsFreeName (name))
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "That's the headset's phone-call mode",
                "'" + name + "' is your headphones' phone-call mode: mono, telephone quality and choppy - music sounds bad and different from your exports.\n\n"
                "Pick the same headphones with 'Stereo' in the name instead (e.g. 'Headphones (WH-CH700N Stereo)').\n"
                "Not in the list? Close any app using the headphones' microphone (Zoom, Discord, WhatsApp call), then press 'Refresh devices'.");
        const auto err = engine.setOutputDevice (name);
        if (err.isNotEmpty()) deviceStatus.setText (err, juce::dontSendNotification);
        refreshDevices();
        if (AudioEngine::isBluetoothName (name) && engine.getMeasuredLatencyMs() < 0)
            LatencyTest::launch (engine);   // Bluetooth: measure the delay straight away
    };

    for (auto* l : { &inputLabel, &outputLabel })
    {
        l->setFont (Theme::font (11.5f, true));
        l->setColour (juce::Label::textColourId, Theme::textDim);
    }
    for (auto* l : { &inputInfo, &outputInfo, &deviceStatus })
    {
        l->setFont (Theme::font (13.0f));
        l->setColour (juce::Label::textColourId, Theme::textDim);
    }

    bleedToggle.onClick = [this] { applyRouting(); };
    addButton.onClick = [this] { addInstrument(); };
    scanButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    scanButton.setTooltip ("Plug everything in, press this and play / sing on every input for 8 seconds: SpasiX listens to ALL the inputs "
                           "your interface has (2 on a Scarlett 2i2, 4 on a 4i4, more on bigger ones) and sets up a track for each instrument it hears.");
    scanButton.onClick = [this]
    {
        if (engine.getDeviceManager().getCurrentAudioDevice() == nullptr)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Detect my instruments", "Connect your interface first (Auto Setup).");
            return;
        }
        Theme::confirm ("Detect my instruments",
                        "Plug in everything you want to record. Press Start, then sing and play on every input for 8 seconds - "
                        "all together is fine. SpasiX listens to every input and sets up a track for each instrument it hears.",
                        "Start (8 s)", [this]
                        {
                            scanWaiting = true;
                            engine.startInputScan (8.0);
                            scanButton.setButtonText ("Listening... play and sing now");
                            scanButton.setEnabled (false);
                        });
    };
    addAndMakeVisible (scanButton);
    swapButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    swapButton.setTooltip ("Your vocal mic and guitar are in the other inputs? One click swaps them - SpasiX remembers it.");
    swapButton.onClick = [this] { swapInputs(); };
    detectButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.3f));
    detectButton.setTooltip ("Sing for 4 seconds WITHOUT playing - SpasiX hears which input your mic is in and sets the tracks the right way round.");
    detectButton.onClick = [this]
    {
        detecting = true;
        engine.startSoundCheck (4.0);
        checkResults.setText ("FINDING YOUR VOCAL INPUT...\nSing (or talk) into your mic now - don't play the guitar. 4 seconds.", false);
    };
    soundCheckButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.3f));
    soundCheckButton.onClick = [this]
    {
        engine.startSoundCheck (6.0);
        checkResults.setText ("Listening... sing and play your LOUDEST part now (6 seconds).", false);
    };

    for (auto* ed : { &checkResults, &tips })
    {
        ed->setMultiLine (true);
        ed->setReadOnly (true);
        ed->setScrollbarsShown (true);
        ed->setCaretVisible (false);
        ed->setFont (Theme::font (14.0f));
        ed->setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        ed->setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    }

    noInterfaceText.setText ("NO AUDIO INTERFACE CONNECTED\n\n"
                             "SpasiX only hears your laptop's own microphone. Connect your Focusrite (or any audio interface / USB mic) "
                             "with the USB cable, then press 'Find my interface' - every input appears here and becomes its own track.\n\n"
                             "You can still record with the laptop mic: everything goes on ONE track (voice and guitar together) and the "
                             "quality stays demo level, whatever the AI does afterwards.", juce::dontSendNotification);
    noInterfaceText.setFont (Theme::font (15.0f));
    noInterfaceText.setJustificationType (juce::Justification::topLeft);
    noInterfaceText.setColour (juce::Label::textColourId, Theme::text);
    findInterface.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    findInterface.onClick = [this]
    {
        refreshDevices();
        updateScarlett (true);
        showInterfaceState();
        if (! engine.hasProInterface())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Still no interface",
                "Windows doesn't list an audio interface yet.\n\n1. Plug the USB cable straight into the laptop (no hub) - the interface's light must be on.\n"
                "2. A new Scarlett may start in 'Easy Start' mode: hold its 48V button for 5 s and replug it.\n"
                "3. Install the Focusrite driver (button on the right), then press 'Find my interface' again.");
    };
    laptopAnyway.onClick = [this] { selectMode (RecordingMode::QuickSketch); };
    for (auto* c : std::initializer_list<juce::Component*> { &noInterfaceText, &findInterface, &laptopAnyway }) addChildComponent (c);
    bleedToggle.setVisible (false);   // guitar removal now happens by itself after each take
    micLabel.setFont (Theme::font (12.0f, true));
    micLabel.setColour (juce::Label::textColourId, Theme::textDim);
    micModel.addItemList ({ "Shure SM7B (dynamic)", "Shure SM58 (dynamic)", "Shure MV7 / MV7+ (dynamic, XLR)", "Rode PodMic (dynamic)",
                            "Electro-Voice RE20 (dynamic)", "Other dynamic mic", "Rode NT1 (condenser)", "Audio-Technica AT2020 (condenser)",
                            "Audio-Technica AT4040 (condenser)", "Neumann TLM 102 (condenser)", "Other condenser mic" }, 1);
    micModel.setTextWhenNothingSelected ("Choose your mic - SpasiX shows how to set it up");
    micModel.setTooltip ("A microphone can't tell the interface its name (an XLR cable only carries sound) - pick yours here and SpasiX shows its exact setup.");
    if (auto* p = Theme::settings()) micModel.setSelectedId (p->getIntValue ("micModel", 0), juce::dontSendNotification);
    micModel.onChange = [this]
    {
        if (auto* p = Theme::settings()) { p->setValue ("micModel", micModel.getSelectedId()); p->saveIfNeeded(); }
        showMicGuide (true);
    };
    addAndMakeVisible (micLabel);
    addAndMakeVisible (micModel);
    addChildComponent (coach);
    for (auto* c : std::initializer_list<juce::Component*> { &autoButton, &advancedButton, &latencyButton, &refreshButton, &inputLabel, &outputLabel, &inputInfo,
                                                             &outputInfo, &deviceStatus, &inputDevice, &outputDevice, &bleedToggle, &addButton, &swapButton, &detectButton,
                                                             &soundCheckButton, &checkResults, &tips, &useScarlett, &searchAgain, &getDriver })
        addAndMakeVisible (c);
    tips.setFont (Theme::font (15.0f));

    engine.addChangeListener (this);
    engine.getDeviceManager().addChangeListener (this);
    refreshDevices();
    syncFromEngine();
    updateScarlett (true);
    startTimerHz (2);
}

void SetupPage::updateScarlett (bool rescan)
{
    if (rescan) seenInputs = engine.getAllInputDevices();
    bool found = false;
    for (auto& n : seenInputs) found |= AudioEngine::isFocusriteName (n);
    const auto previous = scarlett;
    scarlett = engine.isUsingFocusrite() ? Scarlett::InUse : found ? Scarlett::FoundNotUsed : Scarlett::NotFound;

    // just plugged in (or the driver just started working): switch to it straight away
    if (previous == Scarlett::NotFound && scarlett == Scarlett::FoundNotUsed && engine.getState() == AudioEngine::State::Stopped)
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SetupPage> (this)] { if (safe != nullptr) safe->useScarlett.triggerClick(); });

    juce::String t;
    if (scarlett == Scarlett::InUse)
    {
        t << "CONNECTED - SpasiX is recording from your Scarlett.\n\n" << tipsFor (engine.getSession().mode);
    }
    else if (scarlett == Scarlett::FoundNotUsed)
    {
        t << "FOUND - your Scarlett is plugged in, but SpasiX is still using " << (engine.getInputDeviceName().isEmpty() ? juce::String ("nothing") : engine.getInputDeviceName())
          << ".\n\nPress 'Use my Scarlett'.";
    }
    else
    {
        t << "NOT FOUND - Windows can't see your Scarlett yet, so SpasiX can't either.\n"
             "(SpasiX talks to the Scarlett through Windows. If Windows doesn't list it as a sound device, no app can use it.)\n\n"
             "Do these in order, then press 'Search again':\n\n"
             "1.  USB: plug the Scarlett straight into the laptop (no hub). The USB light on the Scarlett must be on.\n\n"
             "2.  Easy Start mode: a new Scarlett starts as a USB drive instead of a sound card. If a 'Scarlett' drive shows up in "
             "File Explorer, hold the 48V button for 5 seconds, then unplug the USB cable and plug it back in.\n\n"
             "3.  Driver: on Windows the Scarlett needs the Focusrite driver. Press 'Get the Focusrite driver', pick your Scarlett 4i4, "
             "install 'Focusrite Control', restart the laptop.\n\n"
             "4.  Windows check: right-click the speaker icon > Sound settings > Input. You should see 'Analogue 1 + 2 (Focusrite USB Audio)'.\n\n";
        t << "What Windows shows right now:\n";
        juce::StringArray uniq;
        for (auto& n : seenInputs) uniq.addIfNotAlreadyThere (n.upToFirstOccurrenceOf ("   [", false, false));
        for (auto& n : uniq) t << "  -  " << n << "\n";
        if (uniq.isEmpty()) t << "  (no inputs at all)\n";
    }
    tips.setText (t, false);
    useScarlett.setVisible (scarlett == Scarlett::FoundNotUsed);
    getDriver.setVisible (scarlett == Scarlett::NotFound);
    searchAgain.setVisible (scarlett != Scarlett::InUse);
    repaint (tipsPanel);
    resized();
}

SetupPage::~SetupPage()
{
    engine.removeChangeListener (this);
    engine.getDeviceManager().removeChangeListener (this);
}

void SetupPage::showInterfaceState()
{
    const bool pro = engine.hasProInterface();
    const bool laptopMode = engine.getSession().mode == RecordingMode::QuickSketch || engine.getSession().mode == RecordingMode::OneMic;
    const bool showRouting = pro || laptopMode;
    for (auto* row : rows) for (juce::Component* c : { (juce::Component*) &row->name, (juce::Component*) &row->input, (juce::Component*) &row->source, (juce::Component*) row->meter.get() })
        c->setVisible (showRouting);
    for (juce::Component* c : { (juce::Component*) &scanButton, (juce::Component*) &soundCheckButton, (juce::Component*) &checkResults })
        c->setVisible (showRouting);
    if (! showRouting) for (juce::Component* c : { (juce::Component*) &addButton, (juce::Component*) &swapButton, (juce::Component*) &detectButton })
        c->setVisible (false);
    for (auto* c : cards) c->setAvailable (pro || c->mode == RecordingMode::QuickSketch);
    noInterfaceText.setVisible (! pro);
    findInterface.setVisible (! pro);
    laptopAnyway.setVisible (! pro && ! laptopMode);
    if (pro != proShown) { proShown = pro; if (pro) rebuildRows(); resized(); }
}

void SetupPage::timerCallback()
{
    showInterfaceState();
    // the delay result arrives asynchronously; keep the read-out fresh
    const float ms = engine.getMeasuredLatencyMs();
    if (AudioEngine::isHandsFreeName (engine.getOutputDeviceName()))
    {
        outputInfo.setText ("PHONE-CALL MODE - bad, choppy sound. Pick 'Headphones (... Stereo)' above, or press Refresh devices.", juce::dontSendNotification);
        outputInfo.setColour (juce::Label::textColourId, Theme::red);
        return;
    }
    juce::String out = engine.isBluetoothOutput() ? "Bluetooth headphones." : "Wired - no delay.";
    if (ms > 0 && engine.isBluetoothOutput()) out << "  Delay " << juce::roundToInt (ms) << " ms - SpasiX lines your recordings up automatically.";
    else if (! engine.isBluetoothOutput() && engine.getRoundTripMs() > 0)
        out << "  Recording delay measured: " << juce::String (engine.getRoundTripMs(), 1) << " ms - every part lands on time.";
    else if (engine.delayIsUncertain())
        out << "  Press 'Measure recording delay' once (5 s) - on Windows Audio, parts you add can otherwise land late.";
    else if (! engine.isBluetoothOutput()) out << "  SpasiX lines every recording up by itself (automatic sync).";
    else if (engine.isBluetoothOutput()) out << "  Press 'Headphone delay test' once so your takes line up.";
    outputInfo.setText (out, juce::dontSendNotification);
    outputInfo.setColour (juce::Label::textColourId, (engine.isBluetoothOutput() && ms <= 0) || (engine.delayIsUncertain() && engine.getRoundTripMs() <= 0) ? Theme::amber : Theme::textDim);
    const juce::String bt = engine.isBluetoothOutput() ? "Headphone delay test" : "Measure recording delay";
    if (latencyButton.getButtonText() != bt) latencyButton.setButtonText (bt);
}

void SetupPage::refreshDevices()
{
    const auto ins = engine.getInputDeviceNames();
    inputDevice.clear (juce::dontSendNotification);
    for (int i = 0; i < ins.size(); ++i) inputDevice.addItem (ins[i], i + 1);
    inputDevice.setText (engine.getInputDeviceName(), juce::dontSendNotification);

    const auto outs = engine.getOutputDeviceNames();
    outputDevice.clear (juce::dontSendNotification);
    for (int i = 0; i < outs.size(); ++i) outputDevice.addItem (outs[i], i + 1);
    outputDevice.setText (engine.getOutputDeviceName(), juce::dontSendNotification);

    const auto inName = engine.getInputDeviceName();
    inputInfo.setText (inName.isEmpty() ? "Choose where your microphone / instrument is plugged in." : AudioEngine::describeInputDevice (inName),
                       juce::dontSendNotification);
    inputInfo.setColour (juce::Label::textColourId, AudioEngine::isHeadsetMicName (inName) ? Theme::red : Theme::textDim);
    deviceStatus.setText (engine.getDeviceSummary(), juce::dontSendNotification);
    lastDeviceKey = inName + "|" + engine.getOutputDeviceName();
    timerCallback();
}

void SetupPage::selectMode (RecordingMode m)
{
    if (engine.getSession().mode == m && ! engine.getSession().tracks.empty()) { syncFromEngine(); return; }

    auto apply = [this, m]
    {
        auto s = SessionSetup::defaultsFor (m, SourceType::AcousticGuitarDI, Theme::vocalInput());
        s.bpm = engine.getSession().bpm;
        engine.setSession (s);
        syncFromEngine();
    };
    if (engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Recording", "Stop the recording before you change the mode.");
        syncFromEngine();
        return;
    }
    if (engine.getTakes().isEmpty() || engine.getSession().tracks.empty()) { apply(); return; }

    syncFromEngine();   // keep the old card lit until the user agrees
    Theme::confirm ("Switch to " + juce::String (toString (m)) + "?",
                    "Your tracks and their sound settings (chains, presets) will be set up fresh for the new mode.\n"
                    "Your recorded takes stay safe on disk.",
                    "Switch mode", apply);
}

void SetupPage::syncFromEngine()
{
    const auto& s = engine.getSession();
    shownSignature = sessionSignature (s);
    for (auto* c : cards) c->setSelected (c->mode == s.mode);
    bleedToggle.setToggleState (s.bleedCancel, juce::dontSendNotification);
    tips.setText (tipsFor (s.mode), false);
    rebuildRows();
}

void SetupPage::rebuildRows()
{
    rows.clear();
    const auto& s = engine.getSession();
    auto inputs = engine.getInputChannelNames();
    for (int i = inputs.size(); i < 2; ++i) inputs.add ("Input " + juce::String (i + 1) + " (not connected)");

    for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
    {
        auto* row = rows.add (new Row());
        const auto& tr = s.tracks[(size_t) t];
        row->name.setText (juce::String (tr.name), juce::dontSendNotification);
        row->name.setFont (Theme::font (15.0f, true));

        // each input can feed one track only: inputs used by other tracks are greyed out
        for (int i = 0; i < inputs.size(); ++i)
        {
            bool taken = false;
            for (int o = 0; o < (int) s.tracks.size(); ++o)
                if (o != t && s.tracks[(size_t) o].inputChannel == i) taken = true;
            row->input.addItem (juce::String (i + 1) + ": " + inputs[i] + (taken ? "  (in use)" : ""), i + 1);
            row->input.setItemEnabled (i + 1, ! taken);
        }
        {
            bool instTaken = false;
            for (int o = 0; o < (int) s.tracks.size(); ++o)
                if (o != t && s.tracks[(size_t) o].inputChannel == AudioEngine::instrumentInput) instTaken = true;
            row->input.addSeparator();
            row->input.addItem ("SpasiX instrument (piano, bass, drums...)" + juce::String (instTaken ? "  (in use)" : ""), 5000);
            row->input.setItemEnabled (5000, ! instTaken);
        }
        row->input.setSelectedId (tr.inputChannel == AudioEngine::instrumentInput ? 5000 : tr.inputChannel + 1, juce::dontSendNotification);

        std::vector<SourceType> options;
        if (tr.source == SourceType::OneMicCombined)
            options = { SourceType::OneMicCombined, SourceType::Vocal, SourceType::AcousticGuitarMic };
        else if (tr.source == SourceType::PhoneOrLaptopMic)
            options = { SourceType::PhoneOrLaptopMic, SourceType::Vocal };
        else
            for (auto o : spasix::allSourceTypes)   // any instrument on any input: vocals, guitars, bass, keys, drums, sax...
                if (o != SourceType::OneMicCombined && o != SourceType::PhoneOrLaptopMic) options.push_back (o);
        for (auto o : options) row->source.addItem (o == SourceType::Generic ? "Other instrument" : toString (o), (int) o + 1);
        row->source.setSelectedId ((int) tr.source + 1, juce::dontSendNotification);

        row->input.onChange = [this] { applyRouting(); };
        row->source.onChange = [this] { applyRouting(); };
        row->meter = std::make_unique<LevelMeter> ([this, t] { return engine.getInputPeak (t); }, false);

        // the vocal / main track stays; extra instrument lines can be removed
        const bool removable = t > 0 && s.mode != RecordingMode::OneMic && s.mode != RecordingMode::QuickSketch;
        row->remove.onClick = [this, t] { removeTrack (t); };

        addAndMakeVisible (row->name);
        addAndMakeVisible (row->input);
        addAndMakeVisible (row->source);
        addAndMakeVisible (*row->meter);
        addChildComponent (row->remove);
        row->remove.setVisible (removable);
    }

    const bool canAdd = s.mode == RecordingMode::Band ? (int) s.tracks.size() < AudioEngine::maxTracks
                      : s.mode != RecordingMode::OneMic && s.mode != RecordingMode::QuickSketch
                        && (int) s.tracks.size() < juce::jmin (AudioEngine::maxTracks, juce::jmax (2, inputs.size()));
    addButton.setVisible (canAdd);

    bool hasVocal = false, hasRef = false;
    for (auto& tr : s.tracks) { hasVocal |= tr.source == SourceType::Vocal; hasRef |= tr.isBleedReference; }
    bleedToggle.setVisible (s.mode == RecordingMode::SplitRig && hasVocal && hasRef);
    int vocalIn = -1, guitarIn = -1;
    for (auto& tr : s.tracks)
    {
        if (tr.source == SourceType::Vocal && vocalIn < 0) vocalIn = tr.inputChannel;
        else if (isGuitar (tr.source) && guitarIn < 0) guitarIn = tr.inputChannel;
    }
    swapButton.setVisible (vocalIn >= 0 && guitarIn >= 0);
    detectButton.setVisible (swapButton.isVisible());
    swapButton.setButtonText ("Vocal in input " + juce::String (vocalIn + 1) + ", guitar in " + juce::String (guitarIn + 1) + "   -   SWAP");
    resized();
    repaint();
}

void SetupPage::applyRouting()
{
    auto s = engine.getSession();
    for (int t = 0; t < rows.size() && t < (int) s.tracks.size(); ++t)
    {
        s.tracks[(size_t) t].inputChannel = rows[t]->input.getSelectedId() == 5000 ? AudioEngine::instrumentInput
                                                                                   : juce::jmax (0, rows[t]->input.getSelectedId() - 1);
        if (rows[t]->source.getSelectedId() > 0)
        {
            const auto was = s.tracks[(size_t) t].source;
            const auto now = (SourceType) (rows[t]->source.getSelectedId() - 1);
            s.tracks[(size_t) t].source = now;
            // a track still named after its old kind takes the new kind's name ("Instrument 3" -> "Bass")
            auto& name = s.tracks[(size_t) t].name;
            const juce::String n (name);
            if (was != now && (n == juce::String (toString (was)) || n.startsWith ("Instrument") || n == "Guitar" || n == "Lead Vocal" || n == "Vocal"
                               || n == "Bass" || n == "Drums" || n == "Keys" || n == "Sax" || n == "Backing Vocal" || n == "Electric Guitar"))
            {
                const char* nice = now == SourceType::Vocal ? "Lead Vocal" : now == SourceType::BackingVocal ? "Backing Vocal"
                                 : now == SourceType::Bass ? "Bass" : now == SourceType::Drums ? "Drums" : now == SourceType::Keys ? "Keys"
                                 : now == SourceType::Horns ? "Sax" : now == SourceType::ElectricGuitarDI || now == SourceType::ElectricGuitarMic ? "Electric Guitar"
                                 : isGuitar (now) ? "Guitar" : "Instrument";
                bool taken = false;
                for (int o = 0; o < (int) s.tracks.size(); ++o) if (o != t && s.tracks[(size_t) o].name == nice) taken = true;
                name = taken ? std::string (nice) + " " + std::to_string (t + 1) : std::string (nice);
            }
        }
    }
    s.bleedCancel = bleedToggle.getToggleState();
    shownSignature = sessionSignature (s);
    engine.setSession (s);
    rebuildRows();
}

void SetupPage::swapInputs()
{
    auto s = engine.getSession();
    int v = -1, g = -1;
    for (int i = 0; i < (int) s.tracks.size(); ++i)
    {
        if (s.tracks[(size_t) i].source == SourceType::Vocal && v < 0) v = i;
        else if (isGuitar (s.tracks[(size_t) i].source) && g < 0) g = i;
    }
    if (v < 0 || g < 0) return;
    std::swap (s.tracks[(size_t) v].inputChannel, s.tracks[(size_t) g].inputChannel);
    if (auto* p = Theme::settings()) p->setValue ("vocalInput", s.tracks[(size_t) v].inputChannel == 1 ? 1 : 0);
    engine.setSession (s);
    syncFromEngine();
}

void SetupPage::addInstrument()
{
    auto s = engine.getSession();
    if ((int) s.tracks.size() >= AudioEngine::maxTracks) return;

    int free = 0;
    for (bool used = true; used; )
    {
        used = false;
        for (auto& tr : s.tracks) if (tr.inputChannel == free) { used = true; ++free; break; }
    }

    int guitars = 0;
    bool hasRef = false;
    for (auto& tr : s.tracks) { if (isGuitar (tr.source)) ++guitars; hasRef |= tr.isBleedReference; }

    TrackSetup tr;
    tr.name = guitars == 0 ? "Guitar" : "Instrument " + std::to_string (s.tracks.size() + 1);
    tr.inputChannel = free;
    tr.source = guitars == 0 ? SourceType::AcousticGuitarDI : SourceType::Generic;
    // every interface input already has a track: the new one plays a SpasiX instrument (if that's free)
    bool instrumentUsed = false;
    for (auto& t : s.tracks) instrumentUsed |= t.inputChannel == AudioEngine::instrumentInput;
    if (free >= engine.getInputChannelNames().size() && ! instrumentUsed)
    {
        tr.inputChannel = AudioEngine::instrumentInput;
        tr.source = SourceType::Keys;
        tr.name = "Keys";
    }
    tr.isBleedReference = ! hasRef && guitars == 0;
    s.tracks.push_back (tr);

    // a vocal plus instrument lines is a Split Rig session; more than two tracks is the full studio
    if (s.mode == RecordingMode::VocalOnly) s.mode = RecordingMode::SplitRig;
    if (s.tracks.size() > 2 && s.mode != RecordingMode::Band) s.mode = RecordingMode::Band;
    engine.setSession (s);
    syncFromEngine();
}

void SetupPage::removeTrack (int index)
{
    auto s = engine.getSession();
    if (index <= 0 || index >= (int) s.tracks.size()) return;
    const bool wasRef = s.tracks[(size_t) index].isBleedReference;
    s.tracks.erase (s.tracks.begin() + index);
    if (wasRef)
        for (auto& tr : s.tracks) if (isGuitar (tr.source)) { tr.isBleedReference = true; break; }
    if (s.mode == RecordingMode::SplitRig && s.tracks.size() == 1) s.mode = RecordingMode::VocalOnly;
    engine.setSession (s);
    syncFromEngine();
}

void SetupPage::changeListenerCallback (juce::ChangeBroadcaster* src)
{
    if (scanWaiting && engine.isInputScanReady())
    {
        scanWaiting = false;
        scanButton.setEnabled (true);
        scanButton.setButtonText ("Detect my instruments (every input)");
        showScanResults();
    }
    if (src == &engine.getDeviceManager())
    {
        if (engine.getInputDeviceName() + "|" + engine.getOutputDeviceName() != lastDeviceKey) refreshDevices();
        deviceStatus.setText (engine.getDeviceSummary(), juce::dontSendNotification);
        rebuildRows();
        updateScarlett (true);   // plugged in / out: check again
        return;
    }
    if (sessionSignature (engine.getSession()) != shownSignature)
        syncFromEngine();
    if (engine.hasSoundCheckResults() && engine.getState() == AudioEngine::State::Stopped)
        showSoundCheckResults();
}

void SetupPage::showSoundCheckResults()
{
    const auto results = engine.getSoundCheckResults();
    if (detecting)
    {
        detecting = false;
        const auto& s = engine.getSession();
        int v = -1, g = -1;
        for (int i = 0; i < (int) s.tracks.size(); ++i)
        {
            if (s.tracks[(size_t) i].source == SourceType::Vocal && v < 0) v = i;
            else if (isGuitar (s.tracks[(size_t) i].source) && g < 0) g = i;
        }
        if (v < 0 || g < 0 || v >= (int) results.size() || g >= (int) results.size()) return;
        const float pv = results[(size_t) v].peakDb, pg = results[(size_t) g].peakDb;
        juce::String text;
        if (juce::jmax (pv, pg) < -50.0f)
            text = "I didn't hear anything on either input. Check the mic cable, 48V (condensers only) and turn the GAIN up, then try again.";
        else if (pg > pv + 6.0f)
        {
            swapInputs();
            const auto& now = engine.getSession();
            text = "Your voice came in on input " + juce::String (now.tracks[(size_t) v].inputChannel + 1) + " - fixed: Lead Vocal is input "
                 + juce::String (now.tracks[(size_t) v].inputChannel + 1) + ", Guitar is input " + juce::String (now.tracks[(size_t) g].inputChannel + 1)
                 + ". SpasiX remembers this.";
        }
        else if (pv > pg + 6.0f)
            text = "All good: your voice is on input " + juce::String (s.tracks[(size_t) v].inputChannel + 1) + " - the tracks are the right way round.";

        else
            text = "Both inputs were about as loud, so I couldn't tell. Sing again without playing the guitar - or press SWAP yourself.";
        checkResults.setText ("FIND MY VOCAL INPUT\n" + text, false);
        return;
    }
    juce::String text;
    const auto& s = engine.getSession();
    for (size_t t = 0; t < results.size(); ++t)
    {
        const auto& r = results[t];
        text << (t < s.tracks.size() ? juce::String (s.tracks[t].name) : "Track") << ":  peak " << juce::String (r.peakDb, 1) << " dBFS,  noise "
             << juce::String (juce::roundToInt (r.noiseFloorDb)) << " dBFS\n";

        bool any = false;
        for (const auto& is : r.issues)
        {
            if (is.type == IssueType::Clipping || is.type == IssueType::TooHot || is.type == IssueType::TooQuiet || is.type == IssueType::NoisyRoom
                || is.type == IssueType::Boomy || is.type == IssueType::Plosive)
            {
                text << "   - " << juce::String (is.title) << ": " << juce::String (is.fix) << "\n";
                any = true;
            }
        }
        // what to turn, in plain words
        const auto src = t < s.tracks.size() ? s.tracks[t].source : SourceType::Generic;
        const juce::String in = "input " + juce::String ((t < s.tracks.size() ? s.tracks[t].inputChannel : (int) t) + 1);
        const bool pickup = src == SourceType::AcousticGuitarDI || src == SourceType::ElectricGuitarDI;
        if (r.peakDb < -60.0f)
            text << "   - No signal. Check the cable, that it's in " << in << ", and turn that GAIN knob up.\n";
        else if (r.peakDb > -1.0f)
            text << "   - TOO LOUD (it distorts): turn the Scarlett GAIN for " << in << " down a little"
                 << (pickup ? " - or the guitar's own volume knob." : " - or sing a bit further from the mic.") << "\n";
        else if (r.peakDb < -20.0f)
        {
            if (pickup) text << "   - Too quiet: first turn the GUITAR's own volume knob all the way up, then turn the Scarlett GAIN for " << in << " up until the ring is green when you strum hard.\n";
            else        text << "   - Too quiet: turn the Scarlett GAIN for " << in << " up, and sing 5-15 cm from the mic. The ring should be green on your loudest notes.\n";
        }
        else if (r.peakDb < -12.0f)
            text << "   - A little quiet: turn the Scarlett GAIN for " << in << " up a quarter turn" << (pickup ? " (guitar volume knob fully up first)" : "") << ".\n";
        else if (! any)
            text << "   - Perfect level. You're ready to record.\n";
        text << "\n";
    }
    checkResults.setText (text, false);
}

juce::String SetupPage::tipsFor (RecordingMode m) const
{
    switch (m)
    {
        case RecordingMode::SplitRig:
        {
            int vIn = 1, gIn = 2;
            for (auto& tr : engine.getSession().tracks)
            {
                if (tr.source == SourceType::Vocal) vIn = tr.inputChannel + 1;
                else if (isGuitar (tr.source)) gIn = tr.inputChannel + 1;
            }
            return "SCARLETT 4i4 HOOK-UP   (vocal in input " + juce::String (vIn) + ", guitar in input " + juce::String (gIn) + " - use SWAP on the left if yours are the other way)\n"
                   "1.  Vocal mic -> Input " + juce::String (vIn) + " with an XLR cable.  INST must be OFF on this input (INST on a mic = thin, phone-like voice).\n"
                   "     SM7B / SM58: 48V OFF.  Condenser mic: 48V ON.  Turn the gain up until the halo is green when you sing loud.\n"
                   "2.  Guitar -> Input " + juce::String (gIn) + " with a jack cable, press the INST button on THIS input only.\n"
                   "3.  Wear headphones - speakers leak into the mic.\n"
                   "4.  Point the BACK of the vocal mic towards the guitar: cardioid mics reject sound from behind.\n"
                   "5.  Press Sound Check, play and sing your loudest part. Halos green, a flicker of amber, never red.\n\n"
                   "SpasiX records both inputs dry and untouched. All effects stay editable after recording.";
        }
        case RecordingMode::OneMic:
            return "ONE-MIC PLACEMENT\n"
                   "1.  Mic -> Input 1. Condenser: 48V ON.  SM7B / SM58: 48V OFF.\n"
                   "2.  Place the mic about 25-30 cm away, aimed between your mouth and where the neck meets the body.\n"
                   "3.  Higher = more voice.  Lower = more guitar.  Run Sound Check and adjust.\n"
                   "4.  The SM7B is very directional and needs lots of gain - for this mode a condenser captures the guitar better.\n"
                   "5.  Record in the deadest room you have (sofa, curtains, bookshelves).";
        case RecordingMode::QuickSketch:
            return "QUICK SKETCH\n"
                   "1.  Open Advanced audio settings and choose your laptop or phone microphone.\n"
                   "2.  Sit 30-50 cm away in a quiet room, away from hard walls and the laptop fan.\n"
                   "3.  SpasiX applies heavier cleanup so ideas still sound good.\n"
                   "4.  Love the idea? Re-record it in Split Rig or One Mic mode for the final version.";
        case RecordingMode::VocalOnly:
            return "VOCAL ONLY\n"
                   "1.  Vocal mic (SM7B / SM58) -> Input 1 with an XLR cable.  48V OFF for dynamic mics, ON for condensers.\n"
                   "2.  Headphones into the Scarlett's headphone socket.\n"
                   "3.  Singing over a backing / karaoke track? Load it in the Record tab - you'll hear it while you sing and it's mixed into the final song.\n"
                   "4.  Sing 5-10 cm from an SM7B (closer = warmer and bassier).\n"
                   "5.  Press Sound Check and sing your loudest line.";
        case RecordingMode::Band:
            return "FULL STUDIO / BAND\n"
                   "1.  Plug in what you play now - one instrument per input (a Scarlett 2i2 has 2, a 4i4 has 4, bigger interfaces more).\n"
                   "2.  Press 'Detect my instruments': SpasiX hears what's on each input and makes a track for it. Or set each line by hand below.\n"
                   "3.  '+ Add track' for more lines - an input, or 'SpasiX instrument' (piano, bass, drums played in SpasiX).\n"
                   "4.  Record. Then on the Record tab, '+ Add a part to this take' records the next instrument while you hear the others - "
                   "bass, keys, drums, sax, harmonies, up to " + juce::String (AudioEngine::maxTracks) + " tracks per song.\n"
                   "5.  Mix tab: every track gets its own presets. AI PRODUCER mixes, masters and exports the whole band.";
        case RecordingMode::GuitarFirst:
            return "GUITAR FIRST, THEN VOCAL  (the way studios record)\n"
                   "1.  Studio mic -> Input 1 (XLR), about 20 cm from the 12th fret, aimed where the neck meets the body.\n"
                   "2.  Guitar pickup -> Input 2 (jack cable), press INST.  Guitar volume about 3/4.\n"
                   "3.  Record the guitar: BOTH inputs record at once - two dry lines of one guitar (the mic's wood and air + the pickup's clarity).\n"
                   "4.  Then press 'Record your vocal' on the Record tab: point the mic at your mouth and sing over your guitar.\n"
                   "    No guitar in the vocal mic = the cleanest vocal, and the AI blends the two guitar lines into one wide acoustic.\n"
                   "5.  Sound Check: play your hardest strum - set both gains so it peaks around -10 dB (never red).";
        case RecordingMode::GuitarOnly:
            return "GUITAR ONLY\n"
                   "1.  Electric or acoustic with a pickup -> Input 1 with a jack cable, press INST.\n"
                   "2.  Acoustic without a pickup: put a mic 15-20 cm from where the neck meets the body (Input 1, XLR).\n"
                   "3.  Pick the right guitar type in the second box below - it chooses the presets and amp sounds.\n"
                   "4.  Press Sound Check and play your hardest strum.";
    }
    return {};
}

void SetupPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, devicePanel.toFloat(), "Audio devices", Theme::violet);
    Theme::drawPanel (g, routingPanel.toFloat(), "Tracks & sound check", Theme::gold);
    const auto col = scarlett == Scarlett::InUse ? Theme::green : scarlett == Scarlett::FoundNotUsed ? Theme::amber : Theme::red;
    Theme::drawPanel (g, tipsPanel.toFloat(), "Your Scarlett", col);
    auto dot = juce::Rectangle<float> (14, 14).withCentre ({ (float) tipsPanel.getRight() - 30.0f, (float) tipsPanel.getY() + 22.0f });
    Theme::drawGlow (g, dot, col, 8.0f, 0.8f);
    g.setColour (col);
    g.fillEllipse (dot);
}

void SetupPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto cardsRow = r.removeFromTop (juce::jmin (190, r.getHeight() / 5));
    const int cw = cardsRow.getWidth() / juce::jmax (1, cards.size());
    for (auto* c : cards) c->setBounds (cardsRow.removeFromLeft (cw));
    r.removeFromTop (10);

    auto left = r.removeFromLeft (r.getWidth() * 3 / 5);
    devicePanel = left.removeFromTop (196).reduced (10, 0);
    left.removeFromTop (12);
    routingPanel = left.reduced (10, 0);
    tipsPanel = r.reduced (10, 0);

    {
        auto d = devicePanel.reduced (20, 14);
        d.removeFromTop (30);
        auto line = d.removeFromTop (34);
        inputLabel.setBounds (line.removeFromLeft (100));
        inputDevice.setBounds (line.removeFromLeft (360).reduced (0, 2));
        line.removeFromLeft (10);
        inputInfo.setBounds (line);
        d.removeFromTop (6);
        line = d.removeFromTop (34);
        outputLabel.setBounds (line.removeFromLeft (100));
        outputDevice.setBounds (line.removeFromLeft (360).reduced (0, 2));
        line.removeFromLeft (10);
        latencyButton.setBounds (line.removeFromLeft (200));
        line.removeFromLeft (8);
        refreshButton.setBounds (line.removeFromLeft (150));
        d.removeFromTop (2);
        outputInfo.setBounds (d.removeFromTop (22).withTrimmedLeft (100));
        d.removeFromTop (6);
        auto buttons = d.removeFromTop (32);
        autoButton.setBounds (buttons.removeFromLeft (140));
        buttons.removeFromLeft (8);
        advancedButton.setBounds (buttons.removeFromLeft (110));
        buttons.removeFromLeft (12);
        deviceStatus.setBounds (buttons);
    }
    if (! engine.hasProInterface())
    {
        // no interface: the message and the two choices; the laptop track (Quick idea) under them when chosen
        auto p = routingPanel.reduced (20, 14);
        p.removeFromTop (34);
        const bool laptopMode = engine.getSession().mode == RecordingMode::QuickSketch || engine.getSession().mode == RecordingMode::OneMic;
        // the text takes what is left after the buttons and every track row - the rows are never cut off
        const int rowsH = (int) rows.size() * 30 + 10;
        noInterfaceText.setBounds (p.removeFromTop (juce::jlimit (60, laptopMode ? 120 : 150, p.getHeight() - 36 - rowsH)));
        auto b = p.removeFromTop (36);
        findInterface.setBounds (b.removeFromLeft (200)); b.removeFromLeft (10);
        if (laptopAnyway.isVisible()) laptopAnyway.setBounds (b.removeFromLeft (juce::jmin (380, b.getWidth())));
        p.removeFromTop (10);
        for (auto* row : rows)
        {
            auto line = p.removeFromTop (28);
            row->name.setBounds (line.removeFromLeft (120));
            row->input.setBounds (line.removeFromLeft (230).reduced (4, 2));
            row->source.setBounds (line.removeFromLeft (220).reduced (4, 2));
            row->meter->setBounds (line.reduced (8, 10));
        }
    }
    else
    {
        auto p = routingPanel.reduced (20, 14);
        p.removeFromTop (34);
        // with many tracks the lines get slimmer so the buttons below always fit
        const int lineH = juce::jlimit (24, 32, (p.getHeight() - 34 - 34 - 34 - 30) / juce::jmax (1, rows.size()) - 4);
        for (auto* row : rows)
        {
            auto line = p.removeFromTop (lineH);
            row->name.setBounds (line.removeFromLeft (120));
            row->input.setBounds (line.removeFromLeft (230).reduced (4, 2));
            row->source.setBounds (line.removeFromLeft (220).reduced (4, 2));
            row->remove.setBounds (line.removeFromRight (30).reduced (2));
            row->meter->setBounds (line.reduced (8, 10));
            p.removeFromTop (4);
        }
        p.removeFromTop (4);
        {
            // row 1: build the session; row 2: check it
            auto actions = p.removeFromTop (34);
            scanButton.setBounds (actions.removeFromLeft (juce::jmin (300, actions.getWidth() / 2)));
            actions.removeFromLeft (10);
            if (addButton.isVisible()) addButton.setBounds (actions.removeFromLeft (juce::jmin (200, actions.getWidth())));
            p.removeFromTop (8);
        }
        auto actions = p.removeFromTop (34);
        soundCheckButton.setBounds (actions.removeFromLeft (170));
        actions.removeFromLeft (10);
        if (swapButton.isVisible()) { swapButton.setBounds (actions.removeFromLeft (juce::jmin (300, actions.getWidth()))); actions.removeFromLeft (10); }
        if (detectButton.isVisible()) detectButton.setBounds (actions.removeFromLeft (juce::jmin (190, actions.getWidth())));
        p.removeFromTop (6);
        if (bleedToggle.isVisible()) bleedToggle.setBounds (p.removeFromTop (26));
        p.removeFromTop (4);
        checkResults.setBounds (p);
    }
    {
        auto t = tipsPanel.reduced (20, 14).withTrimmedTop (34);
        {
            auto mr = t.removeFromTop (30);
            micLabel.setBounds (mr.removeFromLeft (110));
            micModel.setBounds (mr.removeFromLeft (juce::jmin (360, mr.getWidth())).reduced (0, 2));
            t.removeFromTop (8);
        }
        auto b = t.removeFromBottom (40);
        for (auto* btn : { &useScarlett, &searchAgain, &getDriver })
            if (btn->isVisible()) { btn->setBounds (b.removeFromLeft (btn == &getDriver ? 230 : 170).reduced (0, 2)); b.removeFromLeft (8); }
        t.removeFromBottom (8);
        // the live coach under the hook-up tips (whenever an input is open)
        const bool showCoach = engine.getDeviceManager().getCurrentAudioDevice() != nullptr && ! engine.getSession().tracks.empty();
        coach.setVisible (showCoach);
        if (showCoach) { coach.setBounds (t.removeFromBottom (juce::jmin (220, t.getHeight() / 2))); t.removeFromBottom (8); }
        tips.setBounds (t);
    }
}

void SetupPage::showScanResults()
{
    const auto res = engine.getInputScan();
    const auto names = engine.getInputChannelNames();
    juce::String text;
    std::vector<std::pair<int, spasix::SourceType>> found;
    for (auto& [ch, g] : res)
    {
        const auto inputName = "Input " + juce::String (ch + 1) + (ch < names.size() ? " (" + names[ch] + ")" : juce::String());
        if (! g.active) { text << inputName << ":  nothing\n"; continue; }
        text << inputName << ":  " << spasix::toString (g.source) << "  -  " << juce::String (g.why).upToFirstOccurrenceOf (" (", false, false) << "\n";
        found.push_back ({ ch, g.source });
    }
    if (found.empty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Detect my instruments",
            "SpasiX didn't hear anything on any input.\n\n" + text + "\nCheck the cables, the GAIN knobs and the INST / 48V buttons, then try again.");
        return;
    }
    Theme::confirm ("What SpasiX heard", text + "\nSet up one track for each instrument it heard? (You can change any of them below.)", "Set up these tracks",
                    [this, found]
                    {
                        auto s = engine.getSession();
                        s.tracks.clear();
                        std::map<std::string, int> used;
                        bool ref = false;
                        for (auto& [ch, src] : found)
                        {
                            spasix::TrackSetup tr;
                            std::string nice = src == spasix::SourceType::Vocal ? "Lead Vocal" : src == spasix::SourceType::BackingVocal ? "Backing Vocal"
                                             : src == spasix::SourceType::Bass ? "Bass" : src == spasix::SourceType::Drums ? "Drums" : src == spasix::SourceType::Keys ? "Keys"
                                             : src == spasix::SourceType::Horns ? "Sax" : spasix::isGuitar (src) ? "Guitar" : "Instrument";
                            if (++used[nice] > 1) nice += " " + std::to_string (used[nice]);
                            tr.name = nice;
                            tr.inputChannel = ch;
                            tr.source = src;
                            tr.isBleedReference = ! ref && spasix::isGuitar (src);
                            ref |= tr.isBleedReference;
                            s.tracks.push_back (tr);
                            if (src == spasix::SourceType::Vocal)
                                if (auto* p = Theme::settings()) p->setValue ("vocalInput", ch == 1 ? 1 : 0);
                        }
                        // the vocal first: it's the lead of the song
                        std::stable_sort (s.tracks.begin(), s.tracks.end(), [] (const spasix::TrackSetup& a, const spasix::TrackSetup& b)
                                          { return a.source == spasix::SourceType::Vocal && b.source != spasix::SourceType::Vocal; });
                        if (s.tracks.size() > 1) s.mode = spasix::RecordingMode::SplitRig;
                        else s.mode = s.tracks[0].source == spasix::SourceType::Vocal ? spasix::RecordingMode::VocalOnly
                                    : spasix::isGuitar (s.tracks[0].source) ? spasix::RecordingMode::GuitarOnly : spasix::RecordingMode::SplitRig;
                        engine.setSession (s);
                        syncFromEngine();
                    });
}

void SetupPage::showMicGuide (bool popup)
{
    const auto name = micModel.getText();
    if (name.isEmpty()) return;
    const bool dynamic = name.contains ("dynamic");
    const bool sm7b = name.contains ("SM7B"), re20 = name.contains ("RE20"), podmic = name.contains ("PodMic");
    juce::String g;
    g << "SETTING UP: " << name.upToFirstOccurrenceOf (" (", false, false).toUpperCase() << "\n\n";
    g << "1.  XLR cable from the mic into Input 1 of the Scarlett.\n";
    if (dynamic)
    {
        g << "2.  48V (phantom power) OFF - a dynamic mic doesn't use it. INST and PAD off on that input.\n";
        if (sm7b || re20 || podmic)
            g << "3.  GAIN: this mic is very quiet - turn the gain up to about 3/4 or more. On a Scarlett 4th gen (Gen 4) that's enough.\n"
                 "     On an older (3rd gen) Scarlett it may still be too quiet: an inline booster (Cloudlifter, Fethead, ~80-150 $) fixes that.\n";
        else
            g << "3.  GAIN: about halfway; sing your loudest line and keep the ring green (amber at the very top is fine, never red).\n";
        g << "4.  Sing 3-10 cm away, straight into the FRONT of the mic (not the top). Closer = warmer, more bass; further = lighter.\n";
        if (sm7b) g << "5.  On the back: bass roll-off OFF (flat) and presence boost OFF - SpasiX does both, more gently.\n"
                       "6.  Keep the windscreen on: it stops the 'p' pops.\n";
        else g << "5.  A pop filter or foam helps against 'p' pops.\n";
        g << "\nWHY IT'S GOOD FOR YOU: a dynamic mic hears mostly what's right in front of it - much less room and much less guitar "
             "than a condenser. Great for singing and playing at the same time.";
    }
    else
    {
        g << "2.  48V (phantom power) ON for that input - a condenser needs it. INST off.\n"
             "3.  GAIN: about a third to halfway; sing your loudest line and keep the ring green.\n"
             "4.  Sing 15-25 cm away with a pop filter in between.\n"
             "5.  It hears the whole room: blankets or a reflection filter behind you make a big difference.\n"
             "\nWHY: a condenser gives the most detail and air - best when you record the vocal on its own, after the guitar.";
    }
    g << "\n\nThen press Sound Check and sing your loudest line: SpasiX tells you if the level is right.";
    if (popup) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Your mic: " + name, g);
}
