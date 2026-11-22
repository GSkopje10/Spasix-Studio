#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "spasix/Modules.h"
#include "spasix/Spectrum.h"

/** SPASIX PRO EQ - see what you hear.
    - the EQ curve you shape, drawn exactly as it sounds (8 bands: cuts up to 48 dB/oct, shelves, bells, notch)
    - the live sound of the track before (thin line) and after (filled) its effects while it plays
    - the other tracks in the background, and where this track FIGHTS with them (red zones, named)
    - "AI: make room" cuts this track where it covers a more important part - and says what it did
    Drag a point: frequency / gain. Mouse wheel: width. Double-click empty space: new band. Double-click a point: remove it.
    Right-click a point: its type and slope. */
class ProEqView : public juce::Component, private juce::Timer
{
public:
    ProEqView (AudioEngine& e, int trackIndex, const spasix::ModuleSettings& m, std::function<void (const spasix::ModuleSettings&)> commitFn)
        : engine (e), track (trackIndex), value (m), commit (std::move (commitFn))
    {
        makeRoom.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
        makeRoom.setTooltip ("SpasiX compares this track with every other track. Where this one covers a more important part "
                             "(the lead vocal's words, the bass and kick's low end), it cuts a little there - so both are heard clearly.");
        makeRoom.onClick = [this] { aiMakeRoom(); };
        showOthers.setToggleState (true, juce::dontSendNotification);
        showOthers.setTooltip ("Show the other tracks behind this one, and where they fight.");
        showOthers.onClick = [this] { repaint(); };
        bigButton.setTooltip ("Open the EQ big, in its own window - everything you change there is on the track at once.");
        bigButton.onClick = [this] { if (onOpenBig) onOpenBig(); };
        for (auto* c : { (juce::Component*) &makeRoom, (juce::Component*) &showOthers, (juce::Component*) &info, (juce::Component*) &bigButton }) addAndMakeVisible (c);
        info.setFont (Theme::font (12.5f));
        info.setColour (juce::Label::textColourId, Theme::textDim);
        engine.setAnalyserTrack (track);
        analyseTake();
        startTimerHz (30);
        updateInfo();
    }

    ~ProEqView() override
    {
        if (engine.getAnalyserTrack() == track) engine.setAnalyserTrack (-1);
        alive->store (false);
    }

    void setValue (const spasix::ModuleSettings& m) { value = m; repaint(); }
    std::function<void()> onOpenBig;   // the card opens a big window; hidden when this IS the big one
    void setBigButtonVisible (bool v) { bigButton.setVisible (v); resized(); }

