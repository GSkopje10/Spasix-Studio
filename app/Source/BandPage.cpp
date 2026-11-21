#include "Pages.h"

#include "spasix/Arranger.h"
#include "spasix/Music.h"

using namespace spasix;

// ======================================================================= section plan view

namespace
{
    const char* partNames[5] = { "Doubles", "Harmony high", "Harmony low", "Octave low", "Echoes" };

    bool& partRef (SectionVocals& v, int part)
    {
        switch (part)
        {
            case 0: return v.doubles;
            case 1: return v.harmonyHigh;
            case 2: return v.harmonyLow;
            case 3: return v.octaveLow;
            default: return v.echoes;
        }
    }

    juce::Colour sectionColour (SectionType t)
    {
        switch (t)
        {
            case SectionType::Intro:     return Theme::cyan.withAlpha (0.6f);
            case SectionType::Verse:     return Theme::violet;
            case SectionType::PreChorus: return Theme::magenta;
            case SectionType::Chorus:    return Theme::gold;
            case SectionType::Bridge:    return Theme::green;
            case SectionType::Outro:     return Theme::cyan.withAlpha (0.6f);
        }
        return Theme::violet;
    }

    void renumber (SongAnalysis& s)
    {
        int counts[6] = {};
        for (auto& sc : s.sections) sc.number = ++counts[(int) sc.type];
    }
}

juce::Rectangle<float> SectionPlanView::chip (int row, int part) const
{
    const float x0 = 150.0f, w = (getWidth() - x0) / 5.0f;
    return { x0 + part * w + 2, (float) (row * rowH + 26 + 4), w - 4, (float) rowH - 8 };
}

void SectionPlanView::paint (juce::Graphics& g)
{
    if (song == nullptr || plan == nullptr || song->sections.empty()) return;
    g.setFont (Theme::font (11.0f, true));
    g.setColour (Theme::textDim);
    g.drawText ("SECTION", 0, 0, 140, 22, juce::Justification::centredLeft);
    for (int p = 0; p < 5; ++p) g.drawText (juce::String (partNames[p]).toUpperCase(), chip (0, p).withY (0).withHeight (22).toNearestInt(), juce::Justification::centred);

    for (int r = 0; r < (int) song->sections.size() && r < (int) plan->sections.size(); ++r)
    {
        const auto& sc = song->sections[(size_t) r];
        auto row = juce::Rectangle<float> (0, (float) (r * rowH + 26), (float) getWidth(), (float) rowH);
        if (r % 2 == 0) { g.setColour (Theme::bg1.withAlpha (0.5f)); g.fillRoundedRectangle (row, 6.0f); }
        auto name = row.withWidth (140).reduced (4, 4);
        g.setColour (sectionColour (sc.type).withAlpha (0.25f));
        g.fillRoundedRectangle (name, 6.0f);
        g.setColour (sectionColour (sc.type));
        g.fillRoundedRectangle (name.withWidth (4), 2.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (13.0f, true));
        g.drawText (juce::String (sc.name()), name.withTrimmedLeft (10).withTrimmedRight (40), juce::Justification::centredLeft);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (10.0f));
        g.drawText ("bar " + juce::String (sc.firstBar + 1), name.withTrimmedRight (4), juce::Justification::centredRight);

        for (int p = 0; p < 5; ++p)
        {
            const bool on = partRef (plan->sections[(size_t) r], p);
            auto c = chip (r, p);
            g.setColour (on ? Theme::magenta.withAlpha (0.75f) : Theme::bg1);
            g.fillRoundedRectangle (c, 6.0f);
            g.setColour (on ? Theme::text : Theme::line);
            g.drawRoundedRectangle (c, 6.0f, 1.0f);
            g.setFont (Theme::font (12.0f, on));
            g.drawText (on ? "ON" : "-", c, juce::Justification::centred);
        }
    }
}

