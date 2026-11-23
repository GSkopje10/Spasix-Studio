#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** AUTOMATION - make the mix move with the song, like in Cubase, but simple:
    every track has a line for VOLUME, PAN and REVERB (the shared room) over the whole song.
    - click on a line: a new point; drag a point; double-click a point: remove it; right-click: more
    - 'Record my moves': press Play, hold the mouse on a track's line and move it up / down - SpasiX writes what you do
    - 'AI: ride the vocal': like a sound engineer's hand on the fader - quiet phrases come up, loud ones down
    - 'Last note bigger': more reverb on the last 4 seconds, the classic ballad ending
    Everything is saved with the take and goes into the export (the dry export stays as recorded). */
namespace Automation
{
    inline juce::String paramName (AutoParam p) { return p == AutoParam::Volume ? "Volume" : p == AutoParam::Pan ? "Pan" : "Reverb (room)"; }

    // value <-> 0..1 on screen
    inline float toNorm (AutoParam p, float v)
    {
        if (p == AutoParam::Volume) return juce::jlimit (0.0f, 1.0f, (v + 40.0f) / 50.0f);   // -40 (silent) .. +10 dB
        if (p == AutoParam::Pan) return juce::jlimit (0.0f, 1.0f, (v + 1.0f) * 0.5f);
        return juce::jlimit (0.0f, 1.0f, v / 0.6f);                                          // room send 0 .. 60 %
    }
    inline float fromNorm (AutoParam p, float n)
    {
        n = juce::jlimit (0.0f, 1.0f, n);
        if (p == AutoParam::Volume) { const float v = n * 50.0f - 40.0f; return std::abs (v) < 0.6f ? 0.0f : v; }   // snaps to 0 dB
        if (p == AutoParam::Pan) { const float v = n * 2.0f - 1.0f; return std::abs (v) < 0.04f ? 0.0f : v; }
        return n * 0.6f;
    }
    inline juce::String valueText (AutoParam p, float v)
    {
        if (p == AutoParam::Volume) return v <= -39.9f ? juce::String ("silent") : (v >= 0 ? "+" : "") + juce::String (v, 1) + " dB";
        if (p == AutoParam::Pan) return std::abs (v) < 0.02f ? juce::String ("centre") : juce::String (juce::roundToInt (std::abs (v) * 100)) + (v < 0 ? "% left" : "% right");
        return juce::String (juce::roundToInt (v * 100)) + " % reverb";
    }
    inline float neutral (AutoParam p, const spasix::ChannelSettings& s) { return p == AutoParam::Volume ? 0.0f : p == AutoParam::Pan ? s.pan : s.roomSend; }

    /** AI vocal rider: evens out the phrases (quiet ones up, loud ones down) by up to `range` dB, without pumping breaths. */
    inline juce::String rideVocal (AudioEngine& e, int track, float range = 4.0f)
    {
        const auto* b = e.getLoadedTrack (track);
        if (b == nullptr || b->getNumSamples() == 0) return "Open the take first.";
        const double fs = e.getSampleRate();
        const int win = (int) (fs * 0.25);
        std::vector<float> db;
        for (int s = 0; s + win <= b->getNumSamples(); s += win)
        {
            double sum = 0;
            for (int i = 0; i < win; ++i) { const float x = b->getSample (0, s + i); sum += (double) x * x; }
            db.push_back ((float) (10.0 * std::log10 (sum / win + 1e-12)));
        }
        if (db.size() < 8) return "This take is too short to ride.";
        const float loud = *std::max_element (db.begin(), db.end());
        std::vector<float> voiced;
        for (float v : db) if (v > loud - 30.0f) voiced.push_back (v);
        if (voiced.size() < 4) return "Not enough singing found on this track.";
        std::nth_element (voiced.begin(), voiced.begin() + (long) voiced.size() / 2, voiced.end());
        const float target = voiced[voiced.size() / 2];
        // per window: how far from the singer's typical level (smoothed over ~0.75 s), only where there is singing
        std::vector<AutoPoint> pts;
        float held = 0.0f, last = 1000.0f;
        for (size_t k = 0; k < db.size(); ++k)
        {
            float avg = 0; int c = 0;
            for (size_t j = k > 1 ? k - 2 : 0; j <= juce::jmin (db.size() - 1, k + 2); ++j) if (db[j] > loud - 30.0f) { avg += db[j]; ++c; }   // ~1.25 s: it rides phrases, not syllables
            if (c > 0) held = juce::jlimit (-range, range, 0.7f * (target - avg / (float) c));   // most of the way, not all: it stays natural
            if (std::abs (held - last) >= 0.8f)
            {
                pts.push_back ({ (double) k * 0.25 + 0.125, std::round (held * 10.0f) / 10.0f });
                last = held;
            }
        }
        if (pts.empty()) return "Your singing is already very even - nothing to ride.";
        e.setAutomation (track, AutoParam::Volume, pts);
        return "Vocal ride: " + juce::String ((int) pts.size()) + " moves, up to " + juce::String (range, 0) + " dB - quiet phrases up, loud ones down. See the Volume line.";
    }

