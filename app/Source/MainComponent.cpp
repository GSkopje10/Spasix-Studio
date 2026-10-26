#include "MainComponent.h"

// ======================================================================= tab strip

TabStrip::TabStrip() { startTimerHz (60); }

juce::Rectangle<float> TabStrip::tabBounds (int i) const
{
    const float w = juce::jmin (175.0f, (float) getWidth() / (float) names.size());
    return { (float) i * w, 0.0f, w, (float) getHeight() };
}

void TabStrip::setCurrent (int i)
{
    current = juce::jlimit (0, names.size() - 1, i);
    if (onChange) onChange (current);
}

void TabStrip::timerCallback()
{
    const float target = (float) current;
    if (std::abs (indicator - target) > 0.001f) { indicator += (target - indicator) * 0.2f; repaint(); }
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

void TabStrip::paint (juce::Graphics& g)
{
    for (int i = 0; i < names.size(); ++i)
    {
        auto r = tabBounds (i);
        const bool on = i == current;
        g.setColour (on ? Theme::gold : (i == hover ? Theme::text : Theme::textDim));
        g.setFont (Theme::font (11.0f, true));
        g.drawText (juce::String (i + 1).paddedLeft ('0', 2), r.removeFromTop (r.getHeight() * 0.42f), juce::Justification::centredBottom);
        g.setFont (Theme::display (15.0f));
        g.drawText (names[i].toUpperCase(), r.withTrimmedBottom (8), juce::Justification::centredTop);
    }

    // gliding underline
    auto first = tabBounds (0);
    auto ind = juce::Rectangle<float> (first.getWidth() * 0.5f, 3.0f)
                   .withCentre ({ first.getWidth() * (indicator + 0.5f), (float) getHeight() - 3.0f });
    Theme::drawGlow (g, ind, Theme::gold, 6.0f, 0.9f);
    juce::ColourGradient grad (Theme::violet, ind.getX(), 0, Theme::gold, ind.getRight(), 0, false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (ind, 1.5f);
}

// ======================================================================= main component

MainComponent::MainComponent()
    : meterL ([this] { return engine.getMasterPeakL(); }, false),
      meterR ([this] { return engine.getMasterPeakR(); }, false)
{
    pages = { &setup, &record, &song, &coach, &band, &mix, &master };
    for (auto* p : pages) addChildComponent (p);
    addAndMakeVisible (tabs);
    tabs.onChange = [this] (int i) { showPage (i); };

    recButton.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.3f));
    recButton.onClick = [this]
    {
        const auto st = engine.getState();
        if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) engine.stop();
        else { engine.startRecording(); tabs.setCurrent (tabRecord); }
    };
    playButton.onClick = [this] { engine.startPlayback(); };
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
    fxButton.setTooltip ("Switch every effect on/off to hear the difference (key B)");
    fxButton.onClick = [this]
    {
        engine.setFxBypass (! fxButton.getToggleState());
        fxButton.setButtonText (fxButton.getToggleState() ? "FX ON" : "DRY");
    };
    overview.setCompact (true);
    nextText.setFont (Theme::font (15.0f, true));
    nextButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.1f));
    nextButton.onClick = [this] { if (nextAction) nextAction(); };
    for (auto* c : std::initializer_list<juce::Component*> { &fxButton, &overview, &nextText, &nextButton })
        addAndMakeVisible (c);

    // remember the audio devices, headphone delay and guide preference between sessions
    juce::PropertiesFile::Options opts;
    opts.applicationName = "SpasiX Studio";
    opts.filenameSuffix = ".settings";
    opts.folderName = "SpasiX Studio";
    opts.osxLibrarySubFolder = "Application Support";
    appProps.setStorageParameters (opts);
    Theme::setSettings (appProps.getUserSettings());
    if (auto xml = props().getXmlValue ("audioDevice")) engine.restoreDeviceState (xml.get());
    engine.setMeasuredLatencyMs ((float) props().getDoubleValue ("headphoneDelayMs", -1.0));
    engine.setMonitoring (false);   // never start by playing the mic back
    engine.loadMix();               // the song's chains, tracks and master settings

    guide = std::make_unique<GuideOverlay> (engine,
        [this] { return props().getBoolValue ("showGuide", true); },
        [this] (bool b) { props().setValue ("showGuide", b); props().saveIfNeeded(); });
    guide->onClose = [this] (bool toRecord) { if (toRecord) tabs.setCurrent (tabRecord); saveSettings(); };
    addChildComponent (*guide);

    guideButton.onClick = [this] { guide->open(); };
    addAndMakeVisible (guideButton);
    importTrack.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    importTrack.setTooltip ("Bring in a song, vocal, beat or video you already have - mix it, let the AI work on it, master it. No recording needed.");
    importTrack.onClick = [this] { chooseImport(); };
    song.onOpenBand = [this] { tabs.setCurrent (tabBand); };
    record.onImported = [this] (const juce::File& songFile)
    {
        if (songFile == juce::File()) return;   // separate tracks: stay on the timeline
        tabs.setCurrent (tabSong);
        song.showSong (songFile);
    };
    addAndMakeVisible (importTrack);

    engine.addChangeListener (this);
    engine.getDeviceManager().addChangeListener (this);
    setWantsKeyboardFocus (true);
    showPage (0);
    setSize (1440, 900);
    startTimerHz (30);

    if (props().getBoolValue ("showGuide", true))
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this)] { if (safe != nullptr) safe->guide->open(); });
}

