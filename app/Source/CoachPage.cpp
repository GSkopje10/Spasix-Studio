#include "Pages.h"
#include "PresetLibrary.h"

using namespace spasix;

// ======================================================================= one track's report

TrackReportView::TrackReportView (AudioEngine& e, int tk, int tr) : engine (e), take (tk), track (tr)
{
    issuesText.setMultiLine (true);
    issuesText.setReadOnly (true);
    issuesText.setCaretVisible (false);
    issuesText.setScrollbarsShown (true);
    issuesText.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    issuesText.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (issuesText);

    applyButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    applyButton.onClick = [this]
    {
        if (auto* rep = report())
        {
            const auto sug = suggestChain (*rep, engine.getTrackSettings (track));
            apply (sug.settings, "AI CHAIN APPLIED", sug.changes);
        }
    };
    bestButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.25f));
    bestButton.onClick = [this] { findBestChain(); };
    beforeButton.onClick = [this] { engine.setFxBypass (true);  if (engine.getState() != AudioEngine::State::Playing) engine.startPlayback(); refreshButtons(); };
    afterButton.onClick  = [this] { engine.setFxBypass (false); if (engine.getState() != AudioEngine::State::Playing) engine.startPlayback(); refreshButtons(); };
    beforeButton.setClickingTogglesState (false);
    for (size_t i = 0; i < useButtons.size(); ++i)
    {
        useButtons[i].setButtonText ("Use #" + juce::String ((int) i + 1));
        useButtons[i].onClick = [this, i]
        {
            if (i >= matches.size()) return;
            const auto* rep = report();
            auto settings = matches[i].settings;
            std::vector<std::string> changes { "Chain: " + matches[i].name + " (" + std::to_string (matches[i].score) + "% match)" };
            if (rep != nullptr)
            {
                const auto sug = suggestChain (*rep, settings);
                if (settings.inserts.empty()) { settings = sug.settings; changes.insert (changes.end(), sug.changes.begin(), sug.changes.end()); }
                else
                {
                    // an imported chain keeps its own EQ / dynamics / space: only fix gain staging and missing air
                    settings.inputGainDb = sug.settings.inputGainDb;
                    settings.exciter = sug.settings.exciter;
                    changes.push_back ("Input gain set for your level; exciter " + std::to_string ((int) (settings.exciter * 100)) + "%.");
                }
            }
            apply (settings, "CHAIN APPLIED", changes);
        };
        addChildComponent (useButtons[i]);
    }

    const auto src = track < (int) engine.getSession().tracks.size() ? engine.getSession().tracks[(size_t) track].source : SourceType::Generic;
    bestButton.setVisible (PresetLibrary::acceptsImportedChains (src));
    for (auto* c : std::initializer_list<juce::Component*> { &applyButton, &beforeButton, &afterButton }) addAndMakeVisible (c);
    addChildComponent (bestButton);

    const auto& t = engine.getTakes().getReference (take);   // constructed only for valid takes
    if (track < t.trackFiles.size())
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (t.trackFiles[track]) })
        {
            wave.setSize (1, (int) r->lengthInSamples);
            r->read (&wave, 0, (int) r->lengthInSamples, 0, true, false);
        }
    }
    refreshButtons();
}

const TakeReport* TrackReportView::report() const
{
    if (take >= engine.getTakes().size()) return nullptr;
    const auto& t = engine.getTakes().getReference (take);
    if (track >= (int) t.reports.size() || ! t.reports[(size_t) track].has_value()) return nullptr;
    return &*t.reports[(size_t) track];
}

void TrackReportView::apply (const ChannelSettings& s, const juce::String& title, const std::vector<std::string>& changes)
{
    engine.setTrackSettings (track, s);
    appliedText = title + "\n";
    for (auto& c : changes) appliedText << "  - " << juce::String (c) << "\n";
    if (take < engine.getTakes().size())
    {
        const auto& t = engine.getTakes().getReference (take);
        engine.markTake (take, true, t.bandDone, t.exported);
    }
    refreshButtons();
    resized();
}