    class Editor : public juce::Component, private juce::Timer
    {
    public:
        explicit Editor (AudioEngine& e) : engine (e)
        {
            const AutoParam ps[] = { AutoParam::Volume, AutoParam::Pan, AutoParam::Room };
            for (int i = 0; i < 3; ++i)
            {
                auto* b = paramButtons.add (new juce::TextButton (paramName (ps[i]).toUpperCase()));
                b->setWantsKeyboardFocus (false);
                b->onClick = [this, i] { param = (AutoParam) i; selectedPoint = -1; updateButtons(); repaint(); };
                addAndMakeVisible (b);
            }
            write.setTooltip ("Press Play, then hold the mouse on a track's line and move it up and down: SpasiX writes your moves (like riding a fader).");
            addAndMakeVisible (write);
            power.setToggleState (engine.isAutomationOn(), juce::dontSendNotification);
            power.setTooltip ("Switch all automation off / on - hear the difference.");
            power.onClick = [this] { engine.setAutomationOn (power.getToggleState()); repaint(); };
            addAndMakeVisible (power);
            ride.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
            ride.setTooltip ("Like a sound engineer's hand on the vocal fader through the whole song: the quiet phrases come up, the loud ones go down "
                             "(up to 4 dB, the breaths are left alone). Works before the compressor has to.");
            ride.onClick = [this] { rideNow(); };
            addAndMakeVisible (ride);
            ending.setTooltip ("The classic ballad ending: the reverb opens up over the last notes of the selected track (or of the vocal).");
            ending.onClick = [this] { bigEnding(); };
            addAndMakeVisible (ending);
            clear.onClick = [this] { if (selectedTrack >= 0) { pushUndo(); engine.setAutomation (selectedTrack, param, {}); info.setText ("Cleared " + paramName (param) + " on " + trackName (selectedTrack) + ".", juce::dontSendNotification); repaint(); } };
            clear.setTooltip ("Removes this line (on the selected track): the track goes back to its fader / pan / reverb.");
            addAndMakeVisible (clear);
            undo.onClick = [this] { undoLast(); };
            addAndMakeVisible (undo);
            info.setFont (Theme::font (12.5f));
            info.setColour (juce::Label::textColourId, Theme::textDim);
            addAndMakeVisible (info);
            updateButtons();
            startTimerHz (30);
        }

        void refresh()
        {
            const int take = engine.getSelectedTake();
            numTracks = take >= 0 && take < engine.getTakes().size() ? juce::jmin ((int) engine.getTakes()[take].trackFiles.size(), (int) AudioEngine::maxTracks) : 0;
            if (selectedTrack >= numTracks) selectedTrack = numTracks > 0 ? 0 : -1;
            if (selectedTrack < 0 && numTracks > 0) selectedTrack = 0;
            buildOverviews();
            info.setText (numTracks == 0 ? juce::String ("Open a take - its tracks show here.")
                                         : "Click a line: new point.  Drag: move it.  Double-click a point: remove.  'Record my moves': press Play and move a line with the mouse.",
                          juce::dontSendNotification);
            repaint();
        }

        void visibilityChanged() override { if (isVisible()) refresh(); }