juce::PropertiesFile& MainComponent::props() { return *appProps.getUserSettings(); }

void MainComponent::saveSettings()
{
    if (auto xml = engine.getDeviceManager().createStateXml()) props().setValue ("audioDevice", xml.get());
    props().setValue ("headphoneDelayMs", (double) engine.getMeasuredLatencyMs());
    props().saveIfNeeded();
}

MainComponent::~MainComponent()
{
    saveSettings();
    engine.saveMix();
    engine.removeChangeListener (this);
    engine.getDeviceManager().removeChangeListener (this);
}

void MainComponent::showPage (int i)
{
    for (int p = 0; p < (int) pages.size(); ++p) pages[(size_t) p]->setVisible (p == i);
    updateNextStep();
    repaint();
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
    if (k == juce::KeyPress::spaceKey)
    {
        engine.getState() == AudioEngine::State::Stopped ? engine.startPlayback() : engine.stop();
        return true;
    }
    if (k.getTextCharacter() == 'r' || k.getTextCharacter() == 'R') { recButton.triggerClick(); return true; }
    if (k.getTextCharacter() == 'b' || k.getTextCharacter() == 'B') { fxButton.triggerClick(); return true; }
    return false;
}

void MainComponent::timerCallback()
{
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

    // only the background strip in the header animates every frame - keeps CPU low
    repaint (header);
    if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn) repaint();

    if (++saveCounter >= 60)   // every 2 s
    {
        saveCounter = 0;
        if (engine.consumeMixDirty()) engine.saveMix();
    }
    if ((saveCounter % 8) == 0) updateNextStep();
    if (fxButton.getToggleState() == engine.isFxBypassed())
    {
        fxButton.setToggleState (! engine.isFxBypassed(), juce::dontSendNotification);
        fxButton.setButtonText (engine.isFxBypassed() ? "DRY" : "FX ON");
    }
}

void MainComponent::chooseImport()
{
    auto* w = new juce::AlertWindow ("Import a track",
        "What do you want to do with it? (Audio: WAV, MP3, FLAC, M4A...  Video: MP4, MOV, MKV...)\n\n"
        "A FINISHED SONG (or a video) - opens on the Song tab: compare original / improved / mastered, add reverb and presets, "
        "let the AI produce it (backing vocals + band), then master and export.\n\n"
        "SEPARATE TRACKS (vocal, guitar, beat as their own files) - load onto the Record timeline like a recording: "
        "AI Producer, AI Band, Mix and Master work on each track.",
        juce::MessageBoxIconType::QuestionIcon);
    w->addButton ("A finished song", 2);
    w->addButton ("Separate tracks", 1);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this] (int r)
    {
        if (r == 1) { tabs.setCurrent (tabRecord); record.importAudio(); }
        else if (r == 2) { tabs.setCurrent (tabSong); song.importSong(); }
    }), true);
}