void TrackReportView::refreshButtons()
{
    const bool haveReport = report() != nullptr;
    const bool applied = take < engine.getTakes().size() && engine.getTakes().getReference (take).chainApplied && appliedText.isNotEmpty();
    applyButton.setEnabled (haveReport && ! applied);
    applyButton.setButtonText (applied ? "Applied - listen below" : "Apply AI Chain");
    bestButton.setEnabled (haveReport && ! ranking);
    bestButton.setButtonText (ranking ? "Listening through every chain..." : "Find the best chain for my voice");
    beforeButton.setToggleState (engine.isFxBypassed(), juce::dontSendNotification);
    afterButton.setToggleState (! engine.isFxBypassed(), juce::dontSendNotification);
    for (size_t i = 0; i < useButtons.size(); ++i) useButtons[i].setVisible (i < matches.size());
}

void TrackReportView::findBestChain()
{
    const auto* rep = report();
    if (rep == nullptr || ranking || wave.getNumSamples() == 0) return;
    ranking = true;
    refreshButtons();

    std::vector<ChainCandidate> cands;
    const auto src = track < (int) engine.getSession().tracks.size() ? engine.getSession().tracks[(size_t) track].source : SourceType::Vocal;
    for (auto& e : PresetLibrary::forSource (src)) cands.push_back ({ e.name.toStdString(), e.settings, e.isEffect });

    const auto audio = std::vector<float> (wave.getReadPointer (0), wave.getReadPointer (0) + wave.getNumSamples());
    const auto r = *rep;
    double fs = engine.getSampleRate();
    if (take < engine.getTakes().size() && track < engine.getTakes()[take].trackFiles.size())
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        if (std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (engine.getTakes()[take].trackFiles[track]) }) fs = rd->sampleRate;
    }
    juce::Component::SafePointer<TrackReportView> safe (this);
    juce::Thread::launch ([safe, audio, r, cands, fs]
    {
        auto ranked = rankChains (audio.data(), (int) audio.size(), fs, r, cands);
        juce::MessageManager::callAsync ([safe, ranked]
        {
            if (safe == nullptr) return;
            safe->ranking = false;
            safe->matches.assign (ranked.begin(), ranked.begin() + (long) std::min<size_t> (3, ranked.size()));
            juce::String t = "BEST CHAINS FOR YOUR VOICE\n";
            for (size_t i = 0; i < safe->matches.size(); ++i)
                t << "  #" << (int) (i + 1) << "  " << juce::String (safe->matches[i].name) << "   " << safe->matches[i].score << "% match   - "
                  << juce::String (safe->matches[i].why) << "\n";
            safe->appliedText = t;
            safe->refreshButtons();
            safe->resized();
        });
    });
}

void TrackReportView::resized()
{
    auto r = getLocalBounds().reduced (20, 16);
    r.removeFromTop (30 + 120 + 10 + 70 + 12 + 70 + 10);   // title, score row, metrics, waveform
    auto bottom = r.removeFromBottom (40);
    applyButton.setBounds (bottom.removeFromLeft (190).reduced (0, 2));
    bottom.removeFromLeft (8);
    if (bestButton.isVisible()) { bestButton.setBounds (bottom.removeFromLeft (270).reduced (0, 2)); bottom.removeFromLeft (8); }
    afterButton.setBounds (bottom.removeFromRight (110).reduced (0, 2));
    bottom.removeFromRight (6);
    beforeButton.setBounds (bottom.removeFromRight (110).reduced (0, 2));
    if (! matches.empty())
    {
        auto useRow = r.removeFromBottom (36);
        r.removeFromBottom (4);
        for (auto& u : useButtons) { u.setBounds (useRow.removeFromLeft (100).reduced (0, 2)); useRow.removeFromLeft (6); }
    }

    if (take >= engine.getTakes().size()) return;
    const auto& t = engine.getTakes().getReference (take);
    juce::String txt;
    if (track < (int) t.reports.size() && t.reports[(size_t) track].has_value())
    {
        const auto& rep = *t.reports[(size_t) track];
        AnalysisOptions o; o.bpm = t.bpm;
        if (rep.issues.empty()) txt << "No problems found.\n";
        for (const auto& is : rep.issues)
        {
            txt << (is.severity == Severity::Critical ? "[!!] " : is.severity == Severity::Major ? "[!]  " : is.severity == Severity::Minor ? "[-]  " : "[i]  ");
            txt << juce::String (is.title);
            if (is.endSec > is.startSec || is.startSec > 0) txt << "  @ " << juce::String (describeRange (is.startSec, is.endSec, o));
            txt << (is.fixableInMix ? "   (AI fixes in mix)" : "") << "\n";
            txt << "      " << juce::String (is.detail) << "\n";
            txt << "      -> " << juce::String (is.fix) << "\n\n";
        }
    }
    if (appliedText.isNotEmpty()) txt = appliedText + "\n" + txt;
    issuesText.setFont (Theme::font (14.0f));
    issuesText.setText (txt, false);
    issuesText.setBounds (r);
}

