#include "Timeline.h"
#include "MixSummary.h"

namespace
{
    /** One colour per kind of instrument, everywhere: vocal purple, guitar gold, electric amber, other green. */
    juce::Colour roleColour (spasix::SourceType s)
    {
        using S = spasix::SourceType;
        switch (s)
        {
            case S::Vocal:              return Theme::violet;
            case S::AcousticGuitarDI:
            case S::AcousticGuitarMic:  return Theme::gold;
            case S::ElectricGuitarDI:   return Theme::amber;
            case S::ElectricGuitarMic:  return Theme::amber;
            case S::OneMicCombined:     return Theme::cyan;
            case S::PhoneOrLaptopMic:   return Theme::textDim;
            case S::BackingVocal:       return Theme::magenta;
            case S::Bass:               return Theme::green;
            case S::Drums:              return Theme::red;
            case S::Keys:               return Theme::cyan.withRotatedHue (0.08f);
            case S::Horns:              return Theme::gold.brighter (0.4f);
            case S::Generic:            return Theme::green.withRotatedHue (0.1f);
        }
    }

    juce::Colour stemColour (const Stem& s)
    {
        if (s.isVocal) return Theme::magenta;
        if (s.group == "karaoke") return Theme::cyan;
        if (s.name.containsIgnoreCase ("drum")) return Theme::red;
        if (s.name.containsIgnoreCase ("bass")) return Theme::green;
        if (s.name.containsIgnoreCase ("keys")) return Theme::cyan;
        if (s.name.containsIgnoreCase ("pad"))  return Theme::violet.brighter (0.3f);
        return Theme::gold;
    }

    juce::String clockText (double sec)
    {
        const int m = (int) (sec / 60.0);
        return juce::String (m) + ":" + juce::String ((int) sec % 60).paddedLeft ('0', 2);
    }
}

Timeline::Timeline (AudioEngine& e) : engine (e)
{
    zoomIn.onClick  = [this] { zoomBy (0.5, hasSelection() ? 0.5 * (selA + selB) : engine.getPositionSec()); };
    zoomOut.onClick = [this] { zoomBy (2.0, viewStart + visibleLen() * 0.5); };
    zoomFit.onClick = [this] { viewStart = 0; viewLen = 0; repaint(); };
    cutButton.onClick     = [this] { edit (TimelineEdit::Cut); };
    deleteButton.onClick  = [this] { deleteSelection(); };
    deleteButton.setTooltip ("Deletes the selected part of the track you selected it on (the Delete key does the same). "
                             "Selected on the time ruler: removed from every track. Undo brings it back.");
    setWantsKeyboardFocus (true);
    silenceButton.onClick = [this] { edit (TimelineEdit::Silence); };
    keepButton.onClick    = [this] { edit (TimelineEdit::KeepOnly); };
    fadeInButton.onClick  = [this] { edit (TimelineEdit::FadeIn); };
    fadeOutButton.onClick = [this] { edit (TimelineEdit::FadeOut); };
    duplicateButton.onClick = [this]
    {
        // a copy of the selected part of one track, right after it
        if (! hasSelection() || selTrack < 0) return;
        TimelineEdit e;
        e.type = TimelineEdit::Copy;
        e.start = juce::jmin (selA, selB); e.end = juce::jmax (selA, selB);
        e.track = selTrack; e.shift = e.end - e.start;
        engine.addEdit (e);
        selA = e.end; selB = e.end + e.shift;   // the new copy is selected: press Duplicate again for another
    };
    duplicateButton.setTooltip ("Copies the selected part of this track right after it (select on one lane first). Drag inside a selection to MOVE it.");
    undoButton.onClick = [this] { engine.undoEdit(); selA = selB = -1; };
    redoButton.onClick = [this] { engine.redoEdit(); selA = selB = -1; };
    cutButton.setTooltip ("Removes the selected part from every track - the song gets shorter. Your recording files stay untouched (Undo any time).");
    silenceButton.setTooltip ("Mutes the selected part on the track you selected it on (drag on the ruler to silence every track).");
    keepButton.setTooltip ("Keeps only the selected part - everything before and after goes.");
    fadeInButton.setTooltip ("Fades in over the selected part (silence before it).");
    fadeOutButton.setTooltip ("Fades out over the selected part (silence after it).");
    zoomIn.setTooltip ("Zoom in (Ctrl + mouse wheel). Scroll with the mouse wheel.");
    selInfo.setFont (Theme::font (12.5f, true));
    selInfo.setColour (juce::Label::textColourId, Theme::cyan);
    for (auto* b : { &zoomOut, &zoomIn, &zoomFit, &deleteButton, &cutButton, &silenceButton, &keepButton, &fadeInButton, &fadeOutButton, &duplicateButton, &undoButton, &redoButton })
        addChildComponent (b);
    addChildComponent (selInfo);
    startTimerHz (30);
}

void Timeline::setEditable (bool e)
{
    editable = e;
    for (auto* b : { &zoomOut, &zoomIn, &zoomFit, &deleteButton, &cutButton, &silenceButton, &keepButton, &fadeInButton, &fadeOutButton, &duplicateButton, &undoButton, &redoButton })
        b->setVisible (e);
    selInfo.setVisible (e);
    resized();
}

void Timeline::resized()
{
    if (! editable) return;
    auto bar = getLocalBounds().removeFromTop ((int) barH).reduced (4, 3);
    auto put = [&bar] (juce::Component& c, int w) { c.setBounds (bar.removeFromLeft (w)); bar.removeFromLeft (4); };
    put (zoomOut, 30); put (zoomIn, 30); put (zoomFit, 100);
    bar.removeFromLeft (10);
    put (deleteButton, 72); put (cutButton, 84); put (silenceButton, 76); put (keepButton, 112); put (fadeInButton, 76); put (fadeOutButton, 82); put (duplicateButton, 88);
    bar.removeFromLeft (10);
    put (undoButton, 62); put (redoButton, 62);
    bar.removeFromLeft (8);
    selInfo.setBounds (bar);
}

