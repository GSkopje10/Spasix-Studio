#include "Pages.h"

using namespace spasix;

namespace
{
    struct ReverbStyle { const char* name; float size, damp, pre; };
    const ReverbStyle reverbStyles[] = { { "Room", 0.40f, 0.55f, 10.0f }, { "Plate", 0.65f, 0.35f, 25.0f }, { "Hall", 0.88f, 0.45f, 45.0f } };

    float delayMsFor (int choice, double bpm)
    {
        const double b = bpm > 0 ? bpm : 90.0;
        switch (choice)
        {
            case 1:  return (float) (30000.0 / b);   // 1/8
            case 2:  return (float) (60000.0 / b);   // 1/4
            case 3:  return (float) (45000.0 / b);   // dotted 1/8
            default: return 110.0f;                  // slap
        }
    }
}

// ======================================================================= strip

StripPanel::StripPanel (AudioEngine& e, int t)
    : engine (e), track (t), outMeter ([&e, t] { return e.getTrackOutPeak (t); })
{
    const auto src = t < (int) engine.getSession().tracks.size() ? engine.getSession().tracks[(size_t) t].source : SourceType::Generic;

    juce::ignoreUnused (src);
    preset.setTextWhenNothingSelected ("Custom");
    reloadPresets();
    preset.onChange = [this]
    {
        if (loading) return;
        const int i = preset.getSelectedId() - 1;
        if (i < 0 || i >= (int) entries.size()) return;
        auto s = entries[(size_t) i].settings;
        s.inputGainDb = engine.getTrackSettings (track).inputGainDb;   // keep the gain staging for this take
        if (s.chainName.empty()) s.chainName = entries[(size_t) i].name.toStdString();
        engine.setTrackSettings (track, s);
        refreshFromEngine();
    };

    amp.addItem ("Amp: Off", 1); amp.addItem ("Amp: Clean", 2); amp.addItem ("Amp: Crunch", 3); amp.addItem ("Amp: Lead", 4);
    for (int i = 0; i < 3; ++i) reverbStyle.addItem (juce::String ("Reverb: ") + reverbStyles[i].name, i + 1);
    delayTime.addItem ("Delay: Slap", 4); delayTime.addItem ("Delay: 1/8", 1); delayTime.addItem ("Delay: 1/4", 2); delayTime.addItem ("Delay: dotted 1/8", 3);
    delayTime.setSelectedId (2, juce::dontSendNotification);

    for (auto* c : { &amp, &reverbStyle, &delayTime }) c->onChange = [this] { push(); };
    for (auto* b : { &gateToggle, &deEssToggle, &compToggle }) b->onClick = [this] { push(); };
    for (auto* k : { &input, &lowCut, &low, &mud, &presence, &air, &comp, &deEss, &warmth, &drive, &body, &delay, &reverb, &pan, &volume })
    {
        k->onChange = [this] (double) { push(); };
        addAndMakeVisible (k);
    }
    lowCut.slider.setSkewFactorFromMidPoint (100.0);

    aiButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    aiButton.onClick = [this]
    {
        const int ti = engine.getSelectedTake();
        if (ti >= 0 && track < (int) engine.getTakes()[ti].reports.size() && engine.getTakes()[ti].reports[(size_t) track].has_value())
        {
            const auto sug = suggestChain (*engine.getTakes()[ti].reports[(size_t) track], engine.getTrackSettings (track));
            engine.setTrackSettings (track, sug.settings);
            refreshFromEngine();
            juce::String msg;
            for (auto& c : sug.changes) msg << "- " << juce::String (c) << "\n";
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "AI Chain applied", msg);
        }
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "AI Chain",
                                                    "Open the AI Producer tab and analyse the take first - the chain is built from what it hears.");
    };

    const bool electric = src == SourceType::ElectricGuitarDI;
    const bool acousticDi = src == SourceType::AcousticGuitarDI;
    const bool vocalish = src == SourceType::Vocal || src == SourceType::OneMicCombined || src == SourceType::PhoneOrLaptopMic;
    amp.setVisible (electric);
    drive.setVisible (electric);
    body.setVisible (acousticDi);
    deEss.setVisible (vocalish);
    deEssToggle.setVisible (vocalish);

    for (auto* c : std::initializer_list<juce::Component*> { &preset, &amp, &reverbStyle, &delayTime, &gateToggle, &deEssToggle, &compToggle, &aiButton, &outMeter })
        addChildComponent (c);
    for (auto* c : std::initializer_list<juce::Component*> { &preset, &reverbStyle, &delayTime, &gateToggle, &compToggle, &aiButton, &outMeter })
        c->setVisible (true);

    refreshFromEngine();
    startTimerHz (30);
}