void TrackReportView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    if (take >= engine.getTakes().size()) return;
    const auto& t = engine.getTakes().getReference (take);
    const juce::String name = track < t.trackNames.size() ? t.trackNames[track] : "Track";
    Theme::drawPanel (g, r, name, track == 0 ? Theme::violet : Theme::gold);

    auto inner = r.reduced (20, 16);
    inner.removeFromTop (30);
    auto top = inner.removeFromTop (120);

    if (track >= (int) t.reports.size() || ! t.reports[(size_t) track].has_value())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (15.0f));
        g.drawText ("Not analysed yet - press \"Analyse selected take\".", top, juce::Justification::centredLeft);
        return;
    }
    const auto& rep = *t.reports[(size_t) track];

    // ---- score ring
    auto ring = top.removeFromLeft (120).reduced (6);
    const float shownScore = (float) rep.score * scoreAnim;
    const auto sc = rep.score >= 80 ? Theme::green : (rep.score >= 55 ? Theme::amber : Theme::red);
    {
        juce::Path bg, arc;
        const auto c = ring.getCentre();
        const float rad = ring.getWidth() * 0.5f - 6.0f;
        const float start = -juce::MathConstants<float>::pi * 0.75f, span = juce::MathConstants<float>::pi * 1.5f;
        bg.addCentredArc (c.x, c.y, rad, rad, 0, start, start + span, true);
        arc.addCentredArc (c.x, c.y, rad, rad, 0, start, start + span * shownScore / 100.0f, true);
        g.setColour (Theme::line);
        g.strokePath (bg, juce::PathStrokeType (9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        juce::ColourGradient grad (Theme::violet, ring.getX(), ring.getBottom(), sc, ring.getRight(), ring.getY(), false);
        g.setGradientFill (grad);
        g.strokePath (arc, juce::PathStrokeType (9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (Theme::text);
        g.setFont (Theme::display (32.0f));
        g.drawText (juce::String ((int) std::round (shownScore)), ring.withTrimmedBottom (10), juce::Justification::centred);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (11.0f, true));
        g.drawText ("SCORE", ring.withTrimmedTop (ring.getHeight() * 0.62f), juce::Justification::centredTop);
    }

    // ---- verdict + summary
    top.removeFromLeft (14);
    {
        const auto vc = rep.verdict == Verdict::Keep ? Theme::green : (rep.verdict == Verdict::PunchIn ? Theme::amber : Theme::red);
        auto vb = top.removeFromTop (34).withWidth (230);
        g.setColour (vc.withAlpha (0.18f)); g.fillRoundedRectangle (vb, 17.0f);
        g.setColour (vc); g.drawRoundedRectangle (vb, 17.0f, 1.4f);
        g.setFont (Theme::font (15.0f, true));
        g.drawText (juce::String (toString (rep.verdict)).toUpperCase(), vb, juce::Justification::centred);
        top.removeFromTop (8);
        g.setColour (Theme::text);
        g.setFont (Theme::font (15.0f));
        g.drawFittedText (juce::String (rep.summary), top.toNearestInt(), juce::Justification::topLeft, 4);
    }

    // ---- metrics row
    inner.removeFromTop (10);
    auto metrics = inner.removeFromTop (70);
    struct M { juce::String label, value; };
    std::vector<M> ms {
        { "PEAK", juce::String (rep.peakDb, 1) + " dB" },
        { "LOUDNESS", juce::String (rep.loudnessLufs, 1) + " LUFS" },
        { "NOISE", juce::String (juce::roundToInt (rep.noiseFloorDb)) + " dB" },
        { "DYNAMICS", juce::String (juce::roundToInt (rep.dynamicRangeDb)) + " dB" },
    };
    if (rep.source == SourceType::Vocal || rep.source == SourceType::PhoneOrLaptopMic)
    {
        ms.push_back ({ "PITCH", rep.pitchAccuracyCents > 0 ? juce::String (juce::roundToInt (rep.pitchAccuracyCents)) + " ct" : juce::String ("-") });
        ms.push_back ({ "S-FREQ", rep.sibilanceHz > 0 ? juce::String (rep.sibilanceHz / 1000.0f, 1) + " kHz" : juce::String ("-") });
    }
    const float mw = metrics.getWidth() / (float) ms.size();
    for (auto& m : ms)
    {
        auto cell = metrics.removeFromLeft (mw).reduced (4, 4);
        g.setColour (Theme::bg1); g.fillRoundedRectangle (cell, 8.0f);
        g.setColour (Theme::textDim); g.setFont (Theme::font (11.0f, true));
        g.drawText (m.label, cell.removeFromTop (cell.getHeight() * 0.45f), juce::Justification::centredBottom);
        g.setColour (Theme::text); g.setFont (Theme::font (16.0f, true));
        g.drawText (m.value, cell, juce::Justification::centred);
    }

    // ---- waveform with retake ranges (red) and issue markers
    inner.removeFromTop (12);
    auto waveArea = inner.removeFromTop (70);
    g.setColour (Theme::bg1);
    g.fillRoundedRectangle (waveArea, 8.0f);
    const double len = rep.durationSec;
    if (len > 0)
    {
        auto xFor = [&] (double sec) { return waveArea.getX() + (float) (sec / len) * waveArea.getWidth(); };
        for (const auto& rr : rep.retakeRanges)
        {
            const float x0 = xFor (rr.startSec), x1 = xFor (rr.endSec);
            g.setColour (Theme::red.withAlpha (0.22f));
            g.fillRect (x0, waveArea.getY(), juce::jmax (2.0f, x1 - x0), waveArea.getHeight());
        }
        drawWaveform (g, waveArea.reduced (4, 6), wave, track == 0 ? Theme::violet : Theme::gold);
        for (const auto& is : rep.issues)
        {
            if (! (is.endSec > is.startSec || is.startSec > 0)) continue;
            const float x = xFor (is.startSec);
            g.setColour (Theme::severityColour ((int) is.severity));
            juce::Path tri;
            tri.addTriangle (x - 5, waveArea.getY(), x + 5, waveArea.getY(), x, waveArea.getY() + 8);
            g.fillPath (tri);
            g.fillRect (x - 0.5f, waveArea.getY(), 1.0f, waveArea.getHeight());
        }
    }
}

// ======================================================================= coach page

CoachPage::CoachPage (AudioEngine& e) : engine (e)
{
    analyseButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    analyseButton.onClick = [this] { analyse(); };
    takeLabel.setFont (Theme::display (22.0f));
    hint.setFont (Theme::font (14.0f));
    hint.setColour (juce::Label::textColourId, Theme::textDim);
    hint.setText ("Your AI producer listens to every track of a take: level, noise, pops, sibilance, pitch, timing and tone. "
                  "It tells you what to redo, and what it will fix in the mix.", juce::dontSendNotification);
    addAndMakeVisible (analyseButton);
    addAndMakeVisible (takeLabel);
    addAndMakeVisible (hint);
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);
    engine.addChangeListener (this);
    startTimerHz (40);
    rebuildViews();
}

CoachPage::~CoachPage() { engine.removeChangeListener (this); }

void CoachPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (engine.getSelectedTake() != shownTake) rebuildViews();
}