void Timeline::timerCallback()
{
    if (editable)
    {
        const bool canEdit = hasSelection() && engine.getSelectedTake() >= 0 && engine.getState() != AudioEngine::State::Recording;
        for (auto* b : { &deleteButton, &cutButton, &silenceButton, &keepButton, &fadeInButton, &fadeOutButton }) b->setEnabled (canEdit);
        duplicateButton.setEnabled (canEdit && selTrack >= 0);
        const bool hasAudio = engine.getLoadedTrack (0) != nullptr || engine.getLoadedStem (0) != nullptr;
        for (auto* b : { &zoomOut, &zoomIn, &zoomFit }) b->setEnabled (hasAudio);
        undoButton.setEnabled (engine.canUndoEdit());
        redoButton.setEnabled (engine.canRedoEdit());
        juce::String t;
        if (hasSelection())
        {
            const double a = juce::jmin (selA, selB), b = juce::jmax (selA, selB);
            t << "Selected " << clockText (a) << " - " << clockText (b) << "  (" << juce::String (b - a, 1) << " s)";
            if (selTrack >= 0)
            {
                for (auto& r : rows) if (r.track == selTrack) { t << "  on " << r.name; break; }
                t << (moving ? "  - moving " + juce::String (moveOffset >= 0 ? "+" : "") + juce::String (moveOffset, 2) + " s" : "  - drag it to move");
            }
        }
        else t << "Drag across the lanes to select a part.";
        if (selInfo.getText() != t) selInfo.setText (t, juce::dontSendNotification);
    }
    // follow the playhead when zoomed in
    if (viewLen > 0 && engine.getState() == AudioEngine::State::Playing)
    {
        const double p = engine.getPositionSec();
        if (p < viewStart || p > viewStart + visibleLen()) viewStart = juce::jmax (0.0, p - visibleLen() * 0.1);
    }
    repaint();
}

float Timeline::rowHeight() const
{
    if (rows.empty()) return 0.0f;
    const float avail = laneArea.getHeight() - (showsAddRow() ? addRowH : 0.0f);
    return juce::jlimit (minLaneH, maxLaneH, avail / (float) rows.size());
}

juce::Rectangle<float> Timeline::rowBounds (int i) const
{
    const float h = rowHeight();
    return { 0.0f, laneArea.getY() - scrollY + (float) i * h, (float) getWidth(), h };
}

int Timeline::rowAt (float y) const
{
    if (y < laneArea.getY() || y > laneArea.getBottom()) return -1;
    const float h = rowHeight();
    const float local = y - laneArea.getY() + scrollY;
    const int i = h > 0 ? (int) (local / h) : 0;
    if (! rows.empty() && i >= 0 && i < (int) rows.size()) return i;
    const float addTop = (float) rows.size() * h;
    if (showsAddRow() && local >= addTop && local < addTop + addRowH) return -2;
    return -1;
}

double Timeline::timeForX (float x) const
{
    return viewStart + (double) (x - laneArea.getX()) / juce::jmax (1.0f, laneArea.getWidth()) * visibleLen();
}

void Timeline::zoomBy (double factor, double around)
{
    const double total = lengthSec();
    double nl = juce::jlimit (2.0, total, visibleLen() * factor);
    if (nl >= total - 0.01) { viewStart = 0; viewLen = 0; repaint(); return; }
    viewLen = nl;
    viewStart = juce::jlimit (0.0, juce::jmax (0.0, total - nl), around - nl * 0.5);
    repaint();
}

void Timeline::edit (TimelineEdit::Type type)
{
    if (! hasSelection()) return;
    TimelineEdit e;
    e.type = type;
    e.start = juce::jmax (0.0, juce::jmin (selA, selB));
    e.end = juce::jmax (selA, selB);
    e.track = type == TimelineEdit::Silence ? selTrack : -1;
    engine.addEdit (e);
    selA = selB = -1;
    if (type == TimelineEdit::Cut || type == TimelineEdit::KeepOnly) { viewStart = 0; viewLen = 0; }
}

std::vector<Timeline::Row> Timeline::buildRows() const
{
    std::vector<Row> out;
    const auto& s = engine.getSession();
    if (songsOnly)
    {
        const int sel = engine.getSelectedTake();
        if (sel < 0 || sel >= engine.getTakes().size() || ! engine.getTakes()[sel].trackFiles.isEmpty()) return out;
    }
    // a loaded take shows its own tracks (an imported song or a One Mic take may differ from today's setup)
    int sel = engine.getSelectedTake();
    const bool songTake = sel >= 0 && sel < engine.getTakes().size() && engine.getTakes()[sel].trackFiles.isEmpty();
    if (recordingsOnly && songTake) sel = -1;
    if (sessionOnly && ! engine.isSessionTake (sel) && ! engine.isLayerMode()) sel = -1;   // the Record tab: this session's recordings only
    const bool recordingNow = engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn;
    const bool layeringView = engine.isLayerMode() && sel >= 0;
    const bool showTake = sel >= 0 && sel < engine.getTakes().size() && (! recordingNow || layeringView);
    const int numTracks = showTake ? engine.getTakes()[sel].trackFiles.size() : (int) s.tracks.size();
    for (int t = 0; t < numTracks && t < AudioEngine::maxTracks; ++t)
    {
        Row r;
        if (showTake)
        {
            const auto& tk = engine.getTakes().getReference (sel);
            r.name = tk.trackNames[t];
            r.sub = t < tk.sources.size() ? juce::String (spasix::toString ((spasix::SourceType) tk.sources[t]))
                                          : (t < (int) s.tracks.size() ? juce::String (spasix::toString (s.tracks[(size_t) t].source)) : juce::String());
        }
        else
        {
            r.name = juce::String (s.tracks[(size_t) t].name);
            r.sub = spasix::toString (s.tracks[(size_t) t].source);
            r.fromSession = true;
            r.input = s.tracks[(size_t) t].inputChannel;
            r.armed = s.tracks[(size_t) t].armed;
        }
        if (showTake)
        {
            // which preset is on this track, right in the lane
            const auto ts = engine.getTrackSettings (t);
            const auto rack = ts.inserts.empty() ? spasix::toRack (ts).inserts : ts.inserts;
            const bool on = std::any_of (rack.begin(), rack.end(), [] (const spasix::ModuleSettings& m) { return MixSummary::audible (m); });
            r.fx = on ? 1 : 0;
            r.sub = on ? (ts.chainName.empty() ? juce::String ("effects on") : juce::String (ts.chainName)) : juce::String ("dry - no effects");
            const auto& tk = engine.getTakes().getReference (sel);
            r.when = "Take " + juce::String (tk.number) + "  -  " + tk.recorded.formatted ("%d %b %Y  %H:%M");
        }
        {
            const int sel = engine.getSelectedTake();
            const auto src = showTake && sel >= 0 && t < engine.getTakes()[sel].sources.size() ? (spasix::SourceType) engine.getTakes()[sel].sources[t]
                           : t < (int) s.tracks.size() ? s.tracks[(size_t) t].source : spasix::SourceType::Generic;
            r.colour = roleColour (src);
            if (! showTake && t < (int) s.tracks.size() && s.tracks[(size_t) t].colour != 0) r.colour = juce::Colour ((juce::uint32) s.tracks[(size_t) t].colour);
            if (showTake && sel >= 0 && t < engine.getTakes()[sel].colours.size() && engine.getTakes()[sel].colours[t] != 0)
                r.colour = juce::Colour ((juce::uint32) engine.getTakes()[sel].colours[t]);   // your own colour
        }
        r.track = t;
        r.mute = engine.getTrackSettings (t).mute;
        r.solo = engine.getTrackSolo (t);
        out.push_back (r);
    }
    // adding a part: the new part's lane, live, under the take's tracks
    if (layeringView && showTake && ! songsOnly)
        for (int k = 0; k < (int) s.tracks.size() && k < AudioEngine::maxTracks; ++k)
        {
            Row r;
            r.name = "+ " + juce::String (s.tracks[(size_t) k].name);
            r.sub = recordingNow ? juce::String ("recording...") : juce::String ("new part - press REC");
            r.colour = s.tracks[(size_t) k].colour != 0 ? juce::Colour ((juce::uint32) s.tracks[(size_t) k].colour) : roleColour (s.tracks[(size_t) k].source);
            r.live = k;
            out.push_back (r);
        }
    const auto stems = (recordingsOnly && songTake) || (sessionOnly && sel < 0) ? std::vector<Stem> {} : engine.getStems();
    for (int i = 0; i < (int) stems.size(); ++i)
    {
        Row r;
        r.name = stems[(size_t) i].name;
        r.sub = stems[(size_t) i].group == "vocals" ? "AI backing vocal" : stems[(size_t) i].group == "band" ? "AI band"
              : stems[(size_t) i].group == "song" ? "Full song (stereo)" : "Imported";
        r.colour = stemColour (stems[(size_t) i]);
        r.stem = i;
        r.mute = stems[(size_t) i].mute;
        r.solo = stems[(size_t) i].solo;
        out.push_back (r);
    }
    return out;
}