void StripPanel::reloadPresets()
{
    const auto src = track < (int) engine.getSession().tracks.size() ? engine.getSession().tracks[(size_t) track].source : SourceType::Generic;
    entries = PresetLibrary::forSource (src);
    const juce::ScopedValueSetter<bool> svs (loading, true);
    preset.clear (juce::dontSendNotification);
    juce::String group;
    for (int i = 0; i < (int) entries.size(); ++i)
    {
        if (entries[(size_t) i].group != group)
        {
            group = entries[(size_t) i].group;
            preset.addSectionHeading (group == "SpasiX" ? "SpasiX presets" : group == "Cubase" ? "Your Cubase chains" : "Creative effects");
        }
        preset.addItem (entries[(size_t) i].name, i + 1);
    }
}

void StripPanel::refreshFromEngine()
{
    const juce::ScopedValueSetter<bool> svs (loading, true);
    const auto s = engine.getTrackSettings (track);
    {
        int sel = 0;
        for (int i = 0; i < (int) entries.size(); ++i) if (entries[(size_t) i].name.toStdString() == s.chainName) sel = i + 1;
        if (sel > 0) preset.setSelectedId (sel, juce::dontSendNotification); else preset.setText ("Custom", juce::dontSendNotification);
        // an imported rack replaces the built-in EQ / dynamics: those knobs don't apply
        const bool rack = ! s.inserts.empty();
        for (auto* k : { &low, &mud, &presence, &air, &comp, &deEss, &warmth }) k->setEnabled (! rack);
        for (auto* b : { &deEssToggle, &compToggle }) b->setEnabled (! rack);
        rackInfo = rack ? "Chain: " + juce::String (s.chainName) + "  -  " + juce::String ((int) s.inserts.size()) + " effects in the rack" : juce::String();
    }
    input.setValueSilently (s.inputGainDb);
    lowCut.setValueSilently (s.hpfHz);
    low.setValueSilently (s.lowDb);
    mud.setValueSilently (s.mudDb);
    presence.setValueSilently (s.presenceDb);
    air.setValueSilently (s.airDb);
    comp.setValueSilently (juce::jlimit (0.0, 100.0, (-8.0 - s.comp.thresholdDb) / 22.0 * 100.0));
    deEss.setValueSilently (s.deEss.maxReductionDb);
    warmth.setValueSilently (s.warmth * 100.0);
    drive.setValueSilently (s.ampDrive * 100.0);
    body.setValueSilently (s.acousticBody * 100.0);
    delay.setValueSilently (s.delaySend * 100.0);
    reverb.setValueSilently (s.reverbSend * 100.0);
    pan.setValueSilently (s.pan * 100.0);
    volume.setValueSilently (s.faderDb);
    gateToggle.setToggleState (s.gateOn, juce::dontSendNotification);
    deEssToggle.setToggleState (s.deEssOn, juce::dontSendNotification);
    compToggle.setToggleState (s.compOn, juce::dontSendNotification);
    amp.setSelectedId ((int) s.amp + 1, juce::dontSendNotification);

    int best = 0;
    for (int i = 1; i < 3; ++i)
        if (std::abs (reverbStyles[i].size - s.reverb.roomSize) < std::abs (reverbStyles[best].size - s.reverb.roomSize)) best = i;
    reverbStyle.setSelectedId (best + 1, juce::dontSendNotification);
}

void StripPanel::push()
{
    if (loading) return;
    auto s = engine.getTrackSettings (track);
    s.inputGainDb = (float) input.slider.getValue();
    s.hpfOn = true;
    s.hpfHz = (float) lowCut.slider.getValue();
    s.lowDb = (float) low.slider.getValue();
    s.mudDb = (float) mud.slider.getValue();
    s.presenceDb = (float) presence.slider.getValue();
    s.airDb = (float) air.slider.getValue();

    s.compOn = compToggle.getToggleState();
    const float a = (float) comp.slider.getValue() / 100.0f;
    s.comp.thresholdDb = -8.0f - 22.0f * a;
    s.comp.ratio = 1.5f + 4.5f * a;
    s.comp.makeupDb = juce::jlimit (0.0f, 8.0f, (-12.0f - s.comp.thresholdDb) * (1.0f - 1.0f / s.comp.ratio) * 0.6f);

    s.deEssOn = deEssToggle.getToggleState();
    s.deEss.maxReductionDb = (float) deEss.slider.getValue();
    s.gateOn = gateToggle.getToggleState();
    s.warmth = (float) warmth.slider.getValue() / 100.0f;
    s.amp = (AmpModel) juce::jmax (0, amp.getSelectedId() - 1);
    s.ampDrive = (float) drive.slider.getValue() / 100.0f;
    s.acousticBody = (float) body.slider.getValue() / 100.0f;

    s.delaySend = (float) delay.slider.getValue() / 100.0f;
    s.delay.timeMs = delayMsFor (delayTime.getSelectedId(), engine.getSession().bpm);
    s.delay.pingPong = delayTime.getSelectedId() != 4;
    s.delay.feedback = delayTime.getSelectedId() == 4 ? 0.1f : 0.3f;

    s.reverbSend = (float) reverb.slider.getValue() / 100.0f;
    const auto& rs = reverbStyles[juce::jlimit (0, 2, reverbStyle.getSelectedId() - 1)];
    s.reverb.roomSize = rs.size; s.reverb.damping = rs.damp; s.reverb.preDelayMs = rs.pre;

    s.pan = (float) pan.slider.getValue() / 100.0f;
    s.faderDb = (float) volume.slider.getValue();
    engine.setTrackSettings (track, s);
}