void CoachPage::timerCallback()
{
    if (busy) { scan = std::fmod (scan + 0.012f, 1.0f); repaint(); }
    if (anim < 1.0f)
    {
        anim = juce::jmin (1.0f, anim + 0.025f);
        const float eased = 1.0f - std::pow (1.0f - anim, 3.0f);
        for (auto* v : views) v->setScoreAnimation (eased);
    }
}

void CoachPage::rebuildViews()
{
    views.clear();
    shownTake = engine.getSelectedTake();
    if (shownTake < 0)
    {
        takeLabel.setText ("No take selected", juce::dontSendNotification);
        analyseButton.setEnabled (false);
        resized();
        return;
    }
    const auto& t = engine.getTakes().getReference (shownTake);
    takeLabel.setText ("Take " + juce::String (t.number), juce::dontSendNotification);
    analyseButton.setEnabled (! busy);
    for (int tr = 0; tr < juce::jmin (AudioEngine::maxTracks, t.trackFiles.size()); ++tr)
        content.addAndMakeVisible (views.add (new TrackReportView (engine, shownTake, tr)));
    resized();
}

void CoachPage::analyse()
{
    const int takeIndex = engine.getSelectedTake();
    if (busy || takeIndex < 0) return;
    busy = true;
    analyseButton.setEnabled (false);
    analyseButton.setButtonText ("Listening...");

    const auto take = engine.getTakes()[takeIndex];
    const auto session = engine.getSession();
    juce::Component::SafePointer<CoachPage> safe (this);

    juce::Thread::launch ([safe, take, session, takeIndex]
    {
        std::vector<std::optional<TakeReport>> reports ((size_t) take.trackFiles.size());
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (int i = 0; i < take.trackFiles.size(); ++i)
        {
            std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (take.trackFiles[i]) };
            if (r == nullptr) continue;
            juce::AudioBuffer<float> b (1, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, false);

            // source type: from the session if the track lines up, else from the file name
            SourceType src = SourceType::Generic;
            if (i < (int) session.tracks.size() && juce::String (session.tracks[(size_t) i].name) == take.trackNames[i]) src = session.tracks[(size_t) i].source;
            else if (take.trackNames[i].containsIgnoreCase ("vocal")) src = SourceType::Vocal;
            else if (take.trackNames[i].containsIgnoreCase ("guitar")) src = SourceType::AcousticGuitarDI;
            else if (take.trackNames[i].containsIgnoreCase ("performance")) src = SourceType::OneMicCombined;
            else if (take.trackNames[i].containsIgnoreCase ("sketch")) src = SourceType::PhoneOrLaptopMic;

            AnalysisOptions o;
            o.bpm = take.bpm;
            o.beatsPerBar = session.beatsPerBar;
            reports[(size_t) i] = analyzeTake (b.getReadPointer (0), b.getNumSamples(), r->sampleRate, src, o);
        }

        juce::MessageManager::callAsync ([safe, reports = std::move (reports), takeIndex]() mutable
        {
            if (safe == nullptr) return;
            auto& takes = safe->engine.getTakes();
            if (takeIndex < takes.size()) takes.getReference (takeIndex).reports = std::move (reports);
            safe->busy = false;
            safe->analyseButton.setButtonText ("Analyse selected take");
            safe->anim = 0.0f;
            safe->shownTake = -2;
            safe->rebuildViews();
            safe->repaint();
            safe->engine.sendChangeMessage();
        });
    });
}