void SectionPlanView::mouseDown (const juce::MouseEvent& e)
{
    if (song == nullptr || plan == nullptr) return;
    const int r = (e.y - 26) / rowH;
    if (r < 0 || r >= (int) song->sections.size() || r >= (int) plan->sections.size()) return;
    if (e.x < 140)
    {
        // correct the section type: the AI can mistake a quiet chorus for a verse
        juce::PopupMenu m;
        m.addSectionHeader ("This part is a...");
        for (int t = 0; t <= (int) SectionType::Outro; ++t)
            m.addItem (t + 1, toString ((SectionType) t), true, song->sections[(size_t) r].type == (SectionType) t);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [this, r] (int res)
        {
            if (res <= 0 || song == nullptr) return;
            auto* s = const_cast<SongAnalysis*> (song);
            s->sections[(size_t) r].type = (SectionType) (res - 1);
            renumber (*s);
            if (onSectionsChanged) onSectionsChanged();
            repaint();
        });
        return;
    }
    for (int p = 0; p < 5; ++p)
        if (chip (r, p).contains (e.position))
        {
            auto& v = partRef (plan->sections[(size_t) r], p);
            v = ! v;
            if (onPlanChanged) onPlanChanged();
            repaint();
            return;
        }
}

// ======================================================================= band page

BandPage::BandPage (AudioEngine& e) : engine (e)
{
    for (int i = 0; i <= (int) ProductionStyle::Modern; ++i)
    {
        auto* b = styleButtons.add (new juce::TextButton (toString ((ProductionStyle) i)));
        b->setClickingTogglesState (false);
        b->onClick = [this, i] { selectStyle ((ProductionStyle) i); };
        addAndMakeVisible (b);
    }
    styleInfo.setFont (Theme::font (14.0f));
    styleInfo.setColour (juce::Label::textColourId, Theme::text);

    energy.setSliderStyle (juce::Slider::LinearHorizontal);
    energy.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    energy.setRange (0.0, 1.0, 0.01);
    energy.setValue (0.6, juce::dontSendNotification);
    energyLabel.setFont (Theme::font (12.0f, true));
    energyLabel.setColour (juce::Label::textColourId, Theme::textDim);
    status.setFont (Theme::font (14.0f, true));
    status.setJustificationType (juce::Justification::centredLeft);
    planHint.setFont (Theme::font (13.0f));
    planHint.setColour (juce::Label::textColourId, Theme::textDim);
    planHint.setJustificationType (juce::Justification::topLeft);

    for (auto* t : { &drums, &bass, &keys, &pad }) t->setToggleState (true, juce::dontSendNotification);

    analyseButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    vocalsButton.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.4f));
    bandButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));

    analyseButton.onClick = [this] { analyse(); };
    halfButton.onClick = [this] { if (song.bpm > 0) analyse (song.bpm / 2.0); };
    doubleButton.onClick = [this] { if (song.bpm > 0) analyse (song.bpm * 2.0); };
    tapButton.setTooltip ("Tap along with your song 4 times or more - SpasiX re-tracks the beat at your tempo.");
    tapButton.setTriggeredOnMouseDown (true);
    tapButton.onClick = [this]
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (! taps.empty() && now - taps.back() > 2.5) taps.clear();
        taps.push_back (now);
        if (taps.size() < 4) { status.setText ("Keep tapping... " + juce::String ((int) taps.size()), juce::dontSendNotification); return; }
        std::vector<double> d;
        for (size_t i = 1; i < taps.size(); ++i) d.push_back (taps[i] - taps[i - 1]);
        std::sort (d.begin(), d.end());
        const double bpm = 60.0 / d[d.size() / 2];
        status.setText ("Tapped " + juce::String (bpm, 1) + " bpm", juce::dontSendNotification);
        if (taps.size() >= 6) { taps.clear(); analyse (bpm); }
    };
    suggestButton.setTooltip ("Reset the plan to what the AI suggests for this song and style.");
    suggestButton.onClick = [this] { suggestPlan(); };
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
    planView.onSectionsChanged = [this] { suggestPlan(); repaint(); };
    planScroll.setViewedComponent (&planView, false);
    planScroll.setScrollBarsShown (true, false);

    for (auto* c : std::initializer_list<juce::Component*> { &styleInfo, &analyseButton, &halfButton, &doubleButton, &tapButton, &vocalsButton, &suggestButton,
                                                             &bandButton, &variationButton, &skipButton, &playButton, &stopButton, &planScroll, &planHint,
                                                             &drums, &bass, &keys, &pad, &energy, &energyLabel, &status })
        addAndMakeVisible (c);
    selectStyle (ProductionStyle::Pop);
    engine.addChangeListener (this);
    startTimerHz (20);
}