void StripPanel::paint (juce::Graphics& g)
{
    const auto& sess = engine.getSession();
    const juce::String name = track < (int) sess.tracks.size() ? juce::String (sess.tracks[(size_t) track].name) : "Track";
    Theme::drawPanel (g, getLocalBounds().toFloat(), name, track == 0 ? Theme::violet : Theme::gold);
    if (rackInfo.isNotEmpty())
    {
        g.setColour (Theme::gold);
        g.setFont (Theme::font (12.5f, true));
        g.drawText (rackInfo, getLocalBounds().reduced (18, 14).withTrimmedTop (2).removeFromTop (26).withTrimmedLeft (200), juce::Justification::centredRight);
    }

    // gain reduction read-out beside the meter
    auto m = meterArea.toFloat();
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (11.0f, true));
    g.drawText ("OUT", m.removeFromTop (16), juce::Justification::centred);
    auto grBox = meterArea.toFloat().removeFromBottom (36);
    g.setColour (Theme::bg1);
    g.fillRoundedRectangle (grBox, 6.0f);
    g.setColour (Theme::gold);
    g.setFont (Theme::font (12.0f, true));
    g.drawText ("GR " + juce::String (engine.getTrackGr (track), 1), grBox, juce::Justification::centred);
}

void StripPanel::resized()
{
    auto r = getLocalBounds().reduced (18, 14);
    r.removeFromTop (30);
    meterArea = r.removeFromRight (60);
    outMeter.setBounds (meterArea.withTrimmedTop (18).withTrimmedBottom (44).withSizeKeepingCentre (14, meterArea.getHeight() - 62));
    r.removeFromRight (10);

    auto row1 = r.removeFromTop (34);
    preset.setBounds (row1.removeFromLeft (240).reduced (0, 2));
    row1.removeFromLeft (8);
    aiButton.setBounds (row1.removeFromLeft (120));
    row1.removeFromLeft (8);
    if (amp.isVisible()) { amp.setBounds (row1.removeFromLeft (150).reduced (0, 2)); row1.removeFromLeft (8); }
    reverbStyle.setBounds (row1.removeFromLeft (150).reduced (0, 2));
    row1.removeFromLeft (8);
    delayTime.setBounds (row1.removeFromLeft (170).reduced (0, 2));

    r.removeFromTop (8);
    auto row2 = r.removeFromTop (28);
    for (auto* b : { &compToggle, &gateToggle, &deEssToggle })
        if (b->isVisible()) b->setBounds (row2.removeFromLeft (120));

    r.removeFromTop (6);
    juce::Array<Knob*> knobs;
    for (auto* k : { &input, &lowCut, &low, &mud, &presence, &air, &comp, &deEss, &warmth, &drive, &body, &delay, &reverb, &pan, &volume })
        if (k->isVisible()) knobs.add (k);

    const int perRow = (knobs.size() + 1) / 2;
    const int kh = juce::jmin (120, r.getHeight() / 2);
    const int kw = r.getWidth() / juce::jmax (1, perRow);
    for (int i = 0; i < knobs.size(); ++i)
    {
        const int rowIdx = i / perRow, col = i % perRow;
        knobs[i]->setBounds (r.getX() + col * kw, r.getY() + rowIdx * kh, kw, kh);
    }
}

// ======================================================================= mix page

// ======================================================================= stem strip

StemStrip::StemStrip (AudioEngine& e, int i) : engine (e), index (i)
{
    const auto stems = engine.getStems();
    if (i < (int) stems.size())
    {
        volume.setValueSilently (stems[(size_t) i].gainDb);
        pan.setValueSilently (stems[(size_t) i].pan * 100.0);
        mute.setToggleState (stems[(size_t) i].mute, juce::dontSendNotification);
    }
    volume.onChange = [this] (double) { push(); };
    pan.onChange = [this] (double) { push(); };
    mute.onClick = [this] { push(); };
    addAndMakeVisible (volume); addAndMakeVisible (pan); addAndMakeVisible (mute);
}