        void paint (juce::Graphics& g) override
        {
            const auto area = body.toFloat();
            g.setColour (Theme::bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (area, 8.0f);
            if (numTracks == 0) return;
            const double len = juce::jmax (1.0, engine.getLengthSec());
            // ruler
            g.setFont (Theme::font (10.5f));
            const double step = len > 240 ? 30 : len > 90 ? 10 : len > 30 ? 5 : 1;
            for (double s = 0; s <= len; s += step)
            {
                const float x = xOf (s);
                g.setColour (Theme::line.withAlpha (0.5f));
                g.drawVerticalLine ((int) x, ruler.getY() + 12.0f, area.getBottom());
                g.setColour (Theme::textDim);
                g.drawText (juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2), (int) x + 2, ruler.getY(), 40, 12, juce::Justification::left);
            }
            const auto colours = std::array<juce::Colour, 4> { Theme::gold, Theme::cyan, Theme::magenta, Theme::green };
            const auto lineCol = param == AutoParam::Volume ? Theme::gold : param == AutoParam::Pan ? Theme::cyan : Theme::violet.brighter (0.3f);
            for (int t = 0; t < numTracks; ++t)
            {
                const auto row = rowOf (t).toFloat();
                g.setColour (t == selectedTrack ? Theme::panelHi : Theme::bg1);
                g.fillRect (row.reduced (0, 1));
                // the track's sound, faint, so you see where the phrases are
                if (t < (int) overviews.size() && ! overviews[(size_t) t].empty())
                {
                    const auto& ov = overviews[(size_t) t];
                    g.setColour (colours[(size_t) t % 4].withAlpha (0.18f));
                    const float mid = row.getCentreY(), h = row.getHeight() * 0.45f;
                    for (size_t k = 0; k < ov.size(); ++k)
                    {
                        const float x = area.getX() + 110 + (area.getWidth() - 110) * (float) k / (float) ov.size();
                        g.drawVerticalLine ((int) x, mid - h * ov[k], mid + h * ov[k]);
                    }
                }
                g.setColour (t == selectedTrack ? Theme::text : Theme::textDim);
                g.setFont (Theme::font (12.0f, true));
                g.drawText (trackName (t), juce::Rectangle<float> (row.getX() + 6, row.getY(), 100, row.getHeight()), juce::Justification::centredLeft, true);
                // the line
                const auto pts = engine.getAutomation (t, param);
                const auto s = engine.getTrackSettings (t);
                const float base = neutral (param, s);
                juce::Path p;
                auto yOf = [&] (float v) { return row.getBottom() - 4 - (row.getHeight() - 8) * toNorm (param, v); };
                if (pts.empty())
                {
                    g.setColour (lineCol.withAlpha (0.35f));
                    const float y = yOf (base);
                    g.drawLine (area.getX() + 110, y, area.getRight(), y, 1.0f);
                }
                else
                {
                    p.startNewSubPath (area.getX() + 110, yOf (pts.front().v));
                    for (auto& pt : pts) p.lineTo (xOf (pt.t), yOf (pt.v));
                    p.lineTo (area.getRight(), yOf (pts.back().v));
                    g.setColour (engine.isAutomationOn() ? lineCol : Theme::textDim);
                    g.strokePath (p, juce::PathStrokeType (2.0f));
                    for (int k = 0; k < (int) pts.size(); ++k)
                    {
                        const bool sel = t == selectedTrack && k == selectedPoint;
                        g.setColour (sel ? Theme::text : lineCol);
                        const float rad = sel ? 5.5f : 4.0f;
                        g.fillEllipse (xOf (pts[(size_t) k].t) - rad, yOf (pts[(size_t) k].v) - rad, rad * 2, rad * 2);
                    }
                }
                g.setColour (Theme::line);
                g.drawHorizontalLine ((int) row.getBottom(), area.getX(), area.getRight());
            }
            // playhead
            const float px = xOf (engine.getPositionSec());
            g.setColour (Theme::gold);
            g.drawLine (px, ruler.getY(), px, area.getBottom(), 1.5f);
            if (writing)
            {
                g.setColour (Theme::red);
                g.setFont (Theme::font (12.0f, true));
                g.drawText ("RECORDING YOUR MOVES", body.reduced (8).withHeight (16), juce::Justification::topRight);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto top = r.removeFromTop (30);
            for (auto* b : paramButtons) { b->setBounds (top.removeFromLeft (130).reduced (0, 2)); top.removeFromLeft (6); }
            top.removeFromLeft (8);
            write.setBounds (top.removeFromLeft (180));
            ride.setBounds (top.removeFromLeft (190).reduced (0, 2));
            top.removeFromLeft (6);
            ending.setBounds (top.removeFromLeft (150).reduced (0, 2));
            top.removeFromLeft (6);
            clear.setBounds (top.removeFromLeft (110).reduced (0, 2));
            top.removeFromLeft (6);
            undo.setBounds (top.removeFromLeft (80).reduced (0, 2));
            power.setBounds (top.removeFromRight (150));
            r.removeFromTop (4);
            info.setBounds (r.removeFromBottom (20));
            r.removeFromBottom (4);
            body = r;
            ruler = r.withHeight (16);
        }

        // ---------------------------------------------------------- mouse
        void mouseDown (const juce::MouseEvent& e) override
        {
            const int t = trackAt (e.position.y);
            if (t < 0)
            {
                if (ruler.contains (e.getPosition()) && e.position.x > body.getX() + 110) engine.setPositionSec (timeOf (e.position.x));
                return;
            }
            selectedTrack = t;
            const bool playing = engine.getState() == AudioEngine::State::Playing;
            if (write.getToggleState() && playing)
            {
                pushUndo();
                writing = true;
                writeAt (e.position.y);
                return;
            }
            if (e.position.x < body.getX() + 110) { repaint(); return; }
            selectedPoint = pointAt (t, e.position);
            if (e.mods.isPopupMenu()) { menu (t); return; }
            pushUndo();
            if (selectedPoint < 0)
            {
                // a new point on the line where you clicked
                auto pts = engine.getAutomation (t, param);
                const AutoPoint np { timeOf (e.position.x), valueAt (t, e.position.y) };
                pts.push_back (np);
                std::sort (pts.begin(), pts.end(), [] (const AutoPoint& a, const AutoPoint& b) { return a.t < b.t; });
                engine.setAutomation (t, param, pts);
                for (int k = 0; k < (int) pts.size(); ++k) if (std::abs (pts[(size_t) k].t - np.t) < 1e-9) selectedPoint = k;
            }
            showPoint();
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (writing) { writeAt (e.position.y); return; }
            if (selectedTrack < 0 || selectedPoint < 0) return;
            auto pts = engine.getAutomation (selectedTrack, param);
            if (selectedPoint >= (int) pts.size()) return;
            const double lo = selectedPoint > 0 ? pts[(size_t) selectedPoint - 1].t + 0.01 : 0.0;
            const double hi = selectedPoint + 1 < (int) pts.size() ? pts[(size_t) selectedPoint + 1].t - 0.01 : engine.getLengthSec();
            pts[(size_t) selectedPoint] = { juce::jlimit (lo, juce::jmax (lo, hi), timeOf (e.position.x)), valueAt (selectedTrack, e.position.y) };
            engine.setAutomation (selectedTrack, param, pts);
            showPoint();
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (writing) { writing = false; info.setText ("Your moves are written on " + trackName (selectedTrack) + ". Play it back - drag any point to fine-tune.", juce::dontSendNotification); repaint(); }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int t = trackAt (e.position.y);
            if (t < 0) return;
            const int k = pointAt (t, e.position);
            if (k < 0) return;
            pushUndo();
            auto pts = engine.getAutomation (t, param);
            pts.erase (pts.begin() + k);
            engine.setAutomation (t, param, pts);
            selectedPoint = -1;
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && selectedTrack >= 0 && selectedPoint >= 0)
            {
                pushUndo();
                auto pts = engine.getAutomation (selectedTrack, param);
                if (selectedPoint < (int) pts.size()) pts.erase (pts.begin() + selectedPoint);
                engine.setAutomation (selectedTrack, param, pts);
                selectedPoint = -1;
                repaint();
                return true;
            }
            if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) { undoLast(); return true; }
            return false;
        }

