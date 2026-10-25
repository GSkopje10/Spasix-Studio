#include "Pages.h"

using namespace spasix;

// ======================================================================= loudness view

void LoudnessView::timerCallback()
{
    const float v = engine.getState() == AudioEngine::State::Playing ? engine.getMasterLufs() : -70.0f;
    shown += (v - shown) * 0.2f;
    trail.push_back (shown);
    if (trail.size() > 300) trail.erase (trail.begin());
    repaint();
}

void LoudnessView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (Theme::bg1);
    g.fillRoundedRectangle (r, 12.0f);

    auto big = r.removeFromTop (90).reduced (16, 10);
    g.setColour (Theme::text);
    g.setFont (Theme::display (44.0f));
    g.drawText (shown > -69.0f ? juce::String (shown, 1) : juce::String ("--.-"), big.removeFromLeft (180), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("LUFS (momentary)   target " + juce::String (juce::roundToInt (target)), big, juce::Justification::centredLeft);

    // history graph between -40 and -4 LUFS
    auto graph = r.reduced (16, 12);
    auto yFor = [&] (float l) { return graph.getBottom() - juce::jlimit (0.0f, 1.0f, (l + 40.0f) / 36.0f) * graph.getHeight(); };
    g.setColour (Theme::line);
    for (float l : { -36.0f, -24.0f, -12.0f, -6.0f })
    {
        g.drawHorizontalLine ((int) yFor (l), graph.getX(), graph.getRight());
        g.setFont (Theme::font (10.5f));
        g.drawText (juce::String ((int) l), (int) graph.getRight() - 30, (int) yFor (l) - 14, 30, 12, juce::Justification::right);
    }
    g.setColour (Theme::gold.withAlpha (0.9f));
    const float ty = yFor (target);
    for (float x = graph.getX(); x < graph.getRight(); x += 10.0f) g.drawLine (x, ty, x + 5.0f, ty, 1.5f);

    if (trail.size() > 1)
    {
        juce::Path p;
        const float dx = graph.getWidth() / 300.0f;
        float x = graph.getRight() - dx * (float) trail.size();
        p.startNewSubPath (x, yFor (trail.front()));
        for (float l : trail) { p.lineTo (x, yFor (l)); x += dx; }
        juce::Path fill (p);
        fill.lineTo (graph.getRight(), graph.getBottom());
        fill.lineTo (graph.getRight() - dx * (float) trail.size(), graph.getBottom());
        fill.closeSubPath();
        juce::ColourGradient grad (Theme::violet.withAlpha (0.45f), 0, graph.getY(), Theme::violet.withAlpha (0.0f), 0, graph.getBottom(), false);
        g.setGradientFill (grad);
        g.fillPath (fill);
        g.setColour (Theme::violet.brighter (0.3f));
        g.strokePath (p, juce::PathStrokeType (2.0f));
    }
}

// ======================================================================= master page

MasterPage::MasterPage (AudioEngine& e) : engine (e), meter (e)
{
    for (auto t : { MasterTarget::Spotify, MasterTarget::AppleMusic, MasterTarget::YouTube, MasterTarget::SocialMedia, MasterTarget::Loud })
        target.addItem (toString (t), (int) t + 1);
    target.setSelectedId ((int) MasterTarget::Spotify + 1, juce::dontSendNotification);
    target.onChange = [this] { push(); };

    for (auto* k : { &glue, &warmth, &bright, &lowEnd, &width })
    {
        k->onChange = [this] (double) { push(); };
        addAndMakeVisible (k);
    }
    preview.onClick = [this] { engine.setMasterPreview (preview.getToggleState()); };

    exportButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    exportButton.onClick = [this] { exportMaster(); };
    openFolder.onClick = [this]
    {
        auto f = engine.getSongFolder().getChildFile ("Exports");
        f.createDirectory();
        f.startAsProcess();
    };

    result.setFont (Theme::font (15.0f));
    result.setJustificationType (juce::Justification::topLeft);
    result.setText ("Pick a take in the Record tab, set the destination and press Master & Export.\n"
                    "SpasiX renders every track through its chain, masters to the platform's loudness and writes "
                    "24-bit WAV + FLAC files.", juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &target, &preview, &exportButton, &openFolder, &meter, &progressBar, &result })
        addAndMakeVisible (c);
    progressBar.setVisible (false);
    push();
}

