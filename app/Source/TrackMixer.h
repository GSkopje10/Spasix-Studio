#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** The simple, separate controls for each recorded track on the Master page:
    Volume, Reverb and Tone for the vocal and for the guitar - plus the AI balance switch. */
class TrackMixer : public juce::Component, private juce::Timer
{
public:
    explicit TrackMixer (AudioEngine& e) : engine (e)
    {
        balance.setToggleState (engine.isBalanceOn(), juce::dontSendNotification);
        balance.setTooltip ("Keeps the vocal and guitar in balance through the whole song: quiet words come up, loud ones go down, "
                            "and the guitar dips 1.5 dB while you sing. Hear it with AFTER, compare with BEFORE. Switch it off any time.");
        balance.onClick = [this] { engine.setBalanceOn (balance.getToggleState()); };
        addAndMakeVisible (balance);
        startTimerHz (4);
    }

    // ---- rack helpers (a track's chain as explicit modules)
    static std::vector<spasix::ModuleSettings> rackOf (AudioEngine& e, int t)
    {
        const auto s = e.getTrackSettings (t);
        return s.inserts.empty() ? spasix::toRack (s).inserts : s.inserts;
    }

    static void setRack (AudioEngine& e, int t, const std::vector<spasix::ModuleSettings>& rack)
    {
        auto s = e.getTrackSettings (t);
        if (s.inserts.empty()) s = spasix::toRack (s);
        s.inserts = rack;
        if (s.chainName.empty()) s.chainName = "Custom";
        e.setTrackSettings (t, s);
    }

    static float reverbOf (AudioEngine& e, int t)
    {
        for (auto& m : rackOf (e, t)) if (m.type == spasix::ModuleType::Reverb && ! m.bypass) return m.mix;
        return 0.0f;
    }

    static void setReverb (AudioEngine& e, int t, float mix)
    {
        auto rack = rackOf (e, t);
        auto it = std::find_if (rack.begin(), rack.end(), [] (const spasix::ModuleSettings& m) { return m.type == spasix::ModuleType::Reverb; });
        if (it == rack.end())
        {
            if (mix <= 0.001f) return;
            spasix::ModuleSettings m;
            m.type = spasix::ModuleType::Reverb; m.label = "Reverb";
            m.reverb.roomSize = 0.72f; m.reverb.damping = 0.6f; m.reverb.preDelayMs = 50;
            rack.push_back (m);
            it = rack.end() - 1;
        }
        it->bypass = mix <= 0.001f;
        it->mix = juce::jlimit (0.0f, 0.6f, mix);
        it->outputDb = -20.0f * std::log10 (1.0f - it->mix);
        setRack (e, t, rack);
    }

    /** -1 dark / warm ... +1 bright / airy, as one "Tone" EQ at the start of the chain. */
    static float toneOf (AudioEngine& e, int t)
    {
        for (auto& m : rackOf (e, t)) if (m.type == spasix::ModuleType::EQ && m.label == "Tone") return m.bands[1].gainDb / 4.0f;
        return 0.0f;
    }

    static void setTone (AudioEngine& e, int t, float tone)
    {
        auto rack = rackOf (e, t);
        auto it = std::find_if (rack.begin(), rack.end(), [] (const spasix::ModuleSettings& m) { return m.type == spasix::ModuleType::EQ && m.label == "Tone"; });
        if (it == rack.end())
        {
            if (std::abs (tone) < 0.01f) return;
            spasix::ModuleSettings m;
            m.type = spasix::ModuleType::EQ; m.label = "Tone";
            rack.insert (rack.begin(), m);
            it = rack.begin();
        }
        const float db = juce::jlimit (-1.0f, 1.0f, tone) * 4.0f;   // up to +-4 dB tilt
        it->bands[0] = { std::abs (db) > 0.05f, spasix::EqBand::LowShelf, 220.0f, -db * 0.6f, 0.7f };
        it->bands[1] = { std::abs (db) > 0.05f, spasix::EqBand::HighShelf, 4500.0f, db, 0.7f };
        it->bypass = false;
        setRack (e, t, rack);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        balance.setBounds (r.removeFromTop (26));
        r.removeFromTop (6);
        for (auto* row : rows)
        {
            row->setBounds (r.removeFromTop (rowHeight));
            r.removeFromTop (4);
        }
    }

    int preferredHeight() const { return 32 + juce::jmax (1, rows.size()) * (rowHeight + 4); }

private:
    static constexpr int rowHeight = 58;

