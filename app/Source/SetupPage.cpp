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

static void drawModeIcon (juce::Graphics& g, RecordingMode m, juce::Rectangle<float> r, juce::Colour c)
{
    g.setColour (c);
    auto mic = [&] (juce::Rectangle<float> a)
    {
        // capsule, yoke and stand
        auto capsule = a.removeFromTop (a.getHeight() * 0.62f).withSizeKeepingCentre (a.getWidth() * 0.38f, a.getHeight() * 0.62f);
        g.fillRoundedRectangle (capsule, capsule.getWidth() * 0.5f);
        g.setColour (Theme::bg0.withAlpha (0.5f));
        for (int i = 1; i < 4; ++i)
            g.drawHorizontalLine ((int) (capsule.getY() + capsule.getHeight() * (float) i / 4.0f), capsule.getX() + 3.0f, capsule.getRight() - 3.0f);
        g.setColour (c);
        juce::Path yoke;
        yoke.addCentredArc (capsule.getCentreX(), capsule.getCentreY(), capsule.getWidth() * 0.75f, capsule.getHeight() * 0.55f, 0,
                            juce::MathConstants<float>::pi * 0.5f, juce::MathConstants<float>::pi * 1.5f, true);
        g.strokePath (yoke, juce::PathStrokeType (2.5f));
        g.drawLine (a.getCentreX(), a.getY(), a.getCentreX(), a.getBottom() - 2.0f, 2.5f);
        g.drawLine (a.getCentreX() - a.getWidth() * 0.22f, a.getBottom() - 2.0f, a.getCentreX() + a.getWidth() * 0.22f, a.getBottom() - 2.0f, 2.5f);
    };
    auto guitar = [&] (juce::Rectangle<float> a)
    {
        juce::Path p;
        const float cx = a.getCentreX(), w = a.getWidth();
        p.addEllipse (cx - w * 0.30f, a.getBottom() - w * 0.62f, w * 0.60f, w * 0.60f);
        p.addEllipse (cx - w * 0.22f, a.getBottom() - w * 0.95f, w * 0.44f, w * 0.44f);
        g.fillPath (p);
        g.fillRect (cx - 2.5f, a.getY(), 5.0f, a.getHeight() * 0.62f);
        g.setColour (Theme::bg0);
        g.fillEllipse (cx - w * 0.08f, a.getBottom() - w * 0.45f, w * 0.16f, w * 0.16f);
        g.setColour (c);
    };
    switch (m)
    {
        case RecordingMode::SplitRig:
            mic (r.removeFromLeft (r.getWidth() * 0.5f).reduced (6.0f));
            guitar (r.reduced (6.0f));
            break;
        case RecordingMode::OneMic:
            mic (r.withSizeKeepingCentre (r.getWidth() * 0.6f, r.getHeight()).reduced (4.0f));
            break;
        case RecordingMode::QuickSketch:
        {
            auto ph = r.withSizeKeepingCentre (r.getHeight() * 0.52f, r.getHeight()).reduced (2.0f);
            g.drawRoundedRectangle (ph, 7.0f, 2.5f);
            g.fillEllipse (juce::Rectangle<float> (6, 6).withCentre ({ ph.getCentreX(), ph.getBottom() - 9.0f }));
            break;
        }
    }
}

void ModeCard::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (10.0f);
    const auto accent = mode == RecordingMode::SplitRig ? Theme::violet : (mode == RecordingMode::OneMic ? Theme::gold : Theme::cyan);

    if (glow > 0.01f) Theme::drawGlow (g, r, accent, 12.0f + 3.0f * std::sin (phase), glow);
    Theme::drawPanel (g, r);
    if (selected)
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 2.0f);
    }

    auto inner = r.reduced (20.0f, 16.0f);
    drawModeIcon (g, mode, inner.removeFromTop (70.0f).withSizeKeepingCentre (110.0f, 70.0f), selected ? accent : Theme::textDim);
    inner.removeFromTop (12);
    g.setColour (selected ? accent : Theme::text);
    g.setFont (Theme::display (19.0f));
    g.drawText (toString (mode), inner.removeFromTop (26), juce::Justification::centred);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.5f));
    g.drawFittedText (describe (mode), inner.toNearestInt(), juce::Justification::centredTop, 5, 0.9f);
}