    // ------------------------------------------------------------------ drawing
    void paint (juce::Graphics& g) override
    {
        const auto r = graph.toFloat();
        g.setColour (Theme::bg0.withAlpha (0.85f));
        g.fillRoundedRectangle (r, 8.0f);

        // grid
        g.setFont (Theme::font (10.5f));
        for (float hz : { 30.f, 50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f, 20000.f })
        {
            const float x = xOf (hz);
            g.setColour (Theme::line.withAlpha (hz == 100.f || hz == 1000.f || hz == 10000.f ? 0.9f : 0.45f));
            g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
            g.setColour (Theme::textDim);
            g.drawText (hz >= 1000 ? juce::String (juce::roundToInt (hz / 1000)) + "k" : juce::String ((int) hz), (int) x + 3, (int) r.getBottom() - 15, 40, 13, juce::Justification::left);
        }
        for (float db : { -12.f, -6.f, 0.f, 6.f, 12.f })
        {
            const float y = yOfDb (db);
            g.setColour (Theme::line.withAlpha (db == 0 ? 0.9f : 0.4f));
            g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
            g.setColour (Theme::textDim);
            g.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), (int) r.getRight() - 30, (int) y - 13, 26, 12, juce::Justification::right);
        }

        // the other tracks, and the clash zones
        if (showOthers.getToggleState() && hasOthers)
        {
            juce::Path p;
            p.startNewSubPath (r.getX(), r.getBottom());
            for (int k = 0; k < spasix::Spectrum::bands; ++k)
                p.lineTo (xOf (spasix::Spectrum::freqOf (k)), ySpec (others.db[(size_t) k] - refDb));
            p.lineTo (r.getRight(), r.getBottom());
            p.closeSubPath();
            g.setColour (Theme::magenta.withAlpha (0.12f));
            g.fillPath (p);
            for (auto& c : clashes)
            {
                const float x0 = xOf (c.hz / std::pow (2.0f, c.widthOct * 0.5f)), x1 = xOf (c.hz * std::pow (2.0f, c.widthOct * 0.5f));
                g.setColour (Theme::red.withAlpha (0.10f + 0.18f * c.severity));
                g.fillRect (juce::Rectangle<float> (x0, r.getY(), juce::jmax (4.0f, x1 - x0), r.getHeight()));
                g.setColour (Theme::red.brighter (0.4f));
                g.setFont (Theme::font (11.0f, true));
                g.drawText ("fights " + c.with, juce::Rectangle<float> (x0 - 40, r.getY() + 4, juce::jmax (90.0f, x1 - x0 + 80), 14), juce::Justification::centred, true);
            }
        }

        // this track: its recorded sound (dry) when stopped; live before / after while it plays
        const bool live = engine.getState() == AudioEngine::State::Playing && engine.getAnalyserTrack() == track && liveEnergy > 1.0e-7f;
        if (live)
        {
            drawSpectrum (g, pre, Theme::textDim.withAlpha (0.7f), false);
            drawSpectrum (g, post, Theme::cyan, true);
        }
        else if (hasOwn)
            drawSpectrum (g, own, Theme::cyan.withAlpha (0.6f), false, refDb);

        // the EQ curve
        juce::Path curve;
        juce::Path fill;
        const float y0 = yOfDb (0);
        for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 2)
        {
            const float y = yOfDb ((float) spasix::eqResponseDb (value.bands, 48000.0, hzOf ((float) x)));
            const float yc = juce::jlimit (r.getY(), r.getBottom(), y);
            if (x == (int) r.getX()) { curve.startNewSubPath ((float) x, yc); fill.startNewSubPath ((float) x, y0); }
            curve.lineTo ((float) x, yc);
            fill.lineTo ((float) x, yc);
        }
        fill.lineTo (r.getRight(), y0);
        fill.closeSubPath();
        g.setColour (Theme::gold.withAlpha (value.bypass ? 0.05f : 0.16f));
        g.fillPath (fill);
        g.setColour (value.bypass ? Theme::textDim : Theme::gold);
        g.strokePath (curve, juce::PathStrokeType (2.4f));

        // the selected band's own shape
        if (selected >= 0 && value.bands[(size_t) selected].on)
        {
            juce::Path one;
            std::array<spasix::EqBand, spasix::maxEqBands> only {};
            only[0] = value.bands[(size_t) selected];
            for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 3)
            {
                const float y = juce::jlimit (r.getY(), r.getBottom(), yOfDb ((float) spasix::eqResponseDb (only, 48000.0, hzOf ((float) x))));
                if (x == (int) r.getX()) one.startNewSubPath ((float) x, y); else one.lineTo ((float) x, y);
            }
            g.setColour (bandColour (selected).withAlpha (0.8f));
            g.strokePath (one, juce::PathStrokeType (1.4f));
        }

        // the points
        for (int b = 0; b < spasix::maxEqBands; ++b)
        {
            const auto& band = value.bands[(size_t) b];
            if (! band.on) continue;
            const auto c = nodePos (b);
            const float rad = b == selected ? 11.0f : 9.0f;
            g.setColour (bandColour (b).withAlpha (b == selected ? 1.0f : 0.85f));
            g.fillEllipse (c.x - rad, c.y - rad, rad * 2, rad * 2);
            g.setColour (Theme::bg0);
            g.setFont (Theme::font (11.0f, true));
            g.drawText (juce::String (b + 1), juce::Rectangle<float> (c.x - rad, c.y - rad, rad * 2, rad * 2), juce::Justification::centred);
        }
        if (value.bypass)
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (14.0f, true));
            g.drawText ("EQ OFF - you hear the track without it", graph.reduced (10), juce::Justification::topLeft);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto bottom = r.removeFromBottom (30);
        if (bigButton.isVisible()) { bigButton.setBounds (bottom.removeFromRight (150).reduced (0, 2)); bottom.removeFromRight (8); }
        makeRoom.setBounds (bottom.removeFromRight (230).reduced (0, 2));
        bottom.removeFromRight (8);
        showOthers.setBounds (bottom.removeFromRight (180));
        bottom.removeFromRight (8);
        info.setBounds (bottom);
        r.removeFromBottom (4);
        graph = r;
    }

    // ------------------------------------------------------------------ mouse
    void mouseDown (const juce::MouseEvent& e) override
    {
        selected = nodeAt (e.position);
        dragStartDb = selected >= 0 ? value.bands[(size_t) selected].gainDb : 0.0f;
        if (selected >= 0 && e.mods.isPopupMenu()) { bandMenu (selected); return; }
        updateInfo();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (selected < 0) return;
        auto& b = value.bands[(size_t) selected];
        b.freq = juce::jlimit (20.0f, 20000.0f, hzOf (e.position.x));
        if (hasGain (b)) b.gainDb = juce::jlimit (-18.0f, 18.0f, dbOf (e.position.y));
        changed();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int hit = nodeAt (e.position);
        if (hit >= 0) { value.bands[(size_t) hit].on = false; selected = -1; changed(); return; }
        // a new bell where you clicked
        for (int b = 0; b < spasix::maxEqBands; ++b)
            if (! value.bands[(size_t) b].on)
            {
                value.bands[(size_t) b] = { true, spasix::EqBand::Peak, juce::jlimit (20.0f, 20000.0f, hzOf (e.position.x)),
                                            juce::jlimit (-18.0f, 18.0f, dbOf (e.position.y)), 1.0f, 1 };
                selected = b;
                changed();
                return;
            }
        info.setText ("All 8 bands are in use - double-click a point to free one.", juce::dontSendNotification);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int b = selected >= 0 ? selected : nodeAt (e.position);
        if (b < 0) return;
        auto& band = value.bands[(size_t) b];
        band.q = juce::jlimit (0.2f, 10.0f, band.q * (w.deltaY > 0 ? 1.15f : 1.0f / 1.15f));
        selected = b;
        changed();
    }