double Timeline::lengthSec() const
{
    const double len = engine.getLengthSec();
    if (engine.getState() == AudioEngine::State::Recording)
        return engine.isLayering() ? juce::jmax (len, engine.getPositionSec() * 1.05, 10.0) : juce::jmax (30.0, engine.getPositionSec() * 1.15);
    return juce::jmax (len, 10.0);
}

float Timeline::xForTime (double t, juce::Rectangle<float> lane) const
{
    return lane.getX() + (float) ((t - viewStart) / visibleLen()) * lane.getWidth();
}

void Timeline::drawPeaks (juce::Graphics& g, juce::Rectangle<float> r, const juce::AudioBuffer<float>& b, juce::Colour c, int key)
{
    const int cols = juce::jmax (1, (int) r.getWidth());
    const int n = b.getNumSamples();
    if (n == 0) return;

    auto& entry = peakCache[key];
    const double vs = viewStart, vl = visibleLen(), len = lengthSec();
    if (entry.data != b.getReadPointer (0) || entry.cols != cols || entry.vs != vs || entry.vl != vl || entry.len != len)
    {
        // one peak per pixel column of the visible part; recomputed only when the audio, the width or the view changes
        entry.data = b.getReadPointer (0); entry.cols = cols; entry.vs = vs; entry.vl = vl; entry.len = len;
        entry.v.assign ((size_t) cols, 0.0f);
        const double fs = engine.getSampleRate();
        for (int c2 = 0; c2 < cols; ++c2)
        {
            const int s0 = (int) ((vs + vl * c2 / cols) * fs), s1 = juce::jmin (n, (int) ((vs + vl * (c2 + 1) / cols) * fs));
            if (s0 >= n) break;
            const int step = juce::jmax (1, (s1 - s0) / 256);   // sample long columns sparsely
            float pk = 0;
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
            {
                const float* d = b.getReadPointer (ch);
                for (int i = juce::jmax (0, s0); i < s1; i += step) pk = juce::jmax (pk, std::abs (d[i]));
            }
            entry.v[(size_t) c2] = pk;
        }
    }
    auto& peaks = entry.v;

    const float mid = r.getCentreY(), half = r.getHeight() * 0.46f;
    juce::Path p;
    p.startNewSubPath (r.getX(), mid);
    for (int c2 = 0; c2 < cols; ++c2) p.lineTo (r.getX() + (float) c2, mid - std::sqrt (juce::jmin (1.0f, peaks[(size_t) c2])) * half);
    for (int c2 = cols - 1; c2 >= 0; --c2) p.lineTo (r.getX() + (float) c2, mid + std::sqrt (juce::jmin (1.0f, peaks[(size_t) c2])) * half);
    p.closeSubPath();
    g.setColour (c.withAlpha (0.75f));
    g.fillPath (p);
}