    struct Row : public juce::Component
    {
        Row (AudioEngine& e, int track) : engine (e), t (track)
        {
            auto setup = [this] (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix, std::function<void()> onChange)
            {
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 18);
                s.setRange (lo, hi, step);
                s.setTextValueSuffix (suffix);
                s.onValueChange = std::move (onChange);
                addAndMakeVisible (s);
            };
            setup (volume, -24.0, 12.0, 0.5, " dB", [this]
            {
                auto s = engine.getTrackSettings (t); s.faderDb = (float) volume.getValue(); engine.setTrackSettings (t, s);
            });
            volume.setDoubleClickReturnValue (true, 0.0);
            setup (reverb, 0.0, 40.0, 1.0, " %", [this] { setReverb (engine, t, (float) reverb.getValue() / 100.0f); });
            setup (tone, -100.0, 100.0, 1.0, "", [this] { setTone (engine, t, (float) tone.getValue() / 100.0f); });
            tone.setDoubleClickReturnValue (true, 0.0);
            tone.setTooltip ("Left = warmer / darker (less fizz), right = brighter / airier. Double-click = neutral.");
            reverb.setTooltip ("0 = dry, 8-14 % = natural studio, 20 %+ = big and dreamy.");
            for (auto* l : { &volL, &revL, &toneL })
            {
                l->setFont (Theme::font (10.5f, true));
                l->setColour (juce::Label::textColourId, Theme::textDim);
                addAndMakeVisible (l);
            }
            refresh();
        }

        void refresh()
        {
            const auto s = engine.getTrackSettings (t);
            if (! volume.isMouseButtonDown()) volume.setValue (s.faderDb, juce::dontSendNotification);
            if (! reverb.isMouseButtonDown()) reverb.setValue (juce::roundToInt (reverbOf (engine, t) * 100.0f), juce::dontSendNotification);
            if (! tone.isMouseButtonDown()) tone.setValue (juce::roundToInt (toneOf (engine, t) * 100.0f), juce::dontSendNotification);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat();
            g.setColour (Theme::bg1);
            g.fillRoundedRectangle (r, 8.0f);
            auto head = r.reduced (10, 4).removeFromTop (18);
            g.setColour (Theme::text);
            g.setFont (Theme::font (13.5f, true));
            g.drawText (name, head.removeFromLeft (140), juce::Justification::centredLeft, true);
            g.setColour (Theme::gold);
            g.setFont (Theme::font (12.0f, true));
            g.drawText (preset, head, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10, 4);
            r.removeFromTop (20);
            const int w = r.getWidth() / 3;
            auto place = [&] (juce::Label& l, juce::Slider& s)
            {
                auto c = r.removeFromLeft (w).withTrimmedRight (8);
                l.setBounds (c.removeFromLeft (52));
                s.setBounds (c);
            };
            place (volL, volume);
            place (revL, reverb);
            place (toneL, tone);
        }

        AudioEngine& engine;
        int t;
        juce::String name, preset;
        juce::Slider volume, reverb, tone;
        juce::Label volL { {}, "VOLUME" }, revL { {}, "REVERB" }, toneL { {}, "TONE" };
    };

    void timerCallback() override
    {
        balance.setToggleState (engine.isBalanceOn(), juce::dontSendNotification);
        const int sel = engine.getSelectedTake();
        const bool ok = sel >= 0 && sel < engine.getTakes().size();
        const int n = ok ? juce::jmin ((int) AudioEngine::maxTracks, engine.getTakes()[sel].trackFiles.size()) : 0;
        if (n != rows.size() || sel != shownTake)
        {
            shownTake = sel;
            rows.clear();
            for (int t = 0; t < n; ++t) addAndMakeVisible (rows.add (new Row (engine, t)));
            balance.setVisible (n >= 2);
            resized();
            if (onLayoutChange) onLayoutChange();
        }
        for (int t = 0; t < rows.size(); ++t)
        {
            auto* row = rows[t];
            row->name = engine.getTakes()[sel].trackNames[t];
            const auto s = engine.getTrackSettings (t);
            const auto rack = rackOf (engine, t);
            const bool fx = std::any_of (rack.begin(), rack.end(), [] (const spasix::ModuleSettings& m) { return ! m.bypass; });
            row->preset = fx ? (s.chainName.empty() ? juce::String ("effects on") : juce::String (s.chainName)) : juce::String ("dry - no preset");
            row->refresh();
        }
    }

public:
    std::function<void()> onLayoutChange;

private:
    AudioEngine& engine;
    juce::ToggleButton balance { "AI balance: keep vocal and guitar even through the whole song" };
    juce::OwnedArray<Row> rows;
    int shownTake = -2;
};