private:
    struct NamedClash { float hz, severity, widthOct; juce::String with; int otherTrack; };

    static bool hasGain (const spasix::EqBand& b) { return b.kind != spasix::EqBand::LowCut && b.kind != spasix::EqBand::HighCut && b.kind != spasix::EqBand::Notch; }
    static juce::Colour bandColour (int b)
    {
        static const juce::Colour c[] = { Theme::red, Theme::amber, Theme::gold, Theme::green, Theme::cyan, Theme::violet, Theme::magenta, Theme::text };
        return c[juce::jlimit (0, 7, b)];
    }

    float xOf (float hz) const   { return (float) graph.getX() + (float) graph.getWidth() * std::log (juce::jmax (20.0f, hz) / 20.0f) / std::log (1000.0f); }
    float hzOf (float x) const   { return 20.0f * std::pow (1000.0f, juce::jlimit (0.0f, 1.0f, (x - (float) graph.getX()) / (float) juce::jmax (1, graph.getWidth()))); }
    float yOfDb (float db) const { return (float) graph.getCentreY() - db / 18.0f * (float) graph.getHeight() * 0.5f; }
    float dbOf (float y) const   { return ((float) graph.getCentreY() - y) / ((float) graph.getHeight() * 0.5f) * 18.0f; }
    float ySpec (float db) const { return (float) graph.getY() + (float) graph.getHeight() * juce::jlimit (0.0f, 1.0f, -db / 84.0f); }

    juce::Point<float> nodePos (int b) const
    {
        const auto& band = value.bands[(size_t) b];
        const float db = hasGain (band) ? band.gainDb : (float) spasix::eqResponseDb (value.bands, 48000.0, band.freq);
        return { xOf (band.freq), juce::jlimit ((float) graph.getY() + 10, (float) graph.getBottom() - 10, yOfDb (db)) };
    }

    int nodeAt (juce::Point<float> p) const
    {
        for (int b = spasix::maxEqBands - 1; b >= 0; --b)
            if (value.bands[(size_t) b].on && nodePos (b).getDistanceFrom (p) < 13.0f) return b;
        return -1;
    }

    void drawSpectrum (juce::Graphics& g, const spasix::Spectrum& s, juce::Colour c, bool filled, float offset = 0.0f) const
    {
        juce::Path p;
        const auto r = graph.toFloat();
        for (int k = 0; k < spasix::Spectrum::bands; ++k)
        {
            const float x = xOf (spasix::Spectrum::freqOf (k)), y = ySpec (s.db[(size_t) k] - offset);
            if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        if (filled)
        {
            juce::Path f (p);
            f.lineTo (r.getRight(), r.getBottom());
            f.lineTo (r.getX(), r.getBottom());
            f.closeSubPath();
            g.setColour (c.withAlpha (0.18f));
            g.fillPath (f);
        }
        g.setColour (c);
        g.strokePath (p, juce::PathStrokeType (filled ? 1.6f : 1.1f));
    }

    void timerCallback() override
    {
        if (engine.getAnalyserTrack() < 0) engine.setAnalyserTrack (track);   // the other EQ window closed: this one listens again
        if (engine.getState() != AudioEngine::State::Playing || engine.getAnalyserTrack() != track) { if (liveEnergy > 0) { liveEnergy = 0; repaint(); } return; }
        std::vector<float> a, b;
        engine.copyAnalyser (false, a, 4096);
        engine.copyAnalyser (true, b, 4096);
        double e = 0; for (float v : b) e += (double) v * v;
        liveEnergy = (float) (e / 4096.0);
        const auto np = spasix::spectrumOf (a.data(), (int) a.size(), 48000.0), nq = spasix::spectrumOf (b.data(), (int) b.size(), 48000.0);
        // smooth: falls slowly, rises fast - like a pro analyser
        for (int k = 0; k < spasix::Spectrum::bands; ++k)
        {
            auto ease = [] (float old, float now) { return now > old ? now : old * 0.85f + now * 0.15f; };
            pre.db[(size_t) k] = ease (pre.db[(size_t) k], np.db[(size_t) k]);
            post.db[(size_t) k] = ease (post.db[(size_t) k], nq.db[(size_t) k]);
        }
        repaint (graph);
    }

    /** Background: this track's own sound, all the others, and where they fight. */
    void analyseTake()
    {
        const int take = engine.getSelectedTake();
        if (take < 0 || track < 0) return;
        auto flag = alive;
        juce::Component::SafePointer<ProEqView> safe (this);
        auto* eng = &engine;
        const int t = track;
        juce::Thread::launch ([safe, flag, eng, take, t]
        {
            if (! flag->load()) return;
            const auto mine = eng->trackSpectrum (take, t);
            const auto rest = eng->othersSpectrum (take, t);
            std::vector<NamedClash> found;
            const int n = take < eng->getTakes().size() ? eng->getTakes().getReference (take).trackFiles.size() : 0;
            for (int i = 0; i < n && flag->load(); ++i)
            {
                if (i == t) continue;
                const auto other = eng->trackSpectrum (take, i);
                const auto& tk = eng->getTakes().getReference (take);
                const auto name = i < tk.trackNames.size() ? tk.trackNames[i] : "Track " + juce::String (i + 1);
                for (auto& c : spasix::findClashes (mine, other))
                    if (c.severity > 0.35f) found.push_back ({ c.hz, c.severity, c.widthOct, name, i });
            }
            std::sort (found.begin(), found.end(), [] (const NamedClash& a, const NamedClash& b) { return a.severity > b.severity; });
            if (found.size() > 4) found.resize (4);
            juce::MessageManager::callAsync ([safe, flag, mine, rest, found]
            {
                if (safe == nullptr || ! flag->load()) return;
                safe->own = mine; safe->others = rest; safe->clashes = found;
                safe->hasOwn = true; safe->hasOthers = found.size() > 0 || *std::max_element (rest.db.begin(), rest.db.end()) > -100.0f;
                // both drawn so the loudest of the two sits near the top
                safe->refDb = juce::jmax (*std::max_element (mine.db.begin(), mine.db.end()), *std::max_element (rest.db.begin(), rest.db.end())) + 6.0f;
                safe->updateInfo();
                safe->repaint();
            });
        });
    }

    /** How important a part is at a frequency (lower = owns it): the low end belongs to bass and kick, the words to the lead vocal. */
    int priority (int trk, float hz) const
    {
        const int take = engine.getSelectedTake();
        if (take < 0 || take >= engine.getTakes().size()) return 5;
        const auto& t = engine.getTakes().getReference (take);
        const auto src = trk < t.sources.size() ? (spasix::SourceType) t.sources[trk] : spasix::SourceType::Generic;
        using S = spasix::SourceType;
        if (hz < 250.0f)
            return src == S::Bass ? 0 : src == S::Drums ? 1 : src == S::Vocal ? 3 : 4;
        if (hz < 6000.0f)
            return src == S::Vocal || src == S::OneMicCombined ? 0 : src == S::BackingVocal ? 2 : src == S::Drums ? 3 : 4;
        return src == S::Vocal ? 0 : src == S::Drums ? 1 : 3;
    }

    void aiMakeRoom()
    {
        if (clashes.empty()) { info.setText ("No fights found: this track already has its own place.", juce::dontSendNotification); return; }
        juce::StringArray did, kept;
        for (auto& c : clashes)
        {
            if (priority (track, c.hz) <= priority (c.otherTrack, c.hz)) { kept.add (c.with + " at " + hzText (c.hz)); continue; }
            int slot = -1;
            for (int b = 0; b < spasix::maxEqBands; ++b)
                if (value.bands[(size_t) b].on && value.bands[(size_t) b].kind == spasix::EqBand::Peak && std::abs (std::log2 (value.bands[(size_t) b].freq / c.hz)) < 0.3f) { slot = b; break; }
            if (slot < 0) for (int b = 0; b < spasix::maxEqBands; ++b) if (! value.bands[(size_t) b].on) { slot = b; break; }
            if (slot < 0) break;
            const float cut = -(2.0f + 2.5f * c.severity);
            value.bands[(size_t) slot] = { true, spasix::EqBand::Peak, c.hz, cut, juce::jlimit (0.7f, 3.0f, 1.4f / c.widthOct), 1 };
            did.add (juce::String (cut, 1) + " dB at " + hzText (c.hz) + " (room for " + c.with + ")");
        }
        if (! did.isEmpty()) changed();
        juce::String msg;
        if (! did.isEmpty()) msg << "Made room: " << did.joinIntoString ("; ") << ".";
        if (! kept.isEmpty()) msg << (msg.isEmpty() ? "" : "  ") << "This track leads at " << kept.joinIntoString (", ") << " - make room on the other track.";
        info.setText (msg, juce::dontSendNotification);
    }

    static juce::String hzText (float hz) { return hz >= 1000 ? juce::String (hz / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz"; }

    void bandMenu (int b)
    {
        juce::PopupMenu m;
        const auto& band = value.bands[(size_t) b];
        const char* names[] = { "Low cut", "Low shelf", "Bell", "High shelf", "High cut", "Notch (one ringing note)" };
        for (int k = 0; k < 6; ++k) m.addItem (1 + k, names[k], true, (int) band.kind == k);
        if (! hasGain (band) && band.kind != spasix::EqBand::Notch)
        {
            m.addSeparator();
            for (int s : { 1, 2, 4 }) m.addItem (20 + s, juce::String (12 * s) + " dB / octave" + (s == 4 ? " (brickwall)" : ""), true, band.slope == s);
        }
        m.addSeparator();
        m.addItem (99, "Remove this point");
        juce::Component::SafePointer<ProEqView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options(), [safe, b] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            auto& bd = safe->value.bands[(size_t) b];
            if (r >= 1 && r <= 6) bd.kind = (spasix::EqBand::Kind) (r - 1);
            else if (r > 20 && r < 30) bd.slope = r - 20;
            else if (r == 99) { bd.on = false; safe->selected = -1; }
            safe->changed();
        });
    }

    void changed()
    {
        commit (value);
        updateInfo();
        repaint();
    }

    void updateInfo()
    {
        if (selected >= 0 && value.bands[(size_t) selected].on)
        {
            const auto& b = value.bands[(size_t) selected];
            const char* kinds[] = { "Low cut", "Low shelf", "Bell", "High shelf", "High cut", "Notch" };
            juce::String t; t << "Point " << (selected + 1) << ":  " << kinds[(int) b.kind] << "   " << hzText (b.freq);
            if (hasGain (b)) t << "   " << (b.gainDb >= 0 ? "+" : "") << juce::String (b.gainDb, 1) << " dB";
            if (b.kind == spasix::EqBand::Peak || b.kind == spasix::EqBand::Notch) t << "   width Q " << juce::String (b.q, 2);
            if (! hasGain (b) && b.kind != spasix::EqBand::Notch) t << "   " << 12 * b.slope << " dB/oct";
            t << "     (wheel: width, right-click: type)";
            info.setText (t, juce::dontSendNotification);
            return;
        }
        info.setText (clashes.empty() ? juce::String ("Drag a point to shape the sound. Double-click empty space: a new point. Press Play to see the sound live.")
                                      : "Red zones: where this track fights another one. 'AI: make room' fixes it.",
                      juce::dontSendNotification);
    }

    AudioEngine& engine;
    const int track;
    spasix::ModuleSettings value;
    std::function<void (const spasix::ModuleSettings&)> commit;
    juce::Rectangle<int> graph;
    int selected = -1;
    float dragStartDb = 0;
    spasix::Spectrum own, others, pre, post;
    bool hasOwn = false, hasOthers = false;
    float refDb = 0, liveEnergy = 0;
    std::vector<NamedClash> clashes;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::TextButton makeRoom { "AI: make room for the others" };
    juce::ToggleButton showOthers { "Show the other tracks" };
    juce::TextButton bigButton { "Open big" };
    juce::Label info;
};