    private:
        juce::String trackName (int t) const
        {
            const int take = engine.getSelectedTake();
            if (take < 0 || take >= engine.getTakes().size()) return {};
            const auto& tk = engine.getTakes().getReference (take);
            return t < tk.trackNames.size() ? tk.trackNames[t] : "Track " + juce::String (t + 1);
        }

        float xOf (double sec) const
        {
            const double len = juce::jmax (1.0, engine.getLengthSec());
            return (float) body.getX() + 110.0f + (float) ((body.getWidth() - 110) * juce::jlimit (0.0, 1.0, sec / len));
        }
        double timeOf (float x) const
        {
            const double len = juce::jmax (1.0, engine.getLengthSec());
            return juce::jlimit (0.0, len, (double) (x - body.getX() - 110.0f) / juce::jmax (1, body.getWidth() - 110) * len);
        }
        juce::Rectangle<int> rowOf (int t) const
        {
            // the track you work on gets a tall row (precise moves); the others share the rest
            auto a = body.withTrimmedTop (18);
            if (numTracks <= 0) return {};
            const int even = a.getHeight() / numTracks;
            const int big = numTracks == 1 ? a.getHeight() : juce::jmin (a.getHeight() * 45 / 100, juce::jmax (even, 120));
            const int small = numTracks == 1 ? 0 : juce::jmax (20, (a.getHeight() - big) / (numTracks - 1));
            int y = a.getY();
            for (int k = 0; k < t; ++k) y += k == selectedTrack ? big : small;
            const int h = t == selectedTrack ? big : small;
            return { a.getX(), y, a.getWidth(), juce::jmax (0, juce::jmin (h, a.getBottom() - y)) };
        }
        int trackAt (float y) const
        {
            for (int t = 0; t < numTracks; ++t) { const auto r = rowOf (t); if (y >= r.getY() && y < r.getBottom()) return t; }
            return -1;
        }
        float valueAt (int t, float y) const
        {
            const auto row = rowOf (t).toFloat();
            return fromNorm (param, (row.getBottom() - 4 - y) / juce::jmax (1.0f, row.getHeight() - 8));
        }
        int pointAt (int t, juce::Point<float> p) const
        {
            const auto pts = engine.getAutomation (t, param);
            const auto row = rowOf (t).toFloat();
            for (int k = 0; k < (int) pts.size(); ++k)
            {
                const float y = row.getBottom() - 4 - (row.getHeight() - 8) * toNorm (param, pts[(size_t) k].v);
                if (juce::Point<float> (xOf (pts[(size_t) k].t), y).getDistanceFrom (p) < 8.0f) return k;
            }
            return -1;
        }