void MasterPage::push()
{
    MasterSettings s = engine.getMasterSettings();
    s.target = (MasterTarget) juce::jmax (0, target.getSelectedId() - 1);
    s.glue = (float) glue.slider.getValue() / 100.0f;
    s.warmth = (float) warmth.slider.getValue() / 100.0f;
    s.brightness = (float) bright.slider.getValue() / 100.0f;
    s.lowEnd = (float) lowEnd.slider.getValue() / 100.0f;
    s.width = (float) width.slider.getValue() / 100.0f;
    engine.setMasterSettings (s);
    meter.setTarget (targetLufs (s.target));
}

void MasterPage::exportMaster()
{
    const int take = engine.getSelectedTake();
    if (busy) return;
    if (take < 0)
    {
        result.setText ("Select a take in the Record tab first.", juce::dontSendNotification);
        return;
    }
    if (engine.getState() != AudioEngine::State::Stopped) engine.stop();

    busy = true;
    exportButton.setEnabled (false);
    progress = 0;
    progressBar.setVisible (true);
    result.setText ("Mastering...", juce::dontSendNotification);

    juce::Component::SafePointer<MasterPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, take]
    {
        auto res = eng->masterAndExport (take, [safe] (float p)
        {
            juce::MessageManager::callAsync ([safe, p] { if (safe != nullptr) safe->progress = p; });
            return true;
        });
        juce::MessageManager::callAsync ([safe, res]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            safe->exportButton.setEnabled (true);
            safe->progressBar.setVisible (false);
            if (! res.ok) { safe->result.setText (res.message, juce::dontSendNotification); return; }
            juce::String t;
            t << "MASTER READY\n\n"
              << "Loudness:   " << juce::String (res.master.lufsBefore, 1) << " LUFS  ->  " << juce::String (res.master.lufsAfter, 1) << " LUFS\n"
              << "True peak:  " << juce::String (res.master.truePeakAfter, 2) << " dBTP\n"
              << "Loudness range:  " << juce::String (res.master.loudnessRangeLu, 1) << " LU\n\n"
              << res.wav.getFileName() << "\n" << res.flac.getFileName() << "\n\n" << res.message;
            safe->result.setText (t, juce::dontSendNotification);
        });
    });
}

void MasterPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, left.toFloat(), "Mastering chain", Theme::gold);
    Theme::drawPanel (g, right.toFloat(), "Loudness", Theme::violet);
}

void MasterPage::resized()
{
    auto r = getLocalBounds().reduced (16);
    left = r.removeFromLeft (r.getWidth() / 2).withTrimmedRight (6);
    right = r.withTrimmedLeft (6);

    auto l = left.reduced (20, 14);
    l.removeFromTop (34);
    target.setBounds (l.removeFromTop (36).removeFromLeft (360));
    l.removeFromTop (14);
    auto knobs = l.removeFromTop (130);
    const int kw = knobs.getWidth() / 5;
    for (auto* k : { &glue, &warmth, &bright, &lowEnd, &width }) k->setBounds (knobs.removeFromLeft (kw));
    l.removeFromTop (10);
    preview.setBounds (l.removeFromTop (30));
    l.removeFromTop (14);
    auto btns = l.removeFromTop (44);
    exportButton.setBounds (btns.removeFromLeft (300));
    btns.removeFromLeft (10);
    openFolder.setBounds (btns.removeFromLeft (200));
    l.removeFromTop (10);
    progressBar.setBounds (l.removeFromTop (8));

    auto rr = right.reduced (20, 14);
    rr.removeFromTop (34);
    meter.setBounds (rr.removeFromTop (juce::jmin (320, rr.getHeight() / 2)));
    rr.removeFromTop (14);
    result.setBounds (rr);
}