BandPage::~BandPage() { engine.removeChangeListener (this); }

void BandPage::selectStyle (ProductionStyle s)
{
    productionStyle = s;
    for (int i = 0; i < styleButtons.size(); ++i)
    {
        const bool on = i == (int) s;
        styleButtons[i]->setColour (juce::TextButton::buttonColourId, on ? Theme::goldDeep : Theme::bg1);
        styleButtons[i]->setColour (juce::TextButton::textColourOffId, on ? Theme::text : Theme::textDim);
    }
    styleInfo.setText (describe (s), juce::dontSendNotification);
    const auto names = instrumentNames (s);
    drums.setButtonText (juce::String (names[0]).fromFirstOccurrenceOf ("AI ", false, false));
    bass.setButtonText (juce::String (names[1]).fromFirstOccurrenceOf ("AI ", false, false));
    keys.setButtonText (juce::String (names[2]).fromFirstOccurrenceOf ("AI ", false, false));
    pad.setButtonText (juce::String (names[3]).fromFirstOccurrenceOf ("AI ", false, false));
    suggestPlan();
}

void BandPage::suggestPlan()
{
    plan = suggestBackingVocals (song, productionStyle);
    planView.set (&song, &plan);
    if (song.sections.empty())
        planHint.setText ("Analyse your song: SpasiX finds the verses and choruses and suggests where backing vocals go.", juce::dontSendNotification);
    else
    {
        juce::StringArray why;
        for (auto& r : plan.reasons) why.addIfNotAlreadyThere ("- " + juce::String (r));
        planHint.setText ("AI SUGGESTION (" + juce::String (toString (productionStyle)) + "): click a part to switch it on / off, click a section name to correct it.\n" + why.joinIntoString ("\n"),
                          juce::dontSendNotification);
    }
    repaint();
}

void BandPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (engine.getSelectedTake() != analysedTake && analysedTake != -1)
    {
        song = SongAnalysis();
        analysedTake = -1;
        suggestPlan();
    }
}

void BandPage::timerCallback()
{
    if (busy) { spin += 0.15f; repaint (status.getBounds().expanded (40, 4)); }
    const bool haveTake = engine.getSelectedTake() >= 0;
    const bool analysed = haveTake && analysedTake == engine.getSelectedTake() && song.bpm > 0;
    for (auto* b : { &analyseButton, &vocalsButton, &bandButton, &skipButton }) b->setEnabled (haveTake && ! busy);
    for (auto* b : { &halfButton, &doubleButton, &tapButton, &suggestButton, &variationButton }) b->setEnabled (analysed && ! busy);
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
    auto add = [&] (const juce::File& f)
    {
        std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (f) };
        if (r == nullptr) { out.emplace_back(); return; }
        juce::AudioBuffer<float> b ((int) juce::jmax (1u, r->numChannels), (int) r->lengthInSamples);
        r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
        if (b.getNumChannels() > 1) { b.addFrom (0, 0, b, 1, 0, b.getNumSamples()); b.applyGain (0, 0, b.getNumSamples(), 0.5f); }
        fs = r->sampleRate;
        n = juce::jmax (n, b.getNumSamples());
        out.emplace_back (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
    };
    for (auto& f : t.trackFiles) add (f);
    // a song imported as one stereo file: analyse that
    if (t.trackFiles.isEmpty()) for (auto& st : t.stems) if (st.group == "song" || st.group == "import") add (st.file);
    for (auto& v : out) v.resize ((size_t) n, 0.0f);
    return out;
}

int BandPage::leadTrack (const Take& take) const
{
    // a finished song: the lead vocal is taken out of the stereo mix
    if (take.trackFiles.isEmpty())
        for (auto& st : take.stems) if (st.group == "song" || st.group == "import") return songLead;
    const auto& sess = engine.getSession();
    for (int i = 0; i < take.trackNames.size(); ++i)
    {
        const auto src = i < take.sources.size() ? (SourceType) take.sources[i]
                                                 : (i < (int) sess.tracks.size() ? sess.tracks[(size_t) i].source : SourceType::Generic);
        if (src == SourceType::Vocal || src == SourceType::OneMicCombined || src == SourceType::PhoneOrLaptopMic
            || take.trackNames[i].containsIgnoreCase ("vocal")) return i;
    }
    return -1;
}