        /** While the song plays: what you do with the mouse becomes the line (the last 80 ms are replaced). */
        void writeAt (float y)
        {
            if (selectedTrack < 0) return;
            const double now = engine.getPositionSec();
            auto pts = engine.getAutomation (selectedTrack, param);
            pts.erase (std::remove_if (pts.begin(), pts.end(), [&] (const AutoPoint& p) { return p.t > lastWrite && p.t <= now + 0.001 && lastWrite >= 0; }), pts.end());
            const float v = valueAt (selectedTrack, y);
            if (pts.empty() || std::abs (pts.back().v - v) > 0.05f || now - pts.back().t > 0.25) pts.push_back ({ now, v });
            engine.setAutomation (selectedTrack, param, pts);
            lastWrite = now;
        }

        void showPoint()
        {
            if (selectedTrack < 0 || selectedPoint < 0) return;
            const auto pts = engine.getAutomation (selectedTrack, param);
            if (selectedPoint >= (int) pts.size()) return;
            const auto& p = pts[(size_t) selectedPoint];
            info.setText (trackName (selectedTrack) + "  " + paramName (param) + " at " + juce::String ((int) p.t / 60) + ":" + juce::String (std::fmod (p.t, 60.0), 1).paddedLeft ('0', 4)
                          + "  =  " + valueText (param, p.v) + "     (double-click or Delete removes it)", juce::dontSendNotification);
        }