void Timeline::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (Theme::bg0.withAlpha (0.6f));
    g.fillRoundedRectangle (area, 8.0f);

    const auto st = engine.getState();
    const double pos = engine.getPositionSec();

    if (compact)
    {
        // overview: first track (or first stem) + playhead
        auto lane = area.reduced (4.0f, 3.0f);
        laneArea = lane;
        const juce::AudioBuffer<float>* b = engine.getLoadedTrack (0);
        if (b == nullptr) b = engine.getLoadedStem (0);
        if (b != nullptr) drawPeaks (g, lane, *b, Theme::violet, 999);
        else
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.0f));
            g.drawText ("no take loaded", lane, juce::Justification::centred);
        }
        const float x = xForTime (pos, lane);
        g.setColour (st == AudioEngine::State::Recording ? Theme::red : Theme::gold);
        g.fillRect (x - 1.0f, lane.getY(), 2.0f, lane.getHeight());
        return;
    }

    rows = buildRows();
    if (editable) area.removeFromTop (barH);
    auto ruler = area.removeFromTop (rulerH);
    rulerArea = ruler;
    auto lanes = area;
    laneArea = lanes.withTrimmedLeft (headerW);

    // ---- ruler: bars when there's a tempo, otherwise minutes:seconds
    const double len = viewStart + visibleLen();   // the visible end
    const double bpm = engine.getSession().bpm;
    g.setColour (Theme::panelHi);
    g.fillRect (ruler.withTrimmedLeft (headerW));
    {
        // where you are: always visible, big, from the beginning of the take
        const bool rec = st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn;
        auto clock = ruler.withWidth ((float) headerW).reduced (4.0f, 1.0f);
        g.setColour ((rec ? Theme::red : Theme::gold).withAlpha (0.16f));
        g.fillRoundedRectangle (clock, 6.0f);
        g.setColour (rec ? Theme::red : Theme::text);
        g.setFont (Theme::font (14.0f, true));
        auto tenths = [] (double sec) { const int m = (int) (sec / 60.0); const double r = sec - m * 60.0;
                                        return juce::String (m) + ":" + juce::String (r, 1).paddedLeft ('0', 4); };
        g.drawText (tenths (pos) + "  /  " + tenths (lengthSec()), clock, juce::Justification::centred);
    }
    g.setFont (Theme::font (11.0f, true));
    if (bpm > 0)
    {
        const double barSec = 4.0 * 60.0 / bpm;
        const int every = juce::jmax (1, (int) std::ceil (visibleLen() / barSec / 24.0));
        for (int b = (int) (viewStart / barSec) / every * every; b * barSec < len; b += every)
        {
            const float x = xForTime (b * barSec, laneArea);
            g.setColour (Theme::line);
            g.drawVerticalLine ((int) x, ruler.getY() + 12, area.getBottom());
            g.setColour (Theme::textDim);
            g.drawText (juce::String (b + 1), (int) x + 3, (int) ruler.getY() + 2, 40, 14, juce::Justification::left);
        }
    }
    else
    {
        const double vl = visibleLen();
        const double step = vl > 240 ? 30.0 : vl > 60 ? 10.0 : vl > 20 ? 5.0 : vl > 8 ? 1.0 : 0.5;
        for (double t = std::floor (viewStart / step) * step; t < len; t += step)
        {
            const float x = xForTime (t, laneArea);
            g.setColour (Theme::line);
            g.drawVerticalLine ((int) x, ruler.getY() + 12, area.getBottom());
            g.setColour (Theme::textDim);
            g.drawText (clockText (t), (int) x + 3, (int) ruler.getY() + 2, 50, 14, juce::Justification::left);
        }
    }

    // ---- lanes (all the same comfortable height; scroll with the mouse wheel when there are many)
    {
        const float h = rows.empty() ? 0.0f : juce::jlimit (minLaneH, maxLaneH, (lanes.getHeight() - (showsAddRow() ? addRowH : 0.0f)) / (float) rows.size());
        const float content = h * (float) rows.size() + (showsAddRow() ? addRowH : 0.0f);
        scrollY = juce::jlimit (0.0f, juce::jmax (0.0f, content - lanes.getHeight()), scrollY);
    }
    const float rowH = rowHeight();
    {
    juce::Graphics::ScopedSaveState clipState (g);
    g.reduceClipRegion (lanes.toNearestInt());
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const auto& r = rows[(size_t) i];
        auto row = juce::Rectangle<float> (lanes.getX(), lanes.getY() - scrollY + (float) i * rowH, lanes.getWidth(), rowH).reduced (0, 3);
        if (row.getBottom() < lanes.getY() || row.getY() > lanes.getBottom()) continue;
        auto header = row.removeFromLeft (headerW).reduced (4, 0);
        const bool chosen = i == selectedRow;

        g.setColour (chosen ? r.colour.withAlpha (0.22f).overlaidWith (Theme::panelHi.withAlpha (0.6f)) : Theme::panelHi);
        g.fillRoundedRectangle (header, 7.0f);
        if (chosen) { g.setColour (r.colour); g.drawRoundedRectangle (header.reduced (0.5f), 7.0f, 2.0f); }
        g.setColour (r.colour);
        g.fillRoundedRectangle (header.removeFromLeft (6.0f), 3.0f);
        auto text = header.reduced (10, 8);
        auto buttons = text.removeFromRight (80);
        g.setColour (r.mute ? Theme::textDim : Theme::text);
        g.setFont (Theme::font (16.0f, true));
        // the whole name: squeezed a little rather than cut ("Acoustic Guitar - pickup")
        g.drawFittedText (r.name, text.removeFromTop (22.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.62f);
        g.setColour (r.fx == 1 ? Theme::gold : Theme::textDim);
        g.setFont (Theme::font (12.0f, r.fx == 1));
        g.drawText (r.fx == 1 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x8f ")) + r.sub : r.sub, text.removeFromTop (18.0f), juce::Justification::centredLeft, true);
        if (r.when.isNotEmpty())
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.5f));
            g.drawText (r.when, text.removeFromTop (16.0f), juce::Justification::centredLeft, true);
        }
        if (r.fromSession && r.input >= 0)
        {
            const auto names = engine.getInputChannelNames();
            g.setFont (Theme::font (11.5f));
            g.drawText (r.input == AudioEngine::instrumentInput ? juce::String ("SpasiX instrument")
                        : "Input " + juce::String (r.input + 1) + (r.input < names.size() ? ": " + names[r.input] : juce::String()),
                        text.removeFromTop (16.0f), juce::Justification::centredLeft, true);
        }
        if (chosen && text.getHeight() >= 14)
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.0f));
            g.drawText ("double-click: rename  |  right-click: more", text.removeFromBottom (14.0f), juce::Justification::centredLeft, true);
        }

        // what this lane is doing right now: a coloured badge under its buttons (only where it fits)
        if (row.getHeight() >= 60.0f)
        {
            const auto stNow = engine.getState();
            const bool recNow = stNow == AudioEngine::State::Recording || stNow == AudioEngine::State::CountIn;
            const bool newPart = r.live >= 0 || r.fromSession;
            juce::String label; juce::Colour col;
            if (newPart && ! r.armed) { label = "OFF (click)"; col = Theme::textDim; }
            else if (newPart)  { label = recNow ? juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x8f RECORDING")) : juce::String ("READY"); col = recNow ? Theme::red : Theme::amber; }
            else if (r.mute)   { label = "MUTED"; col = Theme::textDim; }
            else if (recNow)   { label = juce::String (juce::CharPointer_UTF8 ("\xe2\x99\xab PLAYING")); col = Theme::cyan; }
            else               { label = juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93 RECORDED")); col = Theme::green; }
            auto badge = juce::Rectangle<float> (buttons.getX(), row.getY() + 38.0f, buttons.getWidth(), 18.0f);   // inside the header's right column: never over the track's text
            if (newPart && recNow)
            {
                const float pulse = 0.55f + 0.45f * std::sin ((float) juce::Time::getMillisecondCounterHiRes() * 0.008f);
                Theme::drawGlow (g, badge, Theme::red, 8.0f, pulse);
            }
            g.setColour (col.withAlpha (newPart ? 0.95f : 0.18f));
            g.fillRoundedRectangle (badge, 9.0f);
            g.setColour (newPart ? juce::Colours::white : col);
            g.setFont (Theme::font (10.0f, true));
            g.drawFittedText (label, badge.toNearestInt(), juce::Justification::centred, 1, 0.7f);
        }

        // M / S / X (not on a part that is still being added)
        buttons = buttons.withSizeKeepingCentre (buttons.getWidth(), 22.0f).withY (row.getY() + 12.0f);
        if (r.live >= 0) buttons = {};
        auto mBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
        buttons.removeFromLeft (4);
        auto sBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
        if (r.live < 0 && ! r.fromSession)
        {
            g.setColour (r.mute ? Theme::amber : Theme::line);
            g.fillRoundedRectangle (mBox, 4.0f);
            g.setColour (r.solo ? Theme::green : Theme::line);
            g.fillRoundedRectangle (sBox, 4.0f);
            g.setColour (r.mute || r.solo ? Theme::bg0 : Theme::text);
            g.setFont (Theme::font (11.0f, true));
            g.drawText ("M", mBox, juce::Justification::centred);
            g.setColour (r.solo ? Theme::bg0 : Theme::text);
            g.drawText ("S", sBox, juce::Justification::centred);
        }
        if (! compact && r.live < 0 && (r.track < 0 || engine.getLoadedTrack (r.track) != nullptr))
        {
            buttons.removeFromLeft (4);
            auto xBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
            g.setColour (Theme::red.withAlpha (0.35f));
            g.fillRoundedRectangle (xBox, 4.0f);
            g.setColour (Theme::text);
            g.drawText ("X", xBox, juce::Justification::centred);
        }

        g.setColour (chosen ? r.colour.withAlpha (0.08f).overlaidWith (Theme::bg1) : Theme::bg1);
        g.fillRect (row);
        const bool recordingNow = st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn;
        const bool liveInput = r.live >= 0 || r.fromSession
                            || (r.track >= 0 && ! engine.isLayerMode() && (recordingNow || engine.getLoadedTrack (r.track) == nullptr));
        if (liveInput)
        {
            // what this input hears right now (it moves with any sound in the room, even before you record)
            engine.getInputHistory (r.live >= 0 ? r.live : r.track, hist);
            const float mid = row.getCentreY(), half = row.getHeight() * 0.42f;
            const float dx = row.getWidth() / (float) juce::jmax ((size_t) 1, hist.size());
            juce::Path p;
            p.startNewSubPath (row.getX(), mid);
            for (size_t k = 0; k < hist.size(); ++k) p.lineTo (row.getX() + (float) k * dx, mid - std::sqrt (juce::jmin (1.0f, hist[k])) * half);
            for (size_t k = hist.size(); k-- > 0;) p.lineTo (row.getX() + (float) k * dx, mid + std::sqrt (juce::jmin (1.0f, hist[k])) * half);
            p.closeSubPath();
            g.setColour ((st == AudioEngine::State::Recording ? Theme::red : r.colour).withAlpha (recordingNow ? 0.7f : 0.35f));
            g.fillPath (p);
            if (! recordingNow)
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (11.5f, true));
                g.drawText ("LIVE INPUT - what this mic / instrument hears right now (nothing is recorded until you press REC)",
                            row.reduced (10, 6), juce::Justification::topLeft, true);
            }
            // nothing at all on this input for the last seconds: say so now, not after the take
            float loudest = 0.0f;
            for (auto v : hist) loudest = juce::jmax (loudest, v);
            if (r.armed && hist.size() > 20 && loudest < 0.0025f && row.getHeight() >= 60.0f)   // slim lanes (Mix): no room for it
            {
                const auto names = engine.getInputChannelNames();
                const juce::String in = r.input == AudioEngine::instrumentInput ? juce::String ("the SpasiX instrument")
                                      : r.input >= 0 ? "Input " + juce::String (r.input + 1) : juce::String ("this input");
                auto warn = row.withSizeKeepingCentre (juce::jmin (row.getWidth() - 20.0f, 720.0f), 30.0f);
                g.setColour (Theme::amber.withAlpha (0.9f));
                g.fillRoundedRectangle (warn, 15.0f);
                g.setColour (juce::Colours::black.withAlpha (0.85f));
                g.setFont (Theme::font (13.5f, true));
                g.drawFittedText ("NO SOUND on " + in + " - is your instrument plugged in here? Right-click the track > Records from",
                                  warn.toNearestInt().reduced (12, 0), juce::Justification::centred, 1, 0.7f);
            }
        }
        else
        {
            const auto* b = r.track >= 0 ? engine.getLoadedTrack (r.track) : engine.getLoadedStem (r.stem);
            if (b != nullptr) drawPeaks (g, row, *b, r.mute ? Theme::textDim : r.colour, r.track >= 0 ? r.track : 100 + r.stem);
        }
    }
    if (showsAddRow())
    {
        auto add = juce::Rectangle<float> (lanes.getX(), lanes.getY() - scrollY + (float) rows.size() * rowH, lanes.getWidth(), addRowH).reduced (4, 5);
        const bool busy = st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn;
        g.setColour (Theme::violet.withAlpha (busy ? 0.06f : 0.12f));
        g.fillRoundedRectangle (add, 8.0f);
        g.setColour (Theme::violet.withAlpha (busy ? 0.3f : 0.7f));
        g.drawRoundedRectangle (add, 8.0f, 1.5f);
        g.setFont (Theme::font (15.0f, true));
        g.drawText ("+  Add track", add.removeFromLeft (headerW).reduced (14, 0), juce::Justification::centredLeft);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.5f));
        g.drawText ("vocals, backing vocals, guitars, bass, drums, keys, sax... each instrument on its own track - SpasiX finds your active inputs",
                    add.reduced (6, 0), juce::Justification::centredLeft, true);
    }
    }
    if (scrollY > 0 || rowHeight() * (float) rows.size() + (showsAddRow() ? addRowH : 0.0f) > lanes.getHeight() + 1.0f)
    {
        // a thin scroll bar: there are more tracks than fit
        const float content = rowHeight() * (float) rows.size() + (showsAddRow() ? addRowH : 0.0f);
        const float barHt = lanes.getHeight() * lanes.getHeight() / content;
        const float barY = lanes.getY() + (lanes.getHeight() - barHt) * (scrollY / juce::jmax (1.0f, content - lanes.getHeight()));
        g.setColour (Theme::textDim.withAlpha (0.5f));
        g.fillRoundedRectangle (lanes.getRight() - 6.0f, barY, 4.0f, barHt, 2.0f);
    }

    if (rows.empty())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.0f));
        g.drawText ("No tracks yet - choose what you record in Setup.", laneArea, juce::Justification::centred);
    }

    // ---- selection
    if (hasSelection())
    {
        const float x0 = xForTime (juce::jmin (selA, selB), laneArea), x1 = xForTime (juce::jmax (selA, selB), laneArea);
        auto band = juce::Rectangle<float> (x0, ruler.getY(), x1 - x0, area.getBottom() - ruler.getY()).getIntersection (laneArea.withY (ruler.getY()).withBottom (area.getBottom()));
        g.setColour (Theme::cyan.withAlpha (0.16f));
        g.fillRect (band);
        g.setColour (Theme::cyan);
        g.drawVerticalLine ((int) x0, band.getY(), band.getBottom());
        g.drawVerticalLine ((int) x1, band.getY(), band.getBottom());
        if (moving)
        {
            // where the part will land
            const float m0 = xForTime (juce::jmin (selA, selB) + moveOffset, laneArea), m1 = xForTime (juce::jmax (selA, selB) + moveOffset, laneArea);
            g.setColour (Theme::gold.withAlpha (0.25f));
            g.fillRect (juce::Rectangle<float> (m0, band.getY(), m1 - m0, band.getHeight()));
            g.setColour (Theme::gold);
            g.drawRect (juce::Rectangle<float> (m0, band.getY(), m1 - m0, band.getHeight()), 2.0f);
        }
    }

    // ---- playhead
    if (st != AudioEngine::State::Recording && st != AudioEngine::State::CountIn)
    {
        const float x = xForTime (pos, laneArea);
        Theme::drawGlow (g, { x - 1.0f, ruler.getY(), 2.0f, area.getBottom() - ruler.getY() }, Theme::gold, 4.0f, 0.6f);
        g.setColour (Theme::gold);
        g.fillRect (x - 1.0f, ruler.getY(), 2.0f, area.getBottom() - ruler.getY());
        juce::Path tri;
        tri.addTriangle (x - 6, ruler.getY(), x + 6, ruler.getY(), x, ruler.getY() + 9);
        g.fillPath (tri);
    }
}