void BandPage::analyse (double tempoHint, std::function<void()> then)
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    setBusy (tempoHint > 0 ? "Following your song at " + juce::String (tempoHint, 1) + " bpm..." : juce::String ("Listening to your song: beat, key, chords and sections..."));
    const auto take = engine.getTakes()[ti];
    // the tempo is only known for sure when the take was recorded to the click
    const double knownBpm = tempoHint > 0 || ! take.clickUsed ? 0.0 : take.bpm;
    juce::Component::SafePointer<BandPage> safe (this);
    juce::Thread::launch ([safe, take, knownBpm, tempoHint, ti, then, this]
    {
        double fs = 48000; int n = 0;
        const auto tracks = readTracks (take, fs, n);
        std::vector<const float*> ptrs;
        for (auto& v : tracks) if (! v.empty()) ptrs.push_back (v.data());
        auto result = analyseSong (ptrs, n, fs, knownBpm, 4, tempoHint);
        juce::MessageManager::callAsync ([safe, result, ti, then]
        {
            if (safe == nullptr) return;
            safe->song = result;
            safe->analysedTake = ti;
            safe->setBusy ({});
            int choruses = 0;
            for (auto& sc : result.sections) choruses += sc.type == SectionType::Chorus ? 1 : 0;
            safe->status.setText ("Found " + juce::String (result.bpm, 1) + " bpm" + (result.tripletFeel ? " (12/8 feel)" : "") + ", " + juce::String (result.keyName())
                                  + ", " + juce::String ((int) result.sections.size()) + " sections, " + juce::String (choruses) + " chorus"
                                  + (choruses == 1 ? "" : "es") + ". Wrong tempo? Use x2, / 2 or Tap.", juce::dontSendNotification);
            safe->status.setColour (juce::Label::textColourId, Theme::green);
            safe->suggestPlan();
            safe->resized();
            if (then) then();
        });
    });
}

void BandPage::createVocals()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    if (analysedTake != ti) { analyse (0, [this] { createVocals(); }); return; }

    const auto take = engine.getTakes()[ti];
    const int lead = leadTrack (take);
    if (lead == -1)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Backing vocals",
            take.trackFiles.isEmpty() ? "This take is a finished song. Backing vocals are sung from a separate lead vocal track - import or record your vocal on its own."
                                      : "This take has no vocal track. Record (or import) a lead vocal first - the harmonies are built from your voice.");
        return;
    }
    bool anyPart = false;
    for (auto& v : plan.sections) anyPart |= v.any();
    if (! anyPart && ! song.sections.empty()) { status.setText ("The plan is empty - switch on a part, or press AI suggestion.", juce::dontSendNotification); return; }

    auto go = [this, ti, take, lead]
    {
        const auto s = song;
        const auto p = plan;
        setBusy ("Singing your backing vocals... (this takes a moment)");
        juce::Component::SafePointer<BandPage> safe (this);
        juce::Thread::launch ([safe, ti, take, lead, s, p, this]
        {
            double fs = 48000; int n = 0;
            std::vector<float> leadAudio;
            if (lead == songLead)
            {
                // pull the voice out of the finished song (it sits in the centre)
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                for (auto& st : take.stems)
                    if (st.group == "song" || st.group == "import")
                        if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (st.file) })
                        {
                            juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
                            r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
                            fs = r->sampleRate; n = b.getNumSamples();
                            leadAudio = extractCentre (b.getReadPointer (0), b.getReadPointer (r->numChannels > 1 ? 1 : 0), n, fs);
                            break;
                        }
            }
            else
            {
                auto tracks = readTracks (take, fs, n);
                leadAudio = std::move (tracks[(size_t) lead]);
            }
            const auto stems = makeBackingVocals (leadAudio.data(), n, fs, s, p);
            std::vector<StemAudio> out;
            for (auto& st : stems) out.push_back ({ juce::String (st.name), st.audio, {}, st.gainDb, st.pan, true });
            juce::MessageManager::callAsync ([safe, ti, out]
            {
                if (safe == nullptr) return;
                const auto err = safe->engine.addStems (ti, out, "vocals");
                safe->setBusy ({});
                safe->status.setText (err.isEmpty() ? juce::String ((int) out.size()) + " backing vocal parts added - press Play. Adjust them in the Mix tab." : err,
                                      juce::dontSendNotification);
                safe->status.setColour (juce::Label::textColourId, err.isEmpty() ? Theme::green : Theme::red);
            });
        });
    };

    const auto src = lead >= 0 && lead < take.sources.size() ? (SourceType) take.sources[lead] : SourceType::Vocal;
    auto checkExisting = [this, take, go]
    {
        bool existing = false;
        for (auto& st : take.stems) existing |= st.group == "vocals";
        if (existing) Theme::confirm ("Replace backing vocals?", "This take already has AI backing vocals. Create new ones instead?", "Replace", go);
        else go();
    };
    if (lead == songLead)
        Theme::confirm ("Backing vocals for a finished song",
                        "SpasiX takes your voice out of the song (it sits in the middle of the mix) and sings the backing parts from it.\n"
                        "Works best when the voice is clear and in the centre. For studio-clean harmonies, import the vocal as its own track.",
                        "Sing them", checkExisting);
    else if (src == SourceType::OneMicCombined || src == SourceType::PhoneOrLaptopMic)
        Theme::confirm ("One mic for voice and guitar",
                        "Your voice and guitar are on the same track, so the backing singers would copy the guitar too and sound smeared.\n"
                        "For clean harmonies record the vocal on its own (Vocals + Guitar mode, or vocals over a backing track).",
                        "Try anyway", checkExisting);
    else checkExisting();
}