void MainComponent::updateNextStep()
{
    const auto st = engine.getState();
    const int sel = engine.getSelectedTake();
    const auto& takes = engine.getTakes();
    juce::String text, button;
    nextAction = nullptr;

    if (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn)
        text = "Recording... sing / play now. Press Space or Stop when you're done.";
    else if (tabs.getCurrent() == tabSong)
        text = "Song tab: Play, compare ORIGINAL / IMPROVED / MASTERED, pick a preset or press AI produce, then Master & export.";
    else if (engine.getDeviceManager().getCurrentAudioDevice() == nullptr || engine.getInputDeviceName().isEmpty())
    {
        text = "Step 1 - Set up your gear: choose your mic / Scarlett and your headphones.";
        button = "Open guided setup";
        nextAction = [this] { guide->open(); };
    }
    else if (takes.isEmpty())
    {
        text = "Step 2 - Record your first take: press the big REC button (or R). Already have a song or track? Import it instead.";
        button = "Import a track";
        nextAction = [this] { chooseImport(); };
    }
    else if (sel >= 0)
    {
        const auto& tk = takes.getReference (sel);
        if (tk.trackFiles.isEmpty())
        {
            // a finished song (or a beat) on its own: nothing to analyse per track - straight to mastering
            text = tk.exported ? "Mastered! Export again after tweaking, or import / record something new."
                               : "Your imported song is on the Song tab - compare, improve, let the AI produce it, then master.";
            button = tk.exported ? "Open exports" : "Open the Song tab";
            if (tk.exported) nextAction = [this] { auto f = engine.getSongFolder().getChildFile ("Exports"); f.createDirectory(); f.startAsProcess(); };
            else nextAction = [this] { tabs.setCurrent (tabSong); };
            nextText.setText (text, juce::dontSendNotification);
            nextButton.setButtonText (button);
            nextButton.setVisible (true);
            return;
        }
        bool analysed = false;
        for (auto& r : tk.reports) analysed |= r.has_value();
        if (! analysed)
        {
            text = "Step 3 - Let the AI producer listen to Take " + juce::String (tk.number) + ".";
            button = "Analyse now";
            nextAction = [this] { tabs.setCurrent (tabProducer); coach.analyseNow(); };
        }
        else if (! tk.chainApplied)
        {
            text = "Step 4 - Make it sound finished: apply the AI chain or the best vocal preset for your voice.";
            button = "Open AI Producer";
            nextAction = [this] { tabs.setCurrent (tabProducer); };
        }
        else if (! tk.bandDone)
        {
            text = "Step 5 (optional) - Add AI backing vocals and a band that follows your chords.";
            button = "Open AI Band";
            nextAction = [this] { tabs.setCurrent (tabBand); };
        }
        else if (! tk.exported)
        {
            text = "Step 6 - Master & export: loud, clean and ready for Spotify, YouTube or Instagram.";
            button = "Go to Master";
            nextAction = [this] { tabs.setCurrent (tabMaster); };
        }
        else
        {
            text = "Done! Take " + juce::String (tk.number) + " is mastered. Tweak the Mix and export again, or record another take.";
            button = "Open exports";
            nextAction = [this] { auto f = engine.getSongFolder().getChildFile ("Exports"); f.createDirectory(); f.startAsProcess(); };
        }
    }
    else
    {
        text = "Pick a take in the Record tab (or record a new one).";
        button = "Go to Record";
        nextAction = [this] { tabs.setCurrent (tabRecord); };
    }

    nextText.setText (text, juce::dontSendNotification);
    nextText.setColour (juce::Label::textColourId, st == AudioEngine::State::Recording ? Theme::red : Theme::text);
    nextButton.setButtonText (button);
    nextButton.setVisible (button.isNotEmpty());
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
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
    g.drawText ("STUDIO", logo, juce::Justification::centredLeft);

    // live "on air" dot when recording
    if (engine.getState() == AudioEngine::State::Recording)
    {
        const float a = 0.55f + 0.45f * std::sin (t * 6.0f);
        auto dot = juce::Rectangle<float> (12, 12).withCentre ({ header.toFloat().getRight() - 30.0f, header.toFloat().getCentreY() });
        Theme::drawGlow (g, dot, Theme::red, 8.0f, a);
        g.setColour (Theme::red.withAlpha (a));
        g.fillEllipse (dot);
    }

    // next-step bar
    g.setColour (Theme::panelHi.withAlpha (0.85f));
    g.fillRoundedRectangle (nextBar.toFloat(), 8.0f);
    g.setColour (Theme::violet);
    g.fillRoundedRectangle (nextBar.toFloat().removeFromLeft (4.0f), 2.0f);

    // transport bar
    auto tr = transport.toFloat();
    g.setColour (Theme::bg1.withAlpha (0.95f));
    g.fillRect (tr);
    g.setColour (Theme::line);
    g.drawHorizontalLine (transport.getY(), 0, (float) getWidth());
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    header = r.removeFromTop (64);
    transport = r.removeFromBottom (56);
    auto tabArea = r.removeFromTop (54);
    tabs.setBounds (tabArea.withSizeKeepingCentre (juce::jmin (1225, tabArea.getWidth()), tabArea.getHeight()));
    nextBar = r.removeFromTop (44).reduced (16, 4);
    {
        auto nb = nextBar;
        nextButton.setBounds (nb.removeFromRight (190));
        nb.removeFromRight (12);
        nextText.setBounds (nb.withTrimmedLeft (12));
    }
    for (auto* p : pages) p->setBounds (r);
    if (guide != nullptr) guide->setBounds (getLocalBounds());

    auto h = header.reduced (20, 0);
    guideButton.setBounds (h.removeFromRight (150).withSizeKeepingCentre (150, 34).translated (-30, 0));
    importTrack.setBounds (guideButton.getBounds().translated (-162, 0));
    h.removeFromRight (162);
    deviceInfo.setBounds (h.removeFromRight (560).withTrimmedRight (40));

    auto t2 = transport.reduced (16, 10);
    recButton.setBounds (t2.removeFromLeft (80));
    t2.removeFromLeft (8);
    playButton.setBounds (t2.removeFromLeft (80));
    t2.removeFromLeft (8);
    stopButton.setBounds (t2.removeFromLeft (80));
    t2.removeFromLeft (8);
    fxButton.setBounds (t2.removeFromLeft (80));
    t2.removeFromLeft (16);
    auto meters = t2.removeFromRight (200);
    meterL.setBounds (meters.removeFromTop (meters.getHeight() / 2).reduced (0, 3));
    meterR.setBounds (meters.reduced (0, 3));
    t2.removeFromRight (12);
    transportInfo.setBounds (t2.removeFromLeft (340));
    overview.setBounds (t2);
}