void Timeline::seekFrom (const juce::MouseEvent& e)
{
    if (e.position.x < laneArea.getX() - 12.0f || e.position.x > laneArea.getRight() + 12.0f) return;
    double t = juce::jlimit (0.0, lengthSec(), timeForX (e.position.x));
    if (t < visibleLen() * 0.012) t = 0.0;
    engine.setPositionSec (t);
}

void Timeline::mouseDown (const juce::MouseEvent& e)
{
    if (compact) { seekFrom (e); return; }
    if (editable) grabKeyboardFocus();   // Delete / Backspace remove the selected part
    if (e.position.y < laneArea.getY() - rulerH) return;   // the edit bar (its buttons handle themselves)
    if (e.position.x >= headerW)
    {
        // the gold playhead can be grabbed and dragged anywhere, right back to 0:00
        const float phX = xForTime (engine.getPositionSec(), laneArea);
        if (std::abs (e.position.x - phX) <= 9.0f && engine.getState() != AudioEngine::State::Recording)
        {
            scrubbing = true;
            engine.setPositionSec (juce::jmax (0.0, timeForX (e.position.x)));
            return;
        }
        downT = juce::jmax (0.0, timeForX (e.position.x));
        if (downT < visibleLen() * 0.012) downT = 0.0;   // a click right at the start is the start
        selecting = false;
        // which lane? (on the ruler = every track)
        selTrack = -1;
        {
            const int i = rowAt (e.position.y);
            if (i == -2) { if (onAddTrack && engine.getState() == AudioEngine::State::Stopped) onAddTrack(); return; }
            if (i >= 0) { selTrack = rows[(size_t) i].track; selectedRow = i; }
            if (i >= 0 && e.mods.isPopupMenu()) { showTrackMenu (i); return; }
        }
        if (! editable) seekFrom (e);
        return;
    }

    // header clicks: select the track, its menu, mute / solo / delete
    const int i = rowAt (e.position.y);
    if (i == -2) { if (onAddTrack && engine.getState() == AudioEngine::State::Stopped) onAddTrack(); return; }
    if (i < 0) return;
    selectedRow = i;
    const auto& r = rows[(size_t) i];
    if (r.live >= 0) { repaint(); return; }   // the part being added has nothing to mute / delete yet
    if (e.mods.isPopupMenu()) { showTrackMenu (i); return; }
    const float rowTop = rowBounds (i).getY() + 3.0f;
    if (r.fromSession && e.position.x > headerW - 120.0f && e.position.y > rowTop + 30.0f && e.position.y < rowTop + 62.0f
        && engine.getState() == AudioEngine::State::Stopped)
    {
        // the badge of a line you're about to record: click = switch it on / off
        auto s = engine.getSession();
        if (r.track >= 0 && r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].armed = ! s.tracks[(size_t) r.track].armed; engine.setSession (s, true); }
        repaint();
        return;
    }
    if (e.position.y > rowTop + 40.0f || r.fromSession) { repaint(); return; }   // the buttons sit at the top of the header
    const float localX = e.position.x;
    const float buttonsLeft = headerW - 4 - 10 - 80;
    const bool onMute = localX >= buttonsLeft && localX < buttonsLeft + 26;
    const bool onSolo = localX >= buttonsLeft + 28 && localX < buttonsLeft + 54;
    const bool onDelete = localX >= buttonsLeft + 56 && localX < buttonsLeft + 82;
    if (onDelete && (r.track < 0 || engine.getLoadedTrack (r.track) != nullptr) && engine.getSelectedTake() >= 0)
    {
        const int take = engine.getSelectedTake();
        const auto ref = r;
        Theme::confirm ("Delete " + r.name + "?", "It moves to 'Recently deleted' - Ctrl+Z (Undo) brings it back.", "Delete",
                        [this, take, ref]
                        {
                            if (ref.track >= 0) engine.deleteTrack (take, ref.track);
                            else engine.deleteStem (take, ref.stem);
                        });
        return;
    }
    if (! onMute && ! onSolo) return;

    if (r.track >= 0)
    {
        if (onMute) { auto s = engine.getTrackSettings (r.track); s.mute = ! s.mute; engine.setTrackSettings (r.track, s); }
        else engine.setTrackSolo (r.track, ! engine.getTrackSolo (r.track));
    }
    else
    {
        auto stems = engine.getStems();
        if (r.stem >= 0 && r.stem < (int) stems.size())
        {
            auto s = stems[(size_t) r.stem];
            if (onMute) s.mute = ! s.mute; else s.solo = ! s.solo;
            engine.setStem (r.stem, s);
        }
    }
    repaint();
}