void BandPage::createBand()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    if (analysedTake != ti) { analyse (0, [this] { createBand(); }); return; }

    auto go = [this, ti]
    {
        ArrangeOptions o;
        o.style = productionStyle;
        o.drums = drums.getToggleState(); o.bass = bass.getToggleState(); o.keys = keys.getToggleState(); o.pad = pad.getToggleState();
        o.energy = (float) energy.getValue();
        o.seed = variation;
        const auto s = song;
        const auto take = engine.getTakes()[ti];
        setBusy ("Your " + juce::String (toString (productionStyle)) + " band is playing along... (this takes a moment)");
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
                safe->status.setText (err.isEmpty() ? "Band added: " + juce::String ((int) out.size()) + " instruments following your timing. Press Play - New variation for another take."
                                                    : err, juce::dontSendNotification);
                safe->status.setColour (juce::Label::textColourId, err.isEmpty() ? Theme::green : Theme::red);
            });
        });
    };

    bool existing = false;
    const auto takeCopy = engine.getTakes()[ti];
    for (auto& st : takeCopy.stems) existing |= st.group == "band";
    if (existing) Theme::confirm ("Replace the band?", "This take already has an AI band. Replace it with a new arrangement?", "Replace", go);
    else go();
}

void BandPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, songPanel.toFloat(), "1. Your song", Theme::violet);
    Theme::drawPanel (g, vocalPanel.toFloat(), "2. AI backing vocals - where they sing", Theme::magenta);
    Theme::drawPanel (g, bandPanel.toFloat(), "3. AI band", Theme::gold);

    g.setColour (Theme::textDim);
    g.setFont (Theme::font (11.0f, true));
    g.drawText ("PRODUCTION STYLE", styleRow.removeFromTop (16), juce::Justification::centredLeft);

    auto r = songPanel.reduced (20, 14).withTrimmedTop (34 + 44 + 8).toFloat();
    if (song.bpm <= 0 || analysedTake != engine.getSelectedTake())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.0f));
        g.drawFittedText (engine.getSelectedTake() < 0 ? "Record or import a take first." :
                          "Press Analyse: SpasiX follows your timing beat by beat, finds the key, chords, verses and choruses. "
                          "The backing vocals and band follow them.",
                          r.toNearestInt(), juce::Justification::topLeft, 5);
    }
    else
    {
        auto facts = r.removeFromTop (60);
        auto fact = [&] (juce::Rectangle<float> a, const juce::String& label, const juce::String& value)
        {
            g.setColour (Theme::bg1); g.fillRoundedRectangle (a.reduced (3), 8.0f);
            g.setColour (Theme::textDim); g.setFont (Theme::font (11.0f, true));
            g.drawText (label, a.removeFromTop (a.getHeight() * 0.42f), juce::Justification::centredBottom);
            g.setColour (Theme::text); g.setFont (Theme::font (17.0f, true));
            g.drawText (value, a, juce::Justification::centred);
        };
        const float fw = facts.getWidth() / 3.0f;
        fact (facts.removeFromLeft (fw), "TEMPO", juce::String (song.bpm, 1));
        fact (facts.removeFromLeft (fw), "KEY", juce::String (song.keyName()));
        fact (facts, "FEEL", song.tripletFeel ? "12/8" : "4/4");
        r.removeFromTop (42);   // tempo buttons
        g.setColour (Theme::textDim); g.setFont (Theme::font (11.0f, true));
        g.drawText ("CHORDS BY SECTION", r.removeFromTop (18), juce::Justification::centredLeft);
        const float cw = 46.0f, ch = 26.0f;
        float x = r.getX(), y = r.getY();
        for (int i = 0; i < song.numBars(); ++i)
        {
            const Section* sc = song.sectionAt (i);
            if (sc != nullptr && sc->firstBar == i && i > 0) { x = r.getX(); y += ch + 10; }
            if (x + cw > r.getRight()) { x = r.getX(); y += ch + 4; }
            if (y + ch > r.getBottom()) break;
            auto chipR = juce::Rectangle<float> (x, y, cw - 4, ch);
            const auto col = sc != nullptr ? sectionColour (sc->type) : Theme::violet;
            g.setColour (col.withAlpha (0.25f));
            g.fillRoundedRectangle (chipR, 5.0f);
            if (sc != nullptr && sc->firstBar == i) { g.setColour (col); g.fillRoundedRectangle (chipR.withWidth (3), 1.5f); }
            g.setColour (Theme::text); g.setFont (Theme::font (12.0f, true));
            g.drawText (juce::String (song.chords[(size_t) i].name()), chipR, juce::Justification::centred);
            x += cw;
        }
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

    styleRow = r.removeFromTop (60);
    {
        auto sr = styleRow.withTrimmedTop (18);
        for (auto* b : styleButtons) { b->setBounds (sr.removeFromLeft (120).reduced (0, 2)); sr.removeFromLeft (8); }
        sr.removeFromLeft (10);
        styleInfo.setBounds (sr);
    }
    r.removeFromTop (8);

    const int w = r.getWidth();
    songPanel = r.removeFromLeft (w * 30 / 100).withTrimmedRight (6);
    bandPanel = r.removeFromRight (w * 24 / 100).withTrimmedLeft (6);
    vocalPanel = r.reduced (6, 0);

    {
        auto p = songPanel.reduced (20, 14).withTrimmedTop (34);
        analyseButton.setBounds (p.removeFromTop (40).removeFromLeft (180));
        p.removeFromTop (8 + 60 + 4);
        auto tb = p.removeFromTop (34);
        const int bw = (tb.getWidth() - 16) / 3;
        halfButton.setBounds (tb.removeFromLeft (bw));
        tb.removeFromLeft (8);
        doubleButton.setBounds (tb.removeFromLeft (bw));
        tb.removeFromLeft (8);
        tapButton.setBounds (tb);
    }
    {
        auto p = vocalPanel.reduced (20, 14).withTrimmedTop (34);
        auto b = p.removeFromBottom (44);
        vocalsButton.setBounds (b.removeFromLeft (240));
        b.removeFromLeft (8);
        suggestButton.setBounds (b.removeFromLeft (140));
        p.removeFromBottom (10);
        const int rows = juce::jmax (1, (int) song.sections.size());
        const int fullH = 26 + rows * SectionPlanView::rowH;
        const int tableH = juce::jmin (p.getHeight() * 6 / 10, fullH);
        planScroll.setBounds (p.removeFromTop (tableH));
        planView.setSize (planScroll.getWidth() - (fullH > tableH ? planScroll.getScrollBarThickness() : 0), fullH);
        p.removeFromTop (8);
        planHint.setBounds (p);
    }
    {
        auto p = bandPanel.reduced (20, 14).withTrimmedTop (34);
        for (auto* t : { &drums, &bass, &keys, &pad }) { t->setBounds (p.removeFromTop (30)); p.removeFromTop (2); }
        p.removeFromTop (8);
        energyLabel.setBounds (p.removeFromTop (18));
        energy.setBounds (p.removeFromTop (28));
        p.removeFromTop (12);
        bandButton.setBounds (p.removeFromTop (44));
        p.removeFromTop (8);
        variationButton.setBounds (p.removeFromTop (38));
    }
}