void CoachPage::paint (juce::Graphics& g)
{
    if (busy)
    {
        // animated "listening" scan line
        auto bar = getLocalBounds().reduced (16).removeFromTop (110).removeFromBottom (4).toFloat();
        g.setColour (Theme::line);
        g.fillRoundedRectangle (bar, 2.0f);
        const float w = bar.getWidth() * 0.25f;
        const float x = bar.getX() + (bar.getWidth() + w) * scan - w;
        juce::ColourGradient grad (Theme::violet.withAlpha (0.0f), x, 0, Theme::gold, x + w, 0, false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (bar.withX (x).withWidth (w).getIntersection (bar), 2.0f);
    }
    if (views.isEmpty())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (16.0f));
        g.drawText ("Record a take (or pick one in the Record tab), then come back here.", getLocalBounds().withTrimmedTop (130),
                    juce::Justification::centredTop);
    }
}

void CoachPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    auto top = r.removeFromTop (110);
    auto row = top.removeFromTop (44);
    takeLabel.setBounds (row.removeFromLeft (220));
    analyseButton.setBounds (row.removeFromLeft (240).reduced (0, 3));
    hint.setBounds (top.removeFromTop (50));
    r.removeFromTop (6);
    viewport.setBounds (r);
    if (views.isEmpty()) return;
    // two reports side by side per row; more tracks scroll
    const int cols = juce::jmin (2, views.size());
    const int rowsN = (views.size() + 1) / 2;
    const int h = rowsN == 1 ? r.getHeight() : juce::jmax (560, r.getHeight());
    const int cw = r.getWidth() - (rowsN > 1 ? viewport.getScrollBarThickness() + 4 : 0);
    const int w = (cw - 12 * (cols - 1)) / cols;
    content.setSize (cw, rowsN * (h + 12) - 12);
    for (int i = 0; i < views.size(); ++i)
        views[i]->setBounds ((i % 2) * (w + 12), (i / 2) * (h + 12), w, h);
}