void Timeline::mouseDrag (const juce::MouseEvent& e)
{
    if (compact) { seekFrom (e); return; }
    if (scrubbing)
    {
        double t = juce::jlimit (0.0, lengthSec(), timeForX (e.position.x));
        if (t < visibleLen() * 0.012) t = 0.0;
        engine.setPositionSec (t);
        repaint();
        return;
    }
    if (e.mouseDownPosition.x < headerW) return;
    if (! editable) { seekFrom (e); return; }
    if (! selecting && e.getDistanceFromDragStart() < 5) return;
    // grabbed inside a selection on one track: move that part
    if (! selecting && (moving || (hasSelection() && selTrack >= 0 && downT >= juce::jmin (selA, selB) && downT <= juce::jmax (selA, selB))))
    {
        moving = true;
        moveOffset = juce::jlimit (-juce::jmin (selA, selB), lengthSec(), timeForX (e.position.x) - downT);
        repaint();
        return;
    }
    selecting = true;
    selA = downT;
    selB = juce::jlimit (0.0, lengthSec(), timeForX (e.position.x));
    repaint();
}

void Timeline::mouseUp (const juce::MouseEvent& e)
{
    if (scrubbing) { scrubbing = false; return; }
    if (compact || ! editable || e.mouseDownPosition.x < headerW) return;
    if (moving)
    {
        moving = false;
        if (std::abs (moveOffset) > 0.01 && selTrack >= 0)
        {
            TimelineEdit m;
            m.type = TimelineEdit::Move;
            m.start = juce::jmin (selA, selB); m.end = juce::jmax (selA, selB);
            m.track = selTrack; m.shift = moveOffset;
            engine.addEdit (m);
            selA = m.start + moveOffset; selB = m.end + moveOffset;   // the part stays selected at its new place
        }
        moveOffset = 0;
        repaint();
        return;
    }
    if (! selecting)
    {
        // a click: jump there, forget the selection
        selA = selB = -1;
        if (e.mouseDownPosition.y >= laneArea.getY() - rulerH) engine.setPositionSec (downT);
    }
    selecting = false;
    repaint();
}