void StemStrip::push()
{
    auto stems = engine.getStems();
    if (index >= (int) stems.size()) return;
    auto s = stems[(size_t) index];
    s.gainDb = (float) volume.slider.getValue();
    s.pan = (float) pan.slider.getValue() / 100.0f;
    s.mute = mute.getToggleState();
    engine.setStem (index, s);
}

void StemStrip::paint (juce::Graphics& g)
{
    const auto stems = engine.getStems();
    const auto name = index < (int) stems.size() ? stems[(size_t) index].name : juce::String ("Stem");
    const auto group = index < (int) stems.size() ? stems[(size_t) index].group : juce::String();
    Theme::drawPanel (g, getLocalBounds().toFloat(), name, group == "vocals" ? Theme::magenta : group == "band" ? Theme::gold : Theme::cyan);
}

void StemStrip::resized()
{
    auto r = getLocalBounds().reduced (12, 10);
    r.removeFromTop (30);
    mute.setBounds (r.removeFromBottom (26));
    volume.setBounds (r.removeFromLeft (r.getWidth() / 2));
    pan.setBounds (r);
}

// ======================================================================= mix page

MixPage::MixPage (AudioEngine& e) : engine (e)
{
    importPresets.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.3f));
    importPresets.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose Cubase track presets (.trackpreset)",
                                                       juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.trackpreset");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& fc)
        {
            const auto files = fc.getResults();
            if (files.isEmpty()) return;
            const auto msg = PresetLibrary::importFiles (files);
            for (auto* st : strips) { st->reloadPresets(); st->refreshFromEngine(); }
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Cubase presets",
                msg + "\n\nFind them in each vocal track's preset list, or let the AI Producer pick the best one for your voice.");
        });
    };
    presetInfo.setFont (Theme::font (13.0f));
    presetInfo.setColour (juce::Label::textColourId, Theme::textDim);
    addAndMakeVisible (importPresets);
    addAndMakeVisible (presetInfo);

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    engine.addChangeListener (this);
    rebuild();
}

MixPage::~MixPage() { engine.removeChangeListener (this); }

void MixPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // rebuild when the track layout or source types change
    int sig = (int) engine.getSession().mode * 100;
    for (auto& t : engine.getSession().tracks) sig = sig * 7 + (int) t.source;
    sig = sig * 31 + (int) engine.getStems().size() * 1000 + engine.getSelectedTake();
    if (sig != builtFor) rebuild();
    else for (auto* s : strips) s->refreshFromEngine();
}

void MixPage::rebuild()
{
    strips.clear();
    stemStrips.clear();
    int sig = (int) engine.getSession().mode * 100;
    for (auto& t : engine.getSession().tracks) sig = sig * 7 + (int) t.source;
    sig = sig * 31 + (int) engine.getStems().size() * 1000 + engine.getSelectedTake();
    builtFor = sig;
    for (int t = 0; t < (int) engine.getSession().tracks.size() && t < AudioEngine::maxTracks; ++t)
        content.addAndMakeVisible (strips.add (new StripPanel (engine, t)));
    const int ns = (int) engine.getStems().size();
    for (int i = 0; i < ns; ++i) content.addAndMakeVisible (stemStrips.add (new StemStrip (engine, i)));
    const int n = (int) PresetLibrary::imported().size();
    presetInfo.setText (n > 0 ? juce::String (n) + " imported Cubase chains available in the vocal preset lists."
                              : "Got Cubase vocal chains? Import your .trackpreset files - SpasiX recreates them.", juce::dontSendNotification);
    resized();
}

void MixPage::paint (juce::Graphics&) {}

void MixPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto top = r.removeFromTop (36);
    importPresets.setBounds (top.removeFromLeft (230).reduced (0, 2));
    top.removeFromLeft (12);
    presetInfo.setBounds (top);
    r.removeFromTop (8);
    viewport.setBounds (r);
    if (strips.isEmpty()) return;
    // two strips share the page; with more lines each keeps a comfortable height and the page scrolls
    const bool scroll = strips.size() > 2 || ! stemStrips.isEmpty();
    const int h = ! scroll ? (r.getHeight() - 12 * (strips.size() - 1)) / strips.size() : 330;
    const int w = r.getWidth() - (scroll ? viewport.getScrollBarThickness() + 4 : 0);
    const int stemH = stemStrips.isEmpty() ? 0 : 190 + 12;
    content.setSize (w, strips.size() * (h + 12) - 12 + stemH);
    int y = 0;
    for (auto* s : strips) { s->setBounds (0, y, w, h); y += h + 12; }
    if (! stemStrips.isEmpty())
    {
        const int sw = juce::jmin (220, (w - 8 * (stemStrips.size() - 1)) / stemStrips.size());
        int x = 0;
        for (auto* st : stemStrips) { st->setBounds (x, y, sw, 190); x += sw + 8; }
    }
}