// ======================================================================= setup page

SetupPage::SetupPage (AudioEngine& e) : engine (e)
{
    for (auto m : { RecordingMode::SplitRig, RecordingMode::OneMic, RecordingMode::QuickSketch })
    {
        auto* c = cards.add (new ModeCard (m));
        c->onClick = [this, m] { selectMode (m); };
        addAndMakeVisible (c);
    }

    autoButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    autoButton.onClick = [this]
    {
        deviceStatus.setText (engine.autoSetup(), juce::dontSendNotification);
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
    deviceStatus.setFont (Theme::font (13.5f));
    deviceStatus.setColour (juce::Label::textColourId, Theme::textDim);
    deviceStatus.setText (engine.getDeviceSummary(), juce::dontSendNotification);

    bleedToggle.onClick = [this] { applyRouting(); };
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

    for (auto* c : std::initializer_list<juce::Component*> { &autoButton, &advancedButton, &deviceStatus, &bleedToggle, &soundCheckButton, &checkResults, &tips })
        addAndMakeVisible (c);

    engine.addChangeListener (this);
    engine.getDeviceManager().addChangeListener (this);
    selectMode (engine.getSession().mode);
}

SetupPage::~SetupPage()
{
    engine.removeChangeListener (this);
    engine.getDeviceManager().removeChangeListener (this);
}

void SetupPage::selectMode (RecordingMode m)
{
    for (auto* c : cards) c->setSelected (c->mode == m);
    if (engine.getSession().mode != m || engine.getSession().tracks.empty())
        engine.setSession (SessionSetup::defaultsFor (m));
    bleedToggle.setToggleState (engine.getSession().bleedCancel, juce::dontSendNotification);
    bleedToggle.setVisible (m == RecordingMode::SplitRig);
    tips.setText (tipsFor (m), false);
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

        for (int i = 0; i < inputs.size(); ++i) row->input.addItem (juce::String (i + 1) + ": " + inputs[i], i + 1);
        row->input.setSelectedId (tr.inputChannel + 1, juce::dontSendNotification);

        std::vector<SourceType> options;
        switch (s.mode)
        {
            case RecordingMode::SplitRig:
                if (tr.isBleedReference) options = { SourceType::AcousticGuitarDI, SourceType::ElectricGuitarDI, SourceType::AcousticGuitarMic, SourceType::Generic };
                else                     options = { SourceType::Vocal };
                break;
            case RecordingMode::OneMic:      options = { SourceType::OneMicCombined, SourceType::Vocal, SourceType::AcousticGuitarMic }; break;
            case RecordingMode::QuickSketch: options = { SourceType::PhoneOrLaptopMic, SourceType::OneMicCombined }; break;
        }
        for (auto o : options) row->source.addItem (toString (o), (int) o + 1);
        row->source.setSelectedId ((int) tr.source + 1, juce::dontSendNotification);

        row->input.onChange = [this] { applyRouting(); };
        row->source.onChange = [this] { applyRouting(); };
        row->meter = std::make_unique<LevelMeter> ([this, t] { return engine.getInputPeak (t); }, false);

        addAndMakeVisible (row->name);
        addAndMakeVisible (row->input);
        addAndMakeVisible (row->source);
        addAndMakeVisible (*row->meter);
    }
    resized();
}

void SetupPage::applyRouting()
{
    auto s = engine.getSession();
    for (int t = 0; t < rows.size() && t < (int) s.tracks.size(); ++t)
    {
        s.tracks[(size_t) t].inputChannel = juce::jmax (0, rows[t]->input.getSelectedId() - 1);
        if (rows[t]->source.getSelectedId() > 0)
            s.tracks[(size_t) t].source = (SourceType) (rows[t]->source.getSelectedId() - 1);
    }
    s.bleedCancel = bleedToggle.getToggleState();
    engine.setSession (s);
}

