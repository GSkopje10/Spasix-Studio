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
            case S::OneMicCombined:     return Theme::cyan;
            case S::PhoneOrLaptopMic:   return Theme::textDim;
            default:                    return Theme::green;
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
    startTimerHz (30);
}

void Timeline::timerCallback() { repaint(); }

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
    if (sessionOnly && ! engine.isSessionTake (sel)) sel = -1;   // the Record tab: this session's recordings only
    const bool showTake = sel >= 0 && sel < engine.getTakes().size() && engine.getState() != AudioEngine::State::Recording
                          && engine.getState() != AudioEngine::State::CountIn;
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
        }
        if (showTake)
        {
            // which preset is on this track, right in the lane
            const auto ts = engine.getTrackSettings (t);
            const auto rack = ts.inserts.empty() ? spasix::toRack (ts).inserts : ts.inserts;
            const bool on = std::any_of (rack.begin(), rack.end(), [] (const spasix::ModuleSettings& m) { return MixSummary::audible (m); });
            r.fx = on ? 1 : 0;
            r.sub = on ? (ts.chainName.empty() ? juce::String ("effects on") : juce::String (ts.chainName)) : juce::String ("dry - no effects");
        }
        {
            const int sel = engine.getSelectedTake();
            const auto src = showTake && sel >= 0 && t < engine.getTakes()[sel].sources.size() ? (spasix::SourceType) engine.getTakes()[sel].sources[t]
                           : t < (int) s.tracks.size() ? s.tracks[(size_t) t].source : spasix::SourceType::Generic;
            r.colour = roleColour (src);
        }
        r.track = t;
        r.mute = engine.getTrackSettings (t).mute;
        r.solo = engine.getTrackSolo (t);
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
    if (engine.getState() == AudioEngine::State::Recording) return juce::jmax (30.0, engine.getPositionSec() * 1.15);
    return juce::jmax (len, 10.0);
}

float Timeline::xForTime (double t, juce::Rectangle<float> lane) const
{
    return lane.getX() + (float) (t / lengthSec()) * lane.getWidth();
}

