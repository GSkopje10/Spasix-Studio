#include "Pages.h"

#include "spasix/Arranger.h"
#include "spasix/Music.h"

using namespace spasix;

BandPage::BandPage (AudioEngine& e) : engine (e)
{
    for (int i = 0; i <= (int) SoundStyle::LoFi; ++i) style.addItem (toString ((SoundStyle) i), i + 1);
    style.setSelectedId (1, juce::dontSendNotification);
    energy.setSliderStyle (juce::Slider::LinearHorizontal);
    energy.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    energy.setRange (0.0, 1.0, 0.01);
    energy.setValue (0.6, juce::dontSendNotification);
    energyLabel.setFont (Theme::font (12.0f, true));
    energyLabel.setColour (juce::Label::textColourId, Theme::textDim);
    status.setFont (Theme::font (14.0f, true));
    status.setJustificationType (juce::Justification::centredLeft);

    for (auto* t : { &doubles, &harmonyUp, &choruses, &drums, &bass, &keys, &pad }) t->setToggleState (true, juce::dontSendNotification);

    analyseButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    vocalsButton.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.4f));
    bandButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));

    analyseButton.onClick = [this] { analyse(); };
    halfButton.onClick = [this] { if (song.bpm > 0) { song.bpm /= 2; repaint(); } };
    doubleButton.onClick = [this] { if (song.bpm > 0) { song.bpm *= 2; repaint(); } };
    vocalsButton.onClick = [this] { createVocals(); };
    bandButton.onClick = [this] { createBand(); };
    variationButton.onClick = [this] { ++variation; createBand(); };
    skipButton.onClick = [this]
    {
        const int t = engine.getSelectedTake();
        if (t >= 0) engine.markTake (t, engine.getTakes()[t].chainApplied, true, engine.getTakes()[t].exported);
        status.setText ("OK - no AI parts. Next: Mix and Master.", juce::dontSendNotification);
    };
    playButton.onClick = [this] { engine.startPlayback(); };
    stopButton.onClick = [this] { engine.stop(); };

    for (auto* c : std::initializer_list<juce::Component*> { &analyseButton, &halfButton, &doubleButton, &vocalsButton, &bandButton, &variationButton,
                                                             &skipButton, &playButton, &stopButton, &doubles, &harmonyUp, &harmonyDown, &octave,
                                                             &choruses, &drums, &bass, &keys, &pad, &style, &energy, &energyLabel, &status })
        addAndMakeVisible (c);
    engine.addChangeListener (this);
    startTimerHz (20);
}

BandPage::~BandPage() { engine.removeChangeListener (this); }

void BandPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (engine.getSelectedTake() != analysedTake) { song = SongAnalysis(); analysedTake = -2; repaint(); }
}

void BandPage::timerCallback()
{
    if (busy) { spin += 0.15f; repaint (status.getBounds().expanded (40, 4)); }
    const bool haveTake = engine.getSelectedTake() >= 0;
    for (auto* b : { &analyseButton, &vocalsButton, &bandButton, &variationButton, &skipButton }) b->setEnabled (haveTake && ! busy);
}

void BandPage::setBusy (const juce::String& what)
{
    busy = what.isNotEmpty();
    busyText = what;
    status.setText (what, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, Theme::cyan);
}

std::vector<std::vector<float>> BandPage::readTracks (const Take& t, double& fs, int& n) const
{
    std::vector<std::vector<float>> out;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    n = 0;
    for (auto& f : t.trackFiles)
    {
        std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (f) };
        if (r == nullptr) { out.emplace_back(); continue; }
        juce::AudioBuffer<float> b (1, (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, false);
        fs = r->sampleRate;
        n = juce::jmax (n, b.getNumSamples());
        out.emplace_back (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
    }
    for (auto& v : out) v.resize ((size_t) n, 0.0f);
    return out;
}

void BandPage::analyse (std::function<void()> then)
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    setBusy ("Listening to your song: tempo, key and chords...");
    const auto take = engine.getTakes()[ti];
    const double knownBpm = take.bpm;
    juce::Component::SafePointer<BandPage> safe (this);
    juce::Thread::launch ([safe, take, knownBpm, ti, then, this]
    {
        double fs = 48000; int n = 0;
        const auto tracks = readTracks (take, fs, n);
        std::vector<const float*> ptrs;
        for (auto& v : tracks) if (! v.empty()) ptrs.push_back (v.data());
        auto result = analyseSong (ptrs, n, fs, knownBpm);
        juce::MessageManager::callAsync ([safe, result, ti, then]
        {
            if (safe == nullptr) return;
            safe->song = result;
            safe->analysedTake = ti;
            safe->setBusy ({});
            safe->status.setText ("Found: " + juce::String (result.bpm, 1) + " bpm, " + juce::String (result.keyName())
                                  + ". Check the chords below - then add vocals or a band.", juce::dontSendNotification);
            safe->status.setColour (juce::Label::textColourId, Theme::green);
            safe->repaint();
            if (then) then();
        });
    });
}