        void menu (int t)
        {
            juce::PopupMenu m;
            m.addItem (1, "Remove this point", selectedPoint >= 0);
            m.addItem (2, "Clear the whole " + paramName (param) + " line of " + trackName (t));
            m.addItem (3, "Flatten: back to the fader / pan / reverb");
            juce::Component::SafePointer<Editor> safe (this);
            const int k = selectedPoint;
            m.showMenuAsync (juce::PopupMenu::Options(), [safe, t, k] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                safe->pushUndo();
                auto pts = safe->engine.getAutomation (t, safe->param);
                if (r == 1 && k >= 0 && k < (int) pts.size()) pts.erase (pts.begin() + k);
                else if (r == 2 || r == 3) pts.clear();
                safe->engine.setAutomation (t, safe->param, pts);
                safe->selectedPoint = -1;
                safe->repaint();
            });
        }

        void rideNow()
        {
            int vocal = -1;
            const int take = engine.getSelectedTake();
            if (take >= 0 && take < engine.getTakes().size())
            {
                const auto& tk = engine.getTakes().getReference (take);
                if (selectedTrack >= 0 && selectedTrack < tk.sources.size() && (spasix::SourceType) tk.sources[selectedTrack] == spasix::SourceType::Vocal) vocal = selectedTrack;
                for (int i = 0; i < tk.sources.size() && vocal < 0; ++i) if ((spasix::SourceType) tk.sources[i] == spasix::SourceType::Vocal) vocal = i;
                if (vocal < 0) vocal = selectedTrack;
            }
            if (vocal < 0) return;
            pushUndo();
            const auto msg = rideVocal (engine, vocal);
            param = AutoParam::Volume;
            selectedTrack = vocal;
            updateButtons();
            info.setText (msg, juce::dontSendNotification);
            repaint();
        }

        void bigEnding()
        {
            if (selectedTrack < 0) return;
            const double len = engine.getLengthSec();
            if (len < 8) return;
            pushUndo();
            const auto s = engine.getTrackSettings (selectedTrack);
            const float from = juce::jmax (0.05f, s.roomSend);
            engine.setAutomation (selectedTrack, AutoParam::Room, { { len - 6.0, from }, { len - 3.0, juce::jmin (0.6f, from + 0.25f) } });
            param = AutoParam::Room;
            updateButtons();
            info.setText ("The reverb opens up on the last notes of " + trackName (selectedTrack) + " (one shared room is on). Play the ending.", juce::dontSendNotification);
            repaint();
        }

        void pushUndo()
        {
            AudioEngine::AutoLanes snap;
            for (int t = 0; t < numTracks; ++t)
                for (int p = 0; p < numAutoParams; ++p) snap[(size_t) t][(size_t) p] = engine.getAutomation (t, (AutoParam) p);
            history.push_back (std::move (snap));
            if (history.size() > 40) history.erase (history.begin());
        }
        void undoLast()
        {
            if (history.empty()) return;
            const auto snap = history.back();
            history.pop_back();
            for (int t = 0; t < numTracks; ++t)
                for (int p = 0; p < numAutoParams; ++p) engine.setAutomation (t, (AutoParam) p, snap[(size_t) t][(size_t) p]);
            selectedPoint = -1;
            info.setText ("Undone.", juce::dontSendNotification);
            repaint();
        }

        void updateButtons()
        {
            for (int i = 0; i < paramButtons.size(); ++i)
            {
                const bool on = i == (int) param;
                const auto c = i == 0 ? Theme::gold.darker (0.3f) : i == 1 ? Theme::cyan.darker (0.4f) : Theme::violet.darker (0.2f);
                paramButtons[i]->setColour (juce::TextButton::buttonColourId, on ? c : Theme::bg1);
                paramButtons[i]->setColour (juce::TextButton::textColourOffId, on ? Theme::textOn (c) : Theme::text);
            }
        }

        void buildOverviews()
        {
            overviews.assign ((size_t) numTracks, {});
            for (int t = 0; t < numTracks; ++t)
            {
                const auto* b = engine.getLoadedTrack (t);
                if (b == nullptr || b->getNumSamples() == 0) continue;
                const int bins = 600, n = b->getNumSamples(), per = juce::jmax (1, n / bins);
                auto& ov = overviews[(size_t) t];
                ov.assign ((size_t) bins, 0.0f);
                float mx = 1.0e-6f;
                for (int k = 0; k < bins; ++k)
                {
                    float pk = 0;
                    for (int i = k * per; i < juce::jmin (n, (k + 1) * per); i += 16) pk = juce::jmax (pk, std::abs (b->getSample (0, i)));
                    ov[(size_t) k] = pk;
                    mx = juce::jmax (mx, pk);
                }
                for (auto& v : ov) v /= mx;
            }
        }

        void timerCallback() override
        {
            {
                // another take opened: its own lines
                const int take = engine.getSelectedTake();
                const int num = take >= 0 && take < engine.getTakes().size() ? engine.getTakes()[take].number : -1;
                if (num != lastTake && isShowing()) { lastTake = num; refresh(); }
            }
            const bool playing = engine.getState() == AudioEngine::State::Playing;
            if (playing || wasPlaying) repaint (body);
            wasPlaying = playing;
            if (writing && playing) writeAt ((float) getMouseXYRelative().y);
            if (! playing) { lastWrite = -1.0; if (writing) writing = false; }
        }

        AudioEngine& engine;
        AutoParam param = AutoParam::Volume;
        juce::OwnedArray<juce::TextButton> paramButtons;
        juce::ToggleButton write { "Record my moves" }, power { "Automation ON" };
        juce::TextButton ride { "AI: ride the vocal" }, ending { "Big ending" }, clear { "Clear line" }, undo { "Undo" };
        juce::Label info;
        juce::Rectangle<int> body, ruler;
        int numTracks = 0, selectedTrack = -1, selectedPoint = -1;
        bool writing = false, wasPlaying = false;
        double lastWrite = -1.0;
        int lastTake = -2;
        std::vector<std::vector<float>> overviews;
        std::vector<AudioEngine::AutoLanes> history;
    };
}