void Timeline::drawPeaks (juce::Graphics& g, juce::Rectangle<float> r, const juce::AudioBuffer<float>& b, juce::Colour c, int key)
{
    const int cols = juce::jmax (1, (int) r.getWidth());
    const int n = b.getNumSamples();
    if (n == 0) return;

    auto& entry = peakCache[key];
    if (entry.first != b.getReadPointer (0) || (int) entry.second.size() != cols)
    {
        // cache one peak per pixel column; recomputed only when the audio or the width changes
        entry.first = b.getReadPointer (0);
        entry.second.assign ((size_t) cols, 0.0f);
        const double total = lengthSec() * engine.getSampleRate();
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float* d = b.getReadPointer (ch);
            for (int i = 0; i < n; ++i)
            {
                const int col = (int) ((double) i / total * cols);
                if (col >= cols) break;
                entry.second[(size_t) col] = juce::jmax (entry.second[(size_t) col], std::abs (d[i]));
            }
        }
    }

    const float mid = r.getCentreY(), half = r.getHeight() * 0.46f;
    juce::Path p;
    p.startNewSubPath (r.getX(), mid);
    for (int c2 = 0; c2 < cols; ++c2) p.lineTo (r.getX() + (float) c2, mid - std::sqrt (juce::jmin (1.0f, entry.second[(size_t) c2])) * half);
    for (int c2 = cols - 1; c2 >= 0; --c2) p.lineTo (r.getX() + (float) c2, mid + std::sqrt (juce::jmin (1.0f, entry.second[(size_t) c2])) * half);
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
    auto ruler = area.removeFromTop (rulerH);
    auto lanes = area;
    laneArea = lanes.withTrimmedLeft (headerW);

    // ---- ruler: bars when there's a tempo, otherwise minutes:seconds
    const double len = lengthSec();
    const double bpm = engine.getSession().bpm;
    g.setColour (Theme::panelHi);
    g.fillRect (ruler.withTrimmedLeft (headerW));
    g.setFont (Theme::font (11.0f, true));
    if (bpm > 0)
    {
        const double barSec = 4.0 * 60.0 / bpm;
        const int every = juce::jmax (1, (int) std::ceil (len / barSec / 24.0));
        for (int b = 0; b * barSec < len; b += every)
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
        const double step = len > 240 ? 30.0 : (len > 60 ? 10.0 : 5.0);
        for (double t = 0; t < len; t += step)
        {
            const float x = xForTime (t, laneArea);
            g.setColour (Theme::line);
            g.drawVerticalLine ((int) x, ruler.getY() + 12, area.getBottom());
            g.setColour (Theme::textDim);
            g.drawText (clockText (t), (int) x + 3, (int) ruler.getY() + 2, 50, 14, juce::Justification::left);
        }
    }

    // ---- lanes
    const float rowH = rows.empty() ? 0.0f : juce::jlimit (14.0f, 120.0f, lanes.getHeight() / (float) rows.size());
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        const auto& r = rows[(size_t) i];
        auto row = juce::Rectangle<float> (lanes.getX(), lanes.getY() + (float) i * rowH, lanes.getWidth(), rowH).reduced (0, 2);
        auto header = row.removeFromLeft (headerW).reduced (4, 0);

        g.setColour (Theme::panelHi);
        g.fillRoundedRectangle (header, 6.0f);
        g.setColour (r.colour);
        g.fillRoundedRectangle (header.removeFromLeft (4.0f), 2.0f);
        auto text = header.reduced (8, 4);
        auto buttons = text.removeFromRight (80);
        g.setColour (r.mute ? Theme::textDim : Theme::text);
        g.setFont (Theme::font (13.5f, true));
        g.drawText (r.name, text.removeFromTop (juce::jmin (20.0f, text.getHeight() * 0.55f)), juce::Justification::centredLeft);
        if (text.getHeight() > 10)
        {
            g.setColour (r.fx == 1 ? Theme::gold : Theme::textDim);
            g.setFont (Theme::font (11.0f, r.fx == 1));
            g.drawText (r.fx == 1 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x97\x8f ")) + r.sub : r.sub, text, juce::Justification::topLeft, true);
        }

        // M / S toggles
        auto mBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
        buttons.removeFromLeft (4);
        auto sBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
        g.setColour (r.mute ? Theme::amber : Theme::line);
        g.fillRoundedRectangle (mBox, 4.0f);
        g.setColour (r.solo ? Theme::green : Theme::line);
        g.fillRoundedRectangle (sBox, 4.0f);
        g.setColour (r.mute || r.solo ? Theme::bg0 : Theme::text);
        g.setFont (Theme::font (11.0f, true));
        g.drawText ("M", mBox, juce::Justification::centred);
        g.setColour (r.solo ? Theme::bg0 : Theme::text);
        g.drawText ("S", sBox, juce::Justification::centred);
        if (! compact && (r.track < 0 || engine.getLoadedTrack (r.track) != nullptr))
        {
            buttons.removeFromLeft (4);
            auto xBox = buttons.removeFromLeft (24).withSizeKeepingCentre (22, 18);
            g.setColour (Theme::red.withAlpha (0.35f));
            g.fillRoundedRectangle (xBox, 4.0f);
            g.setColour (Theme::text);
            g.drawText ("X", xBox, juce::Justification::centred);
        }

        g.setColour (Theme::bg1);
        g.fillRect (row);
        const bool liveInput = r.track >= 0 && (st == AudioEngine::State::Recording || st == AudioEngine::State::CountIn
                                                || engine.getLoadedTrack (r.track) == nullptr);
        if (liveInput)
        {
            // recording: scrolling input level
            engine.getInputHistory (r.track, hist);
            const float mid = row.getCentreY(), half = row.getHeight() * 0.45f;
            const float dx = row.getWidth() / (float) hist.size();
            juce::Path p;
            p.startNewSubPath (row.getX(), mid);
            for (size_t k = 0; k < hist.size(); ++k) p.lineTo (row.getX() + (float) k * dx, mid - std::sqrt (juce::jmin (1.0f, hist[k])) * half);
            for (size_t k = hist.size(); k-- > 0;) p.lineTo (row.getX() + (float) k * dx, mid + std::sqrt (juce::jmin (1.0f, hist[k])) * half);
            p.closeSubPath();
            g.setColour ((st == AudioEngine::State::Recording ? Theme::red : r.colour).withAlpha (0.7f));
            g.fillPath (p);
        }
        else
        {
            const auto* b = r.track >= 0 ? engine.getLoadedTrack (r.track) : engine.getLoadedStem (r.stem);
            if (b != nullptr) drawPeaks (g, row, *b, r.mute ? Theme::textDim : r.colour, r.track >= 0 ? r.track : 100 + r.stem);
        }
    }

    if (rows.empty())
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (14.0f));
        g.drawText ("No tracks yet - choose what you record in Setup.", laneArea, juce::Justification::centred);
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
    if (! laneArea.contains (e.position.withY (laneArea.getCentreY()))) return;
    const double t = (e.position.x - laneArea.getX()) / laneArea.getWidth() * lengthSec();
    engine.setPositionSec (juce::jmax (0.0, t));
}

void Timeline::mouseDown (const juce::MouseEvent& e)
{
    if (compact || e.position.x >= headerW) { seekFrom (e); return; }

    // header clicks: mute / solo boxes
    const float rowH = rows.empty() ? 0.0f : juce::jlimit (14.0f, 120.0f, (getHeight() - rulerH) / (float) rows.size());
    const int i = (int) ((e.position.y - rulerH) / juce::jmax (1.0f, rowH));
    if (i < 0 || i >= (int) rows.size()) return;
    const auto& r = rows[(size_t) i];
    const float localX = e.position.x;
    const float buttonsLeft = headerW - 4 - 8 - 80;
    const bool onMute = localX >= buttonsLeft && localX < buttonsLeft + 26;
    const bool onSolo = localX >= buttonsLeft + 28 && localX < buttonsLeft + 54;
    const bool onDelete = localX >= buttonsLeft + 56 && localX < buttonsLeft + 82;
    if (onDelete && (r.track < 0 || engine.getLoadedTrack (r.track) != nullptr) && engine.getSelectedTake() >= 0)
    {
        const int take = engine.getSelectedTake();
        const auto ref = r;
        Theme::confirm ("Delete " + r.name + "?", "This removes the recording / part from your computer. It can't be undone.", "Delete",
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
        if (r.stem < (int) stems.size())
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
    if (compact || e.mouseDownPosition.x >= headerW) seekFrom (e);
}