void Timeline::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (compact) return;
    const float content = rowHeight() * (float) rows.size() + (showsAddRow() ? addRowH : 0.0f);
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        zoomBy (w.deltaY > 0 ? 0.7 : 1.4, timeForX (e.position.x));
    else if (! e.mods.isShiftDown() && content > laneArea.getHeight() + 1.0f && std::abs (w.deltaY) >= std::abs (w.deltaX))
    {
        // many tracks: the wheel scrolls up and down through them (Shift + wheel moves along the song)
        scrollY = juce::jlimit (0.0f, content - laneArea.getHeight(), scrollY - w.deltaY * 240.0f);
        repaint();
    }
    else if (viewLen > 0)
    {
        const double d = (std::abs (w.deltaX) > std::abs (w.deltaY) ? -w.deltaX : -w.deltaY) * visibleLen() * 0.25;
        viewStart = juce::jlimit (0.0, juce::jmax (0.0, lengthSec() - visibleLen()), viewStart + d);
        repaint();
    }
}

// ================================================================ editing the tracks themselves

void Timeline::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (compact || e.position.x >= headerW) return;
    const int i = rowAt (e.position.y);
    if (i >= 0 && rows[(size_t) i].live < 0) renameRow (i);
}

void Timeline::renameRow (int i)
{
    if (i < 0 || i >= (int) rows.size()) return;
    const auto r = rows[(size_t) i];
    auto* w = new juce::AlertWindow ("Rename track", "", juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("name", r.name, "Name:");
    w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    const int take = engine.getSelectedTake();
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, r, take] (int res)
    {
        const auto name = w->getTextEditorContents ("name").trim();
        if (res != 1 || name.isEmpty()) return;
        if (r.fromSession)
        {
            auto s = engine.getSession();
            if (r.track >= 0 && r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].name = name.toStdString(); engine.setSession (s, true); }
        }
        else if (r.track >= 0) engine.renameTrack (take, r.track, name);
        repaint();
    }), true);
}

void Timeline::setRowColour (int i, juce::Colour c)
{
    if (i < 0 || i >= (int) rows.size()) return;
    const auto& r = rows[(size_t) i];
    if (r.fromSession)
    {
        auto s = engine.getSession();
        if (r.track >= 0 && r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].colour = c.isTransparent() ? 0u : (unsigned int) c.getARGB(); engine.setSession (s, true); }
    }
    else if (r.track >= 0) engine.setTrackColour (engine.getSelectedTake(), r.track, c);
    repaint();
}

void Timeline::setRowKind (int i, spasix::SourceType kind)
{
    if (i < 0 || i >= (int) rows.size()) return;
    const auto& r = rows[(size_t) i];
    if (r.fromSession)
    {
        auto s = engine.getSession();
        if (r.track >= 0 && r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].source = kind; engine.setSession (s, true); }
    }
    else if (r.track >= 0) engine.setTrackSource (engine.getSelectedTake(), r.track, kind);
    repaint();
}