void BandPage::createVocals()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    if (analysedTake != ti) { analyse ([this] { createVocals(); }); return; }

    const auto take = engine.getTakes()[ti];
    int lead = -1;
    const auto& sess = engine.getSession();
    for (int i = 0; i < take.trackNames.size(); ++i)
    {
        const bool vocalByType = i < take.sources.size() ? (SourceType) take.sources[i] == SourceType::Vocal
                                                         : (i < (int) sess.tracks.size() && sess.tracks[(size_t) i].source == SourceType::Vocal);
        if (vocalByType || take.trackNames[i].containsIgnoreCase ("vocal")) { lead = i; break; }
    }
    if (lead < 0)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Backing vocals",
            "This take has no vocal track. Record (or import) a lead vocal first - the harmonies are built from your voice.");
        return;
    }

    auto go = [this, ti, take, lead]
    {
        BackingVocalOptions o;
        o.doubles = doubles.getToggleState(); o.harmonyAbove = harmonyUp.getToggleState();
        o.harmonyBelow = harmonyDown.getToggleState(); o.octaveBelow = octave.getToggleState();
        o.loudPartsOnly = choruses.getToggleState();
        const auto s = song;
        setBusy ("Singing your backing vocals... (this takes a moment)");
        juce::Component::SafePointer<BandPage> safe (this);
        juce::Thread::launch ([safe, ti, take, lead, o, s, this]
        {
            double fs = 48000; int n = 0;
            const auto tracks = readTracks (take, fs, n);
            const auto stems = makeBackingVocals (tracks[(size_t) lead].data(), n, fs, s, o);
            std::vector<StemAudio> out;
            for (auto& st : stems) out.push_back ({ juce::String (st.name), st.audio, {}, st.gainDb, st.pan, true });
            juce::MessageManager::callAsync ([safe, ti, out]
            {
                if (safe == nullptr) return;
                const auto err = safe->engine.addStems (ti, out, "vocals");
                safe->setBusy ({});
                safe->status.setText (err.isEmpty() ? juce::String ((int) out.size()) + " backing vocal parts added - press Play to hear them." : err,
                                      juce::dontSendNotification);
                safe->status.setColour (juce::Label::textColourId, err.isEmpty() ? Theme::green : Theme::red);
            });
        });
    };

    bool existing = false;
    for (auto& st : take.stems) existing |= st.group == "vocals";
    if (existing) Theme::confirm ("Replace backing vocals?", "This take already has AI backing vocals. Create new ones instead?", "Replace", go);
    else go();
}

void BandPage::createBand()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    if (analysedTake != ti) { analyse ([this] { createBand(); }); return; }

    auto go = [this, ti]
    {
        ArrangeOptions o;
        o.style = (SoundStyle) (style.getSelectedId() - 1);
        o.drums = drums.getToggleState(); o.bass = bass.getToggleState(); o.keys = keys.getToggleState(); o.pad = pad.getToggleState();
        o.energy = (float) energy.getValue();
        o.seed = variation;
        const auto s = song;
        const auto take = engine.getTakes()[ti];
        setBusy ("Your band is playing along... (this takes a moment)");
        juce::Component::SafePointer<BandPage> safe (this);
        juce::Thread::launch ([safe, ti, take, o, s, this]
        {
            double fs = 48000; int n = 0;
            readTracks (take, fs, n);
            const auto stems = arrangeSong (s, fs, n, o);
            std::vector<StemAudio> out;
            for (auto& st : stems) out.push_back ({ juce::String (st.name), st.left, st.right, st.gainDb, 0.0f, false });
            juce::MessageManager::callAsync ([safe, ti, out]
            {
                if (safe == nullptr) return;
                const auto err = safe->engine.addStems (ti, out, "band");
                safe->setBusy ({});
                safe->status.setText (err.isEmpty() ? "Band added: " + juce::String ((int) out.size()) + " instruments. Press Play - try New variation for another take."
                                                    : err, juce::dontSendNotification);
                safe->status.setColour (juce::Label::textColourId, err.isEmpty() ? Theme::green : Theme::red);
            });
        });
    };

    bool existing = false;
    for (auto& st : engine.getTakes()[ti].stems) existing |= st.group == "band";
    if (existing) Theme::confirm ("Replace the band?", "This take already has an AI band. Replace it with a new arrangement?", "Replace", go);
    else go();
}

void BandPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, songPanel.toFloat(), "1. Your song", Theme::violet);
    Theme::drawPanel (g, vocalPanel.toFloat(), "2. AI backing vocals", Theme::magenta);
    Theme::drawPanel (g, bandPanel.toFloat(), "3. AI band", Theme::gold);

    // song facts + chord chips
    auto r = songPanel.reduced (20, 14).withTrimmedTop (34 + 44 + 8).toFloat();
    if (song.bpm <= 0 || analysedTake != engine.getSelectedTake())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.0f));
        g.drawFittedText (engine.getSelectedTake() < 0 ? "Record or import a take first." :
                          "Press Analyse: SpasiX finds the tempo, key and chords of your take. The AI vocals and band follow them.",
                          r.toNearestInt(), juce::Justification::topLeft, 4);
        return;
    }
    auto facts = r.removeFromTop (60);
    auto fact = [&] (juce::Rectangle<float> a, const juce::String& label, const juce::String& value)
    {
        g.setColour (Theme::bg1); g.fillRoundedRectangle (a.reduced (3), 8.0f);
        g.setColour (Theme::textDim); g.setFont (Theme::font (11.0f, true));
        g.drawText (label, a.removeFromTop (a.getHeight() * 0.42f), juce::Justification::centredBottom);
        g.setColour (Theme::text); g.setFont (Theme::font (18.0f, true));
        g.drawText (value, a, juce::Justification::centred);
    };
    const float fw = facts.getWidth() / 3.0f;
    fact (facts.removeFromLeft (fw), "TEMPO", juce::String (song.bpm, 1) + " bpm");
    fact (facts.removeFromLeft (fw), "KEY", juce::String (song.keyName()));
    fact (facts, "BARS", juce::String ((int) song.chords.size()));
    r.removeFromTop (42);   // tempo buttons
    g.setColour (Theme::textDim); g.setFont (Theme::font (11.0f, true));
    g.drawText ("CHORDS (one per bar)", r.removeFromTop (18), juce::Justification::centredLeft);
    const float cw = 52.0f, ch = 30.0f;
    float x = r.getX(), y = r.getY();
    for (size_t i = 0; i < song.chords.size(); ++i)
    {
        if (x + cw > r.getRight()) { x = r.getX(); y += ch + 6; }
        if (y + ch > r.getBottom()) break;
        const float e = i < song.barEnergy.size() ? song.barEnergy[i] : 0.5f;
        auto chip = juce::Rectangle<float> (x, y, cw - 6, ch);
        g.setColour (Theme::violet.withAlpha (0.15f + 0.45f * e));
        g.fillRoundedRectangle (chip, 6.0f);
        g.setColour (Theme::text); g.setFont (Theme::font (13.0f, true));
        g.drawText (juce::String (song.chords[i].name()), chip, juce::Justification::centred);
        x += cw;
    }

    if (busy)
    {
        auto c = status.getBounds().toFloat().withWidth (24).translated (-30, 0).withSizeKeepingCentre (18, 18);
        juce::Path arc;
        arc.addCentredArc (c.getCentreX(), c.getCentreY(), 8, 8, spin, 0, juce::MathConstants<float>::pi * 1.4f, true);
        g.setColour (Theme::cyan);
        g.strokePath (arc, juce::PathStrokeType (2.5f));
    }
}

void BandPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto bottom = r.removeFromBottom (44);
    playButton.setBounds (bottom.removeFromLeft (100).reduced (0, 4));
    bottom.removeFromLeft (8);
    stopButton.setBounds (bottom.removeFromLeft (100).reduced (0, 4));
    bottom.removeFromLeft (40);
    skipButton.setBounds (bottom.removeFromRight (220).reduced (0, 4));
    status.setBounds (bottom);
    r.removeFromBottom (10);

    const int w = r.getWidth() / 3;
    songPanel = r.removeFromLeft (w).withTrimmedRight (6);
    vocalPanel = r.removeFromLeft (w).reduced (6, 0);
    bandPanel = r.withTrimmedLeft (6);

    {
        auto p = songPanel.reduced (20, 14).withTrimmedTop (34);
        analyseButton.setBounds (p.removeFromTop (40).removeFromLeft (200));
        p.removeFromTop (8 + 60 + 4);
        auto tb = p.removeFromTop (34);
        halfButton.setBounds (tb.removeFromLeft (110));
        tb.removeFromLeft (8);
        doubleButton.setBounds (tb.removeFromLeft (110));
    }
    {
        auto p = vocalPanel.reduced (20, 14).withTrimmedTop (34);
        for (auto* t : { &doubles, &harmonyUp, &harmonyDown, &octave, &choruses }) { t->setBounds (p.removeFromTop (30)); p.removeFromTop (4); }
        p.removeFromTop (12);
        vocalsButton.setBounds (p.removeFromTop (44).removeFromLeft (260));
    }
    {
        auto p = bandPanel.reduced (20, 14).withTrimmedTop (34);
        style.setBounds (p.removeFromTop (34).removeFromLeft (220));
        p.removeFromTop (10);
        auto row1 = p.removeFromTop (30);
        drums.setBounds (row1.removeFromLeft (row1.getWidth() / 2)); bass.setBounds (row1);
        auto row2 = p.removeFromTop (30);
        keys.setBounds (row2.removeFromLeft (row2.getWidth() / 2)); pad.setBounds (row2);
        p.removeFromTop (8);
        energyLabel.setBounds (p.removeFromTop (18));
        energy.setBounds (p.removeFromTop (28));
        p.removeFromTop (12);
        auto b = p.removeFromTop (44);
        bandButton.setBounds (b.removeFromLeft (190));
        b.removeFromLeft (8);
        variationButton.setBounds (b.removeFromLeft (150));
    }
}