void SetupPage::changeListenerCallback (juce::ChangeBroadcaster* src)
{
    if (src == &engine.getDeviceManager())
    {
        deviceStatus.setText (engine.getDeviceSummary(), juce::dontSendNotification);
        rebuildRows();
        return;
    }
    if (engine.hasSoundCheckResults() && engine.getState() == AudioEngine::State::Stopped)
        showSoundCheckResults();
}

void SetupPage::showSoundCheckResults()
{
    const auto results = engine.getSoundCheckResults();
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
        if (! any)
        {
            if (r.peakDb < -60.0f) text << "   - No signal. Check the cable, the input number above, and the gain knob.\n";
            else                   text << "   - Levels look great. You're ready to record.\n";
        }
        text << "\n";
    }
    checkResults.setText (text, false);
}

juce::String SetupPage::tipsFor (RecordingMode m) const
{
    switch (m)
    {
        case RecordingMode::SplitRig:
            return "SCARLETT 4i4 HOOK-UP\n"
                   "1.  Vocal mic (SM7B / SM58) -> Input 1 with an XLR cable.  48V phantom power OFF for dynamic mics.\n"
                   "2.  Guitar -> Input 2 with a jack cable, press the INST button.\n"
                   "3.  Wear headphones - speakers leak into the mic.\n"
                   "4.  Point the BACK of the vocal mic towards the guitar: cardioid mics reject sound from behind.\n"
                   "5.  Press Sound Check, play and sing your loudest part. Halos green, a flicker of amber, never red.\n\n"
                   "SpasiX records both inputs dry and untouched. All effects stay editable after recording.";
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
    }
    return {};
}

void SetupPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, devicePanel.toFloat(), "Audio interface", Theme::violet);
    Theme::drawPanel (g, routingPanel.toFloat(), "Inputs & sound check", Theme::gold);
    Theme::drawPanel (g, tipsPanel.toFloat(), "How to connect", Theme::cyan);
}

void SetupPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto cardsRow = r.removeFromTop (juce::jmin (250, r.getHeight() / 3));
    const int cw = cardsRow.getWidth() / 3;
    for (auto* c : cards) c->setBounds (cardsRow.removeFromLeft (cw));
    r.removeFromTop (12);

    auto left = r.removeFromLeft (r.getWidth() * 3 / 5);
    devicePanel = left.removeFromTop (130).reduced (10, 0);
    left.removeFromTop (12);
    routingPanel = left.reduced (10, 0);
    tipsPanel = r.reduced (10, 0);

    {
        auto d = devicePanel.reduced (20, 14);
        d.removeFromTop (30);
        auto buttons = d.removeFromTop (38);
        autoButton.setBounds (buttons.removeFromLeft (280));
        buttons.removeFromLeft (10);
        advancedButton.setBounds (buttons.removeFromLeft (220));
        d.removeFromTop (8);
        deviceStatus.setBounds (d.removeFromTop (24));
    }
    {
        auto p = routingPanel.reduced (20, 14);
        p.removeFromTop (34);
        for (auto* row : rows)
        {
            auto line = p.removeFromTop (34);
            row->name.setBounds (line.removeFromLeft (120));
            row->input.setBounds (line.removeFromLeft (200).reduced (4, 2));
            row->source.setBounds (line.removeFromLeft (230).reduced (4, 2));
            row->meter->setBounds (line.reduced (8, 11));
            p.removeFromTop (8);
        }
        if (bleedToggle.isVisible()) bleedToggle.setBounds (p.removeFromTop (28));
        p.removeFromTop (8);
        soundCheckButton.setBounds (p.removeFromTop (36).removeFromLeft (200));
        p.removeFromTop (8);
        checkResults.setBounds (p);
    }
    tips.setBounds (tipsPanel.reduced (20, 14).withTrimmedTop (34));
}