void Timeline::showTrackMenu (int i)
{
    if (i < 0 || i >= (int) rows.size()) return;
    const auto r = rows[(size_t) i];
    if (r.live >= 0 || r.track < 0) return;
    const bool busy = engine.getState() == AudioEngine::State::Recording || engine.getState() == AudioEngine::State::CountIn;
    juce::PopupMenu menu, colours, kinds, inputs;
    menu.addSectionHeader (r.name);
    menu.addItem (1, "Rename...", ! busy);

    static const std::pair<const char*, juce::uint32> cols[] = { { "Violet", 0xff8b5cf6 }, { "Gold", 0xffd4a537 }, { "Rose", 0xffe0457b }, { "Red", 0xffe5484d },
                                                                { "Orange", 0xfff08c2e }, { "Green", 0xff2fb67c }, { "Teal", 0xff21b5b0 }, { "Blue", 0xff3b82f6 },
                                                                { "Pink", 0xfff472b6 }, { "Grey", 0xff9aa0ae } };
    for (int k = 0; k < 10; ++k) colours.addColouredItem (100 + k, cols[k].first, juce::Colour (cols[k].second), true, false);
    colours.addSeparator();
    colours.addItem (120, "The instrument's colour");
    menu.addSubMenu ("Colour", colours);

    std::vector<spasix::SourceType> kindList;
    for (auto o : spasix::allSourceTypes)
        if (o != spasix::SourceType::OneMicCombined && o != spasix::SourceType::PhoneOrLaptopMic)
        {
            kinds.addItem (200 + (int) kindList.size(), o == spasix::SourceType::Generic ? "Other instrument" : spasix::toString (o), ! busy, r.sub == spasix::toString (o));
            kindList.push_back (o);
        }
    menu.addSubMenu ("Instrument (the AI picks its sound by this)", kinds, ! busy);

    const auto names = engine.getInputChannelNames();
    if (r.fromSession)
    {
        for (int k = 0; k < names.size(); ++k) inputs.addItem (300 + k, "Input " + juce::String (k + 1) + ":  " + names[k], ! busy, r.input == k);
        inputs.addItem (299, "SpasiX instrument (keys, bass, drums played here)", ! busy, r.input == AudioEngine::instrumentInput);
        menu.addSubMenu ("Records from", inputs, ! busy);
    }
    if (r.fromSession)
    {
        menu.addSeparator();
        menu.addItem (130, r.armed ? "Switch this line OFF (don't record it)" : "Switch this line ON (record it)", ! busy);
        if (engine.getSession().tracks.size() >= 2)
            menu.addItem (131, "Make both lines one guitar  (mic + pickup)", ! busy);
    }
    menu.addSeparator();
    if (! r.fromSession && r.track >= 0 && onStartOver)
        menu.addItem (140, juce::String (juce::CharPointer_UTF8 ("\xe2\x86\xba  Start over: record this track again...")), ! busy && engine.getLoadedTrack (r.track) != nullptr);
    const bool canDelete = r.fromSession ? engine.getSession().tracks.size() > 1 : engine.getLoadedTrack (r.track) != nullptr;
    menu.addItem (2, r.fromSession ? "Remove this track" : "Delete this track's recording...", canDelete && ! busy);

    const int take = engine.getSelectedTake();
    juce::Component::SafePointer<Timeline> safe (this);
    menu.showMenuAsync ({}, [safe, i, r, take, kindList] (int res)
    {
        if (safe == nullptr || res == 0) return;
        auto& self = *safe;
        if (res == 1) self.renameRow (i);
        else if (res >= 100 && res < 110) self.setRowColour (i, juce::Colour (cols[res - 100].second));
        else if (res == 120) self.setRowColour (i, juce::Colour());
        else if (res == 130)
        {
            auto s = self.engine.getSession();
            if (r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].armed = ! s.tracks[(size_t) r.track].armed; self.engine.setSession (s, true); }
        }
        else if (res == 131)
        {
            // the same guitar on the studio mic and the pickup: two lanes of one guitar
            auto s = self.engine.getSession();
            if (s.tracks.size() >= 2)
            {
                int micIn = 0, pkIn = 1;
                for (auto& t : s.tracks) if (t.source == spasix::SourceType::Vocal) micIn = t.inputChannel;   // the studio mic's input
                pkIn = s.tracks[0].inputChannel == micIn ? s.tracks[1].inputChannel : s.tracks[0].inputChannel;
                s.tracks.resize (2);
                s.tracks[0] = {}; s.tracks[0].name = "Guitar - mic"; s.tracks[0].inputChannel = micIn; s.tracks[0].source = spasix::SourceType::AcousticGuitarMic;
                s.tracks[1] = {}; s.tracks[1].name = "Guitar - pickup"; s.tracks[1].inputChannel = pkIn; s.tracks[1].source = spasix::SourceType::AcousticGuitarDI;
                s.bleedCancel = false;
                self.engine.setSession (s, true);
            }
        }
        else if (res >= 200 && res < 200 + (int) kindList.size()) self.setRowKind (i, kindList[(size_t) (res - 200)]);
        else if (res == 299 || res >= 300)
        {
            auto s = self.engine.getSession();
            if (r.track < (int) s.tracks.size()) { s.tracks[(size_t) r.track].inputChannel = res == 299 ? AudioEngine::instrumentInput : res - 300; self.engine.setSession (s, true); }
        }
        else if (res == 140)
        {
            Theme::confirm ("Start " + r.name + " over?",
                            "Its recording in this take is removed (it goes to 'Recently deleted' - Ctrl+Z brings it back), "
                            "and a fresh line for " + r.name + " is ready: press REC and play it again over the other tracks.",
                            "Start over", [safe, r] { if (safe != nullptr && safe->onStartOver) safe->onStartOver (r.track); });
        }
        else if (res == 2)
        {
            if (r.fromSession)
            {
                auto s = self.engine.getSession();
                if (r.track < (int) s.tracks.size() && s.tracks.size() > 1) { s.tracks.erase (s.tracks.begin() + r.track); self.engine.setSession (s, true); }
                self.selectedRow = -1;
            }
            else
                Theme::confirm ("Delete " + r.name + "?", "It moves to 'Recently deleted' - Ctrl+Z (Undo) brings it back.", "Delete",
                                [safe, take, r] { if (safe != nullptr) safe->engine.deleteTrack (take, r.track); });
        }
        self.repaint();
    });
}

void Timeline::deleteSelection()
{
    if (! hasSelection() || engine.getSelectedTake() < 0 || engine.getState() == AudioEngine::State::Recording) return;
    // on one track: that part of that track goes (the song keeps its length and timing); on the ruler: removed from every track
    edit (selTrack >= 0 ? TimelineEdit::Silence : TimelineEdit::Cut);
}

bool Timeline::keyPressed (const juce::KeyPress& k)
{
    if (editable && (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && hasSelection()) { deleteSelection(); return true; }
    if (editable && k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0) && engine.getSelectedTake() >= 0)
    {
        selA = 0.0; selB = lengthSec();
        selTrack = selectedRow >= 0 && selectedRow < (int) rows.size() ? rows[(size_t) selectedRow].track : -1;
        repaint();
        return true;
    }
    if (editable && k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) { engine.undoLast(); selA = selB = -1; return true; }
    if (editable && (k == juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)
                     || k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0))) { engine.redoEdit(); selA = selB = -1; return true; }
    return false;
}
