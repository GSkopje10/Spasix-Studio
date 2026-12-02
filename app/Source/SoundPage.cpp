#include "SoundPage.h"
#include "Producer.h"
#include "ProEq.h"
#include "ProDynamics.h"
#include "KnobHelp.h"
#include "MixSummary.h"
#include "SettingsIO.h"

#include "spasix/Analysis.h"
#include "spasix/Music.h"
#include "spasix/SongPolish.h"
#include "spasix/ToneMatch.h"

using namespace spasix;

namespace
{
    bool isSongStem (const Stem& st) { return st.group == "song" || st.group == "import" || st.group == "karaoke"; }

    juce::String moduleTitle (const ModuleSettings& m)
    {
        return m.label.empty() ? juce::String (toString (m.type)) : juce::String (m.label);
    }

    juce::Colour moduleColour (ModuleType t)
    {
        switch (t)
        {
            case ModuleType::EQ:         return Theme::cyan;
            case ModuleType::Compressor: return Theme::gold;
            case ModuleType::DeEsser:    return Theme::green;
            case ModuleType::Reverb:     return Theme::violet;
            case ModuleType::Delay:      return Theme::magenta;
            case ModuleType::Saturation: return Theme::amber;
            case ModuleType::Chorus:
            case ModuleType::Doubler:    return Theme::magenta.withAlpha (0.7f);
            case ModuleType::Exciter:    return Theme::gold.withAlpha (0.7f);
            case ModuleType::DynamicEQ:  return Theme::cyan.withAlpha (0.8f);
            case ModuleType::PitchCorrect: return Theme::magenta.withAlpha (0.85f);
            case ModuleType::Phaser:
            case ModuleType::Flanger:    return Theme::violet.withAlpha (0.75f);
            case ModuleType::Widener:    return Theme::cyan;
            case ModuleType::Drive:      return Theme::red;
            case ModuleType::Gate:
            case ModuleType::Limiter:    return Theme::gold.withAlpha (0.75f);
            case ModuleType::Multiband:  return Theme::amber;
            case ModuleType::Bitcrusher:
            case ModuleType::Filter:     return Theme::textDim;
        }
        return Theme::textDim;
    }

    /** Guitar tone in plain numbers: share of energy in lows / mids / highs, and how busy the playing is. */
    struct GuitarTone { float low = 0, mid = 0, high = 0, busy = 0; };

    GuitarTone measureGuitar (const float* x, int n, double fs)
    {
        GuitarTone t;
        juce::IIRFilter lp1, lp2, hp1, hp2;
        lp1.setCoefficients (juce::IIRCoefficients::makeLowPass (fs, 300.0));   lp2.setCoefficients (juce::IIRCoefficients::makeLowPass (fs, 300.0));
        hp1.setCoefficients (juce::IIRCoefficients::makeHighPass (fs, 2500.0)); hp2.setCoefficients (juce::IIRCoefficients::makeHighPass (fs, 2500.0));
        double all = 0, lo = 0, hi = 0;
        const int block = juce::jmax (1, (int) (fs * 0.023));
        int frames = 0, onsets = 0;
        double blockE = 0, prev = 0;
        for (int i = 0; i < n; ++i)
        {
            const float l = lp2.processSingleSampleRaw (lp1.processSingleSampleRaw (x[i]));
            const float h = hp2.processSingleSampleRaw (hp1.processSingleSampleRaw (x[i]));
            all += (double) x[i] * x[i]; lo += (double) l * l; hi += (double) h * h;
            blockE += (double) x[i] * x[i];
            if ((i + 1) % block == 0)
            {
                const double rms = std::sqrt (blockE / block);
                if (rms > 0.003) { ++frames; if (rms > prev * 1.6) ++onsets; }
                prev = rms; blockE = 0;
            }
        }
        if (all <= 0) return t;
        t.low = (float) (lo / all); t.high = (float) (hi / all); t.mid = juce::jmax (0.0f, 1.0f - t.low - t.high);
        t.busy = frames > 0 ? (float) onsets / (float) frames : 0.0f;
        return t;
    }
}

// ======================================================================= track card

class SoundPage::TrackCard : public juce::Component, public juce::DragAndDropTarget, public juce::SettableTooltipClient, private juce::Timer
{
public:
    TrackCard (SoundPage& p, TrackRef r) : ref (r), page (p)
    {
        startTimerHz (24);   // the level meter: which track is sounding right now
        notes.setTooltip ("Your notes on this track: how you play it, the idea, the feel. Saved with the take and sent with 'For Claude: report'.");
        notes.onClick = [this] { editNotes(); };
        addAndMakeVisible (notes);
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
        volume.setRange (-30.0, 12.0, 0.1);
        volume.setTextValueSuffix (" dB");
        volume.setDoubleClickReturnValue (true, 0.0);
        volume.setValue (page.volumeOf (ref), juce::dontSendNotification);
        volume.onValueChange = [this] { page.setVolume (ref, (float) volume.getValue()); };
        mute.setClickingTogglesState (true);
        mute.setToggleState (page.mutedOf (ref), juce::dontSendNotification);
        mute.setColour (juce::TextButton::buttonOnColourId, Theme::red.darker (0.3f));
        mute.onClick = [this] { page.setMuted (ref, mute.getToggleState()); };
        addAndMakeVisible (volume);
        addAndMakeVisible (mute);
        reverb.setSliderStyle (juce::Slider::LinearHorizontal);
        reverb.setTextBoxStyle (juce::Slider::TextBoxRight, false, 52, 20);
        reverb.setRange (0.0, 40.0, 1.0);
        reverb.setTextValueSuffix (" %");
        reverb.setColour (juce::Slider::trackColourId, Theme::violet);
        reverb.setTooltip ("How much reverb on this track. 0 = dry, 8-14 % = natural studio, 20 %+ = big and dreamy.");
        reverb.onValueChange = [this] { page.setReverbAmount (ref, (float) reverb.getValue() / 100.0f); };
        for (auto* l : { &volLabel, &revLabel })
        {
            l->setFont (Theme::font (11.0f, true));
            l->setColour (juce::Label::textColourId, Theme::textDim);
            addAndMakeVisible (l);
        }
        addAndMakeVisible (reverb);
        fxOn.setClickingTogglesState (true);
        fxOn.setColour (juce::TextButton::buttonOnColourId, Theme::green.darker (0.35f));
        fxOn.setColour (juce::TextButton::buttonColourId, Theme::bg1);
        fxOn.setTooltip ("One click: this track's preset ON (AFTER) or OFF (BEFORE, dry) - hear what it does while it plays.");
        fxOn.onClick = [this] { page.setFxOn (ref, fxOn.getToggleState()); refresh(); };
        addAndMakeVisible (fxOn);
        refresh();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (2);
        const bool sel = page.selectedTrack() == ref;
        g.setColour (sel ? Theme::violet.withAlpha (0.22f) : Theme::bg1);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (hover ? Theme::gold : sel ? Theme::violet : Theme::line);
        g.drawRoundedRectangle (r, 10.0f, hover ? 2.5f : 1.2f);

        if (compact())
        {
            // one row: meter | name + instrument | the preset in use | on/off | volume | reverb | mute
            chipRects.clear();
            {
                // a level meter: lights up while this track sounds
                auto m = meterArea;
                g.setColour (Theme::bg0.withAlpha (0.6f));
                g.fillRoundedRectangle (m, 3.0f);
                const float db = juce::Decibels::gainToDecibels (meter, -60.0f);
                const float f = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
                g.setColour (db > -3.0f ? Theme::red : db > -18.0f ? Theme::green : Theme::green.withAlpha (0.7f));
                g.fillRoundedRectangle (m.withTrimmedTop (m.getHeight() * (1.0f - f)), 3.0f);
            }
            auto na = nameArea;
            const bool twoLines = na.getHeight() >= 40.0f && ref.track >= 0;
            g.setColour (sel ? Theme::text : Theme::text.withAlpha (0.85f));
            g.setFont (Theme::font (15.0f, true));
            g.drawFittedText (page.nameOf (ref), (twoLines ? na.removeFromTop (na.getHeight() * 0.55f) : na).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
            if (twoLines)
            {
                // the instrument you set up for this track (saved with the take) - click to change it
                instrumentArea = na;
                g.setColour (Theme::cyan);
                g.setFont (Theme::font (11.5f, true));
                g.drawFittedText (juce::String (spasix::toString (page.sourceOf (ref))) + juce::String (juce::CharPointer_UTF8 (" \xe2\x96\xbe")),
                                  na.toNearestInt(), juce::Justification::topLeft, 1, 0.75f);
            }
            else instrumentArea = {};
            if (page.editable (ref))
            {
                const auto preset = page.rackNameOf (ref);
                const bool has = ! page.rackOf (ref).empty();
                const bool on = has && page.fxOnOf (ref);
                const auto text = ! has ? juce::String ("NO PRESET - dry")
                                        : (on ? juce::String ("PRESET:  ") : juce::String ("OFF:  ")) + (preset.isNotEmpty() ? preset : juce::String ("Custom effects"));
                auto pill = pillArea.reduced (0, 3);
                g.setColour ((on ? Theme::gold : Theme::textDim).withAlpha (on ? 0.22f : 0.1f));
                g.fillRoundedRectangle (pill, 8.0f);
                g.setColour (on ? Theme::gold : Theme::textDim);
                g.drawRoundedRectangle (pill, 8.0f, on ? 1.6f : 1.0f);
                g.setFont (Theme::font (13.5f, true));
                g.drawText (hover ? juce::String ("Drop here") : text, pill.reduced (10, 0), juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (12.0f));
                g.drawText ("AI part - volume only", pillArea, juce::Justification::centredLeft, true);
            }
            return;
        }

        auto inner = r.reduced (14, 8);
        auto top = inner.removeFromTop (26);
        top.removeFromRight (fxOn.isVisible() ? 140.0f : 0.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (16.0f, true));
        const auto name = page.nameOf (ref);
        const float nameW = juce::jmin (top.getWidth() * 0.35f, 30.0f + (float) name.length() * 9.5f);
        g.drawText (name, top.removeFromLeft (nameW), juce::Justification::centredLeft, true);
        if (page.editable (ref))
        {
            // the preset in use, big and obvious
            const auto preset = page.rackNameOf (ref);
            const bool has = ! page.rackOf (ref).empty();
            const bool on = has && page.fxOnOf (ref);
            auto pill = top.withTrimmedLeft (6).withTrimmedRight (6);
            const auto text = ! has ? juce::String ("NO PRESET  -  dry, as recorded")
                                    : (on ? juce::String ("PRESET:  ") : juce::String ("PRESET OFF:  ")) + (preset.isNotEmpty() ? preset : juce::String ("Custom effects"));
            pill = pill.withWidth (juce::jmin (pill.getWidth(), 40.0f + (float) text.length() * 8.2f));
            g.setColour ((! has ? Theme::textDim : on ? Theme::gold : Theme::textDim).withAlpha (on ? 0.22f : 0.1f));
            g.fillRoundedRectangle (pill, 8.0f);
            g.setColour (! has ? Theme::textDim : on ? Theme::gold : Theme::textDim);
            g.drawRoundedRectangle (pill, 8.0f, on ? 1.6f : 1.0f);
            g.setFont (Theme::font (14.0f, true));
            g.drawText (text, pill.reduced (10, 0), juce::Justification::centredLeft, true);
        }
        else
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (12.0f));
            g.drawText (page.subtitleOf (ref), top, juce::Justification::centredLeft, true);
        }

        inner.removeFromTop (4);
        auto chips = inner.removeFromTop (22);
        if (page.editable (ref))
        {
            const auto rack = page.rackOf (ref);
            if (rack.empty())
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (12.5f));
                g.drawText (hover ? "Drop here" : "No effects - drag a preset or effect here", chips, juce::Justification::centredLeft);
            }
            float x = chips.getX();
            chipRects.clear();
            for (auto& m : rack)
            {
                const auto t = moduleTitle (m);
                const float w = juce::jmin (130.0f, 18.0f + (float) t.length() * 6.6f);
                if (x + w > chips.getRight()) { g.setColour (Theme::textDim); g.drawText ("...", juce::Rectangle<float> (x, chips.getY(), 20, chips.getHeight()), juce::Justification::centredLeft); break; }
                auto c = juce::Rectangle<float> (x, chips.getY(), w, chips.getHeight());
                g.setColour (moduleColour (m.type).withAlpha (m.bypass ? 0.08f : 0.25f));
                g.fillRoundedRectangle (c, 6.0f);
                g.setColour (m.bypass ? Theme::textDim : Theme::text);
                g.setFont (Theme::font (11.5f, true));
                g.drawText (t, c, juce::Justification::centred, true);
                if (m.bypass)
                {
                    g.setColour (Theme::red.withAlpha (0.7f));
                    g.drawLine (c.getX() + 6, c.getCentreY(), c.getRight() - 6, c.getCentreY(), 1.5f);
                }
                chipRects.push_back (c);
                x += w + 5;
            }
        }
        else
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (12.5f));
            g.drawText ("AI part - set its volume here", chips, juce::Justification::centredLeft);
        }
    }

    bool compact() const { return getHeight() < 90; }

    void resized() override
    {
        if (compact())
        {
            auto r = getLocalBounds().reduced (12, 6);
            const bool fx = page.editable (ref);
            meterArea = r.removeFromLeft (8).toFloat().reduced (0, 2);
            r.removeFromLeft (8);
            nameArea = r.removeFromLeft (juce::jmin (210, r.getWidth() / 5)).toFloat();
            r.removeFromLeft (6);
            mute.setBounds (r.removeFromRight (34).withSizeKeepingCentre (34, 26));
            r.removeFromRight (6);
            notes.setVisible (ref.track >= 0);
            if (ref.track >= 0) { notes.setBounds (r.removeFromRight (78).withSizeKeepingCentre (78, 26)); r.removeFromRight (8); }
            reverb.setVisible (fx); revLabel.setVisible (fx);
            if (fx)
            {
                auto rv = r.removeFromRight (r.getWidth() * 22 / 100);
                revLabel.setBounds (rv.removeFromLeft (56));
                reverb.setBounds (rv.withSizeKeepingCentre (rv.getWidth(), 26));
                r.removeFromRight (8);
            }
            auto vol = r.removeFromRight (r.getWidth() * 30 / 100);
            volLabel.setBounds (vol.removeFromLeft (56));
            volume.setBounds (vol.withSizeKeepingCentre (vol.getWidth(), 26));
            r.removeFromRight (8);
            if (fxOn.isVisible()) { fxOn.setBounds (r.removeFromRight (112).withSizeKeepingCentre (112, 26)); r.removeFromRight (8); }
            pillArea = r.toFloat();
            return;
        }
        auto r = getLocalBounds().reduced (14, 8);
        fxOn.setBounds (r.getRight() - 130, r.getY() + 1, 130, 26);
        auto bottom = r.removeFromBottom (26);
        mute.setBounds (bottom.removeFromRight (34));
        bottom.removeFromRight (6);
        notes.setVisible (ref.track >= 0);
        if (ref.track >= 0) { notes.setBounds (bottom.removeFromRight (78)); bottom.removeFromRight (8); }
        const bool fx = page.editable (ref);
        reverb.setVisible (fx); revLabel.setVisible (fx);
        if (fx)
        {
            auto rv = bottom.removeFromRight (bottom.getWidth() * 2 / 5);
            revLabel.setBounds (rv.removeFromLeft (58));
            reverb.setBounds (rv);
            bottom.removeFromRight (12);
        }
        volLabel.setBounds (bottom.removeFromLeft (58));
        volume.setBounds (bottom);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        page.select (ref);
        if (! instrumentArea.isEmpty() && instrumentArea.contains (e.position) && ref.track >= 0)
        {
            // what instrument this track is: the presets and the AI go by it
            juce::PopupMenu m;
            m.addSectionHeader ("What is on this track?");
            const auto now = page.sourceOf (ref);
            int id = 1;
            for (auto k : spasix::allSourceTypes)
                m.addItem (id++, k == spasix::SourceType::Generic ? "Other instrument" : spasix::toString (k), true, k == now);
            juce::Component::SafePointer<TrackCard> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (instrumentArea.toNearestInt())), [safe] (int r)
            {
                if (safe == nullptr || r <= 0 || r > (int) std::size (spasix::allSourceTypes)) return;
                safe->page.engine.setTrackSource (safe->page.engine.getSelectedTake(), safe->ref.track, spasix::allSourceTypes[r - 1]);
                safe->repaint();
            });
            return;
        }
        for (size_t i = 0; i < chipRects.size(); ++i)
            if (chipRects[i].contains (e.position)) { page.toggleModule (ref, (int) i); break; }   // click a chip: that effect on / off
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        bool overChip = false;
        for (auto& c : chipRects) overChip |= c.contains (e.position);
        setMouseCursor (overChip ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        setTooltip (overChip ? "Click to switch this effect on / off" : juce::String());
    }

    bool isInterestedInDragSource (const SourceDetails& d) override { return page.editable (ref) && page.entryFromDrag (d.description) != nullptr; }
    void itemDragEnter (const SourceDetails&) override { hover = true; repaint(); }
    void itemDragExit (const SourceDetails&) override  { hover = false; repaint(); }
    void itemDropped (const SourceDetails& d) override
    {
        hover = false;
        if (auto* e = page.entryFromDrag (d.description))
        {
            const auto entry = *e;
            page.select (ref);
            page.applyEntry (ref, entry);
        }
        repaint();
    }

    juce::String notesText() const
    {
        const int sel = page.engine.getSelectedTake();
        if (sel < 0 || sel >= page.engine.getTakes().size() || ref.track < 0) return {};
        const auto& t = page.engine.getTakes().getReference (sel);
        return ref.track < t.notes.size() ? t.notes[ref.track] : juce::String();
    }

    void editNotes()
    {
        const int sel = page.engine.getSelectedTake();
        if (sel < 0 || ref.track < 0) return;
        auto* w = new juce::AlertWindow ("Notes - " + page.nameOf (ref),
                                         "How is it played? What's the idea, the feel, anything to remember?\n"
                                         "e.g. 'fingerpicked, capo 3, soft verses, strumming in the chorus - wants to sound warm and close'",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("notes", notesText(), {});
        if (auto* ed = w->getTextEditor ("notes"))
        {
            ed->setMultiLine (true, true);
            ed->setReturnKeyStartsNewLine (true);
            ed->setSize (560, 160);
        }
        w->addButton ("Save", 1);
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<TrackCard> safe (this);
        const int track = ref.track;
        auto* eng = &page.engine;
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, sel, track, eng] (int r)
        {
            if (r != 1) return;
            eng->setTrackNotes (sel, track, w->getTextEditorContents ("notes").trim());
            if (safe != nullptr) safe->refresh();
        }), true);
    }

    void refresh()
    {
        {
            const auto n = notesText();
            notes.setButtonText (n.isEmpty() ? "+ Notes" : juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x8e Notes")));
            notes.setColour (juce::TextButton::buttonColourId, n.isEmpty() ? Theme::bg1 : Theme::cyan.darker (0.5f));
            if (n.isNotEmpty()) notes.setTooltip ("Your notes: " + n);
        }
        volume.setValue (page.volumeOf (ref), juce::dontSendNotification);
        mute.setToggleState (page.mutedOf (ref), juce::dontSendNotification);
        if (page.editable (ref) && ! reverb.isMouseButtonDown())
            reverb.setValue (juce::roundToInt (page.reverbAmountOf (ref) * 100.0f), juce::dontSendNotification);
        const bool has = page.editable (ref) && ! page.rackOf (ref).empty();
        if (fxOn.isVisible() != has) { fxOn.setVisible (has); resized(); }
        fxOn.setToggleState (has && page.fxOnOf (ref), juce::dontSendNotification);
        fxOn.setButtonText (fxOn.getToggleState() ? "PRESET ON" : "PRESET OFF");
        repaint();
    }

    TrackRef ref;

private:
    SoundPage& page;
    juce::Slider volume, reverb;
    juce::Label volLabel { {}, "VOLUME" }, revLabel { {}, "REVERB" };
    juce::TextButton mute { "M" }, fxOn { "PRESET ON" }, notes { "+ Notes" };
    std::vector<juce::Rectangle<float>> chipRects;
    juce::Rectangle<float> nameArea, pillArea, instrumentArea, meterArea;   // compact layout
    float meter = 0.0f;
    void timerCallback() override
    {
        const float pk = ref.track >= 0 && ref.track < AudioEngine::maxTracks && page.engine.getState() == AudioEngine::State::Playing
                             ? page.engine.getTrackOutPeak (ref.track) : 0.0f;
        const float next = juce::jmax (pk, meter * 0.85f);
        if (std::abs (next - meter) > 0.002f || (meter > 0 && next == 0)) { meter = next < 0.001f ? 0.0f : next; if (compact()) repaint (meterArea.toNearestInt().expanded (2)); }
    }
    bool hover = false;
};

// ======================================================================= module card

class SoundPage::ModuleCard : public juce::Component
{
public:
    struct KnobDef
    {
        juce::String caption;
        double min, max, step;
        juce::String suffix;
        std::function<double (const ModuleSettings&)> get;
        std::function<void (ModuleSettings&, double)> set;
        double skewMid = 0;
    };

    ModuleCard (const ModuleSettings& m, std::function<void (const ModuleSettings&)> commitFn, std::function<void()> removeFn)
        : value (m), commit (std::move (commitFn)), remove (std::move (removeFn))
    {
        on.setToggleState (! m.bypass, juce::dontSendNotification);
        on.onClick = [this] { value.bypass = ! on.getToggleState(); commit (value); if (proEq) proEq->setValue (value); repaint(); };
        on.setTooltip ("Switch just this effect on / off while the song plays - hear exactly what it does.");
        removeButton.onClick = [this] { if (remove) remove(); };
        removeButton.setTooltip ("Remove this effect");
        addAndMakeVisible (on);
        addAndMakeVisible (removeButton);

        for (auto& d : defsFor (m))
        {
            auto* k = knobs.add (new Knob (d.caption, d.min, d.max, d.get (value), d.suffix, d.step));
            k->slider.setTooltip (KnobHelp::forEffect (m.type, d.caption));   // what it does to your song, with an example
            if (d.skewMid > 0) k->slider.setSkewFactorFromMidPoint (d.skewMid);
            k->setValueSilently (d.get (value));
            const auto setter = d.set;
            k->onChange = [this, setter] (double v) { setter (value, v); commit (value); };
            addAndMakeVisible (k);
        }
    }

    /** The pro screens: the EQ you see, the dynamics graphs (they need to know the track and where the effect sits). */
    void attach (AudioEngine& engine, int track, int moduleIndex)
    {
        if (track < 0) return;
        if (value.type == ModuleType::EQ)
        {
            proEq = std::make_unique<ProEqView> (engine, track, value, [this] (const ModuleSettings& m)
            {
                value = m; commit (value);
                if (bigEq != nullptr) if (auto* v = dynamic_cast<ProEqView*> (bigEq->getContentComponent())) v->setValue (m);
            });
            proEq->onOpenBig = [this, &engine, track] { openBigEq (engine, track); };
            addAndMakeVisible (*proEq);
        }
        else if (value.type == ModuleType::Compressor || value.type == ModuleType::Limiter || value.type == ModuleType::DeEsser || value.type == ModuleType::Multiband)
        {
            graph = std::make_unique<DynamicsGraph> (engine, track, moduleIndex, [this] { return value; });
            addAndMakeVisible (*graph);
        }
        if (value.type == ModuleType::DeEsser)
        {
            listen.setToggleState (value.listen, juce::dontSendNotification);
            listen.setTooltip ("Hear ONLY the 's', 'sh' and 't' sounds the de-esser works on - find the right frequency, then switch it off.");
            listen.onClick = [this] { value.listen = listen.getToggleState(); commit (value); };
            addAndMakeVisible (listen);
        }
        resized();
    }

    /** The Pro EQ in its own big window (like FabFilter's panel) - in sync with the small one on the card. */
    void openBigEq (AudioEngine& engine, int track)
    {
        if (bigEq != nullptr) { bigEq->toFront (true); return; }
        struct Win : public juce::DocumentWindow
        {
            Win (const juce::String& t, std::function<void()> closeFn) : DocumentWindow (t, Theme::bg1, DocumentWindow::closeButton), onClose (std::move (closeFn)) {}
            void closeButtonPressed() override { if (onClose) onClose(); }
            std::function<void()> onClose;
        };
        juce::Component::SafePointer<ModuleCard> safe (this);
        auto* w = new Win ("SpasiX Pro EQ  -  " + engine.getTakes()[juce::jmax (0, engine.getSelectedTake())].trackNames[track], [safe]
        {
            if (safe != nullptr) juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->bigEq = nullptr; });
        });
        auto* view = new ProEqView (engine, track, value, [safe] (const ModuleSettings& m)
        {
            if (safe == nullptr) return;
            safe->value = m; safe->commit (safe->value);
            if (safe->proEq) safe->proEq->setValue (m);
        });
        view->setBigButtonVisible (false);
        view->setSize (1180, 620);
        w->setUsingNativeTitleBar (true);
        w->setContentOwned (view, true);
        w->setResizable (true, true);
        w->setResizeLimits (700, 380, 3000, 2000);
        w->centreWithSize (w->getWidth(), w->getHeight());
        w->setVisible (true);
        bigEq.reset (w);
    }

    int preferredWidth() const { return proEq || graph ? 4000 : 30 + juce::jmax (2, knobs.size()) * 86; }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (3);
        g.setColour (Theme::bg1);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (moduleColour (value.type).withAlpha (value.bypass ? 0.3f : 0.9f));
        g.fillRoundedRectangle (r.withHeight (4.0f), 2.0f);
        auto titleRow = r.reduced (12, 6).removeFromTop (22).withTrimmedLeft (34).withTrimmedRight (30);
        auto badge = titleRow.removeFromRight (44).reduced (0, 2);
        g.setColour (value.bypass ? Theme::textDim : Theme::text);
        g.setFont (Theme::font (13.5f, true));
        g.drawText (moduleTitle (value), titleRow, juce::Justification::centredLeft, true);
        g.setColour ((value.bypass ? Theme::red : Theme::green).withAlpha (0.25f));
        g.fillRoundedRectangle (badge, 5.0f);
        g.setColour (value.bypass ? Theme::red.brighter (0.3f) : Theme::green);
        g.setFont (Theme::font (11.0f, true));
        g.drawText (value.bypass ? "OFF" : "ON", badge, juce::Justification::centred);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 8);
        auto top = r.removeFromTop (22);
        on.setBounds (top.removeFromLeft (30));
        removeButton.setBounds (top.removeFromRight (28));
        r.removeFromTop (4);
        if (proEq) { proEq->setBounds (r); return; }
        if (listen.isVisible()) listen.setBounds (top.removeFromRight (260).reduced (8, 0));
        const int n = knobs.size();
        if (n > 0)
        {
            // one row: every knob full size (a narrower row when a graph shares the space)
            const int kh = graph ? juce::jmin (r.getHeight() / 2, 118) : juce::jmin (r.getHeight(), 130);
            const int kw = juce::jmin (graph ? 120 : 4000, r.getWidth() / n);
            for (int i = 0; i < n; ++i) knobs[i]->setBounds (r.getX() + i * kw, r.getY(), kw, kh);
            r.removeFromTop (kh + 4);
        }
        if (graph) graph->setBounds (r);
    }

    static std::vector<KnobDef> defsFor (const ModuleSettings& m)
    {
        std::vector<KnobDef> d;
        switch (m.type)
        {
            case ModuleType::EQ:
                return d;   // the Pro EQ screen: points you drag on the live picture of the sound
            case ModuleType::Multiband:
                d.push_back ({ "Low / mid split", 60, 800, 1, " Hz", [] (const ModuleSettings& s) { return (double) s.mbLowHz; }, [] (ModuleSettings& s, double v) { s.mbLowHz = (float) v; }, 200 });
                d.push_back ({ "Mid / high split", 1000, 10000, 10, " Hz", [] (const ModuleSettings& s) { return (double) s.mbHighHz; }, [] (ModuleSettings& s, double v) { s.mbHighHz = (float) v; }, 3000 });
                for (int k = 0; k < 3; ++k)
                {
                    const juce::String nm = k == 0 ? "Low" : k == 1 ? "Mid" : "High";
                    d.push_back ({ nm + " threshold", -50, 0, 0.5, " dB", [k] (const ModuleSettings& s) { return (double) s.mb[(size_t) k].thresholdDb; }, [k] (ModuleSettings& s, double v) { s.mb[(size_t) k].thresholdDb = (float) v; } });
                    d.push_back ({ nm + " ratio", 1, 8, 0.1, ":1", [k] (const ModuleSettings& s) { return (double) s.mb[(size_t) k].ratio; }, [k] (ModuleSettings& s, double v) { s.mb[(size_t) k].ratio = (float) v; } });
                    d.push_back ({ nm + " level", -12, 12, 0.1, " dB", [k] (const ModuleSettings& s) { return (double) s.mbGainDb[(size_t) k]; }, [k] (ModuleSettings& s, double v) { s.mbGainDb[(size_t) k] = (float) v; } });
                }
                break;
            case ModuleType::Compressor:
                d.push_back ({ "Threshold", -50, 0, 0.5, " dB", [] (const ModuleSettings& s) { return (double) s.comp.thresholdDb; }, [] (ModuleSettings& s, double v) { s.comp.thresholdDb = (float) v; } });
                d.push_back ({ "Ratio", 1, 10, 0.1, ":1", [] (const ModuleSettings& s) { return (double) s.comp.ratio; }, [] (ModuleSettings& s, double v) { s.comp.ratio = (float) v; } });
                d.push_back ({ "Attack", 0.5, 80, 0.5, " ms", [] (const ModuleSettings& s) { return (double) s.comp.attackMs; }, [] (ModuleSettings& s, double v) { s.comp.attackMs = (float) v; } });
                d.push_back ({ "Release", 20, 500, 1, " ms", [] (const ModuleSettings& s) { return (double) s.comp.releaseMs; }, [] (ModuleSettings& s, double v) { s.comp.releaseMs = (float) v; } });
                d.push_back ({ "Makeup", 0, 15, 0.1, " dB", [] (const ModuleSettings& s) { return (double) s.comp.makeupDb; }, [] (ModuleSettings& s, double v) { s.comp.makeupDb = (float) v; } });
                break;
            case ModuleType::DeEsser:
                d.push_back ({ "Frequency", 2000, 12000, 10, " Hz", [] (const ModuleSettings& s) { return (double) s.deEss.frequencyHz; }, [] (ModuleSettings& s, double v) { s.deEss.frequencyHz = (float) v; } });
                d.push_back ({ "Threshold", -50, 0, 0.5, " dB", [] (const ModuleSettings& s) { return (double) s.deEss.thresholdDb; }, [] (ModuleSettings& s, double v) { s.deEss.thresholdDb = (float) v; } });
                d.push_back ({ "Max cut", 0, 15, 0.1, " dB", [] (const ModuleSettings& s) { return (double) s.deEss.maxReductionDb; }, [] (ModuleSettings& s, double v) { s.deEss.maxReductionDb = (float) v; } });
                break;
            case ModuleType::Reverb:
                d.push_back ({ "Amount", 0, 60, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                d.push_back ({ "Size", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.reverb.roomSize * 100.0; }, [] (ModuleSettings& s, double v) { s.reverb.roomSize = (float) v / 100.0f; } });
                d.push_back ({ "Darkness", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.reverb.damping * 100.0; }, [] (ModuleSettings& s, double v) { s.reverb.damping = (float) v / 100.0f; } });
                d.push_back ({ "Pre-delay", 0, 150, 1, " ms", [] (const ModuleSettings& s) { return (double) s.reverb.preDelayMs; }, [] (ModuleSettings& s, double v) { s.reverb.preDelayMs = (float) v; } });
                d.push_back ({ "Distance", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.reverb.distance * 100.0; }, [] (ModuleSettings& s, double v) { s.reverb.distance = (float) v / 100.0f; } });
                d.push_back ({ "Bass decay", 30, 150, 1, " %", [] (const ModuleSettings& s) { return (double) s.reverb.bassDecay * 100.0; }, [] (ModuleSettings& s, double v) { s.reverb.bassDecay = (float) v / 100.0f; } });
                d.push_back ({ "Movement", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.reverb.movement * 100.0; }, [] (ModuleSettings& s, double v) { s.reverb.movement = (float) v / 100.0f; } });
                d.push_back ({ "Low cut", 20, 600, 1, " Hz", [] (const ModuleSettings& s) { return (double) s.reverb.lowCutHz; }, [] (ModuleSettings& s, double v) { s.reverb.lowCutHz = (float) v; } });
                break;
            case ModuleType::Delay:
                d.push_back ({ "Amount", 0, 60, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                d.push_back ({ "Time", 20, 1500, 1, " ms", [] (const ModuleSettings& s) { return (double) s.delayMs; }, [] (ModuleSettings& s, double v) { s.delayMs = (float) v; s.delayBeats = 0; } });
                d.push_back ({ "Feedback", 0, 90, 1, " %", [] (const ModuleSettings& s) { return (double) s.feedback * 100.0; }, [] (ModuleSettings& s, double v) { s.feedback = (float) v / 100.0f; } });
                d.push_back ({ "Duck while singing", 0, 18, 1, " dB", [] (const ModuleSettings& s) { return (double) s.duckDb; }, [] (ModuleSettings& s, double v) { s.duckDb = (float) v; } });
                break;
            case ModuleType::Saturation:
            case ModuleType::Exciter:
                d.push_back ({ "Drive", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.drive * 100.0; }, [] (ModuleSettings& s, double v) { s.drive = (float) v / 100.0f; } });
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Chorus:
                d.push_back ({ "Rate", 0.05, 5, 0.01, " Hz", [] (const ModuleSettings& s) { return (double) s.rateHz; }, [] (ModuleSettings& s, double v) { s.rateHz = (float) v; } });
                d.push_back ({ "Depth", 0.5, 10, 0.1, " ms", [] (const ModuleSettings& s) { return (double) s.depthMs; }, [] (ModuleSettings& s, double v) { s.depthMs = (float) v; } });
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Doubler:
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Filter:
                d.push_back ({ "Frequency", 20, 20000, 1, " Hz", [] (const ModuleSettings& s) { return (double) s.freqHz; }, [] (ModuleSettings& s, double v) { s.freqHz = (float) v; }, 1000 });
                d.push_back ({ "Resonance", 0.3, 4, 0.01, "", [] (const ModuleSettings& s) { return (double) s.resonance; }, [] (ModuleSettings& s, double v) { s.resonance = (float) v; } });
                break;
            case ModuleType::Phaser:
                d.push_back ({ "Rate", 0.02, 5, 0.01, " Hz", [] (const ModuleSettings& s) { return (double) s.rateHz; }, [] (ModuleSettings& s, double v) { s.rateHz = (float) v; } });
                d.push_back ({ "Resonance", 0, 85, 1, " %", [] (const ModuleSettings& s) { return (double) s.feedback * 100.0; }, [] (ModuleSettings& s, double v) { s.feedback = (float) v / 100.0f; } });
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Flanger:
                d.push_back ({ "Rate", 0.02, 5, 0.01, " Hz", [] (const ModuleSettings& s) { return (double) s.rateHz; }, [] (ModuleSettings& s, double v) { s.rateHz = (float) v; } });
                d.push_back ({ "Depth", 0.2, 5, 0.1, " ms", [] (const ModuleSettings& s) { return (double) s.depthMs; }, [] (ModuleSettings& s, double v) { s.depthMs = (float) v; } });
                d.push_back ({ "Feedback", 0, 90, 1, " %", [] (const ModuleSettings& s) { return (double) s.feedback * 100.0; }, [] (ModuleSettings& s, double v) { s.feedback = (float) v / 100.0f; } });
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Widener:
                d.push_back ({ "Width", 0, 250, 1, " %", [] (const ModuleSettings& s) { return (double) s.width * 100.0; }, [] (ModuleSettings& s, double v) { s.width = (float) v / 100.0f; } });
                break;
            case ModuleType::Drive:
                d.push_back ({ "Drive", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.drive * 100.0; }, [] (ModuleSettings& s, double v) { s.drive = (float) v / 100.0f; } });
                d.push_back ({ "Tone", 1500, 16000, 1, " Hz", [] (const ModuleSettings& s) { return (double) s.freqHz; }, [] (ModuleSettings& s, double v) { s.freqHz = (float) v; }, 5000 });
                d.push_back ({ "Mix", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.mix * 100.0; }, [] (ModuleSettings& s, double v) { s.mix = (float) v / 100.0f; } });
                break;
            case ModuleType::Gate:
                d.push_back ({ "Threshold", -80, -10, 0.5, " dB", [] (const ModuleSettings& s) { return (double) s.gate.thresholdDb; }, [] (ModuleSettings& s, double v) { s.gate.thresholdDb = (float) v; } });
                d.push_back ({ "Range", 0, 60, 0.5, " dB", [] (const ModuleSettings& s) { return (double) s.gate.rangeDb; }, [] (ModuleSettings& s, double v) { s.gate.rangeDb = (float) v; } });
                break;
            case ModuleType::Limiter:
                d.push_back ({ "Ceiling", -12, 0, 0.1, " dB", [] (const ModuleSettings& s) { return (double) s.ceilingDb; }, [] (ModuleSettings& s, double v) { s.ceilingDb = (float) v; } });
                break;
            case ModuleType::PitchCorrect:
                d.push_back ({ "Amount", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.tuneAmount * 100.0; }, [] (ModuleSettings& s, double v) { s.tuneAmount = (float) v / 100.0f; } });
                d.push_back ({ "Natural (slow)", 0, 100, 1, " %", [] (const ModuleSettings& s) { return (double) s.tuneSpeed * 100.0; }, [] (ModuleSettings& s, double v) { s.tuneSpeed = (float) v / 100.0f; } });
                d.push_back ({ "Key (-1 any)", -1, 11, 1, "", [] (const ModuleSettings& s) { return (double) s.tuneKey; }, [] (ModuleSettings& s, double v) { s.tuneKey = (int) v; } });
                break;
            case ModuleType::DynamicEQ:
                d.push_back ({ "Frequency", 80, 12000, 1, " Hz", [] (const ModuleSettings& s) { return (double) s.freqHz; }, [] (ModuleSettings& s, double v) { s.freqHz = (float) v; }, 1000 });
                d.push_back ({ "Width (Q)", 0.5, 6, 0.01, "", [] (const ModuleSettings& s) { return (double) s.resonance; }, [] (ModuleSettings& s, double v) { s.resonance = (float) v; } });
                d.push_back ({ "Threshold", -60, 0, 0.5, " dB", [] (const ModuleSettings& s) { return (double) s.deEss.thresholdDb; }, [] (ModuleSettings& s, double v) { s.deEss.thresholdDb = (float) v; } });
                d.push_back ({ "Max cut", 0, 12, 0.1, " dB", [] (const ModuleSettings& s) { return (double) s.deEss.maxReductionDb; }, [] (ModuleSettings& s, double v) { s.deEss.maxReductionDb = (float) v; } });
                break;
            case ModuleType::Bitcrusher:
                d.push_back ({ "Bits", 2, 16, 1, "", [] (const ModuleSettings& s) { return (double) s.bits; }, [] (ModuleSettings& s, double v) { s.bits = (float) v; } });
                break;
        }
        d.push_back ({ "Output", -12, 12, 0.1, " dB", [] (const ModuleSettings& s) { return (double) s.outputDb; }, [] (ModuleSettings& s, double v) { s.outputDb = (float) v; } });
        return d;
    }

    ModuleSettings value;

private:
    std::function<void (const ModuleSettings&)> commit;
    std::function<void()> remove;
    juce::ToggleButton on;
    juce::TextButton removeButton { "X" };
    juce::OwnedArray<Knob> knobs;
    std::unique_ptr<juce::DocumentWindow> bigEq;   // the big Pro EQ window (its view only reaches the card through a SafePointer)
    std::unique_ptr<ProEqView> proEq;
    std::unique_ptr<DynamicsGraph> graph;
    juce::ToggleButton listen { "Listen to the 's' sounds only" };
};

// ======================================================================= page

SoundPage::SoundPage (AudioEngine& e) : engine (e)
{
    timeline.setEditable (true);
    timeline.setLaneHeightRange (30.0f, 70.0f);   // compact here: the tracks and effects below need the room
    playButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    playButton.onClick = [this] { engine.startPlayback(); };
    stopButton.onClick = [this] { engine.stop(); };
    original.onClick = [this] { setListen (Listen::Original); };
    improved.onClick = [this] { setListen (Listen::Improved); };
    mastered.onClick = [this] { setListen (Listen::Mastered); };
    original.setTooltip ("BEFORE: exactly as recorded / imported - no presets, no effects.");
    improved.setTooltip ("AFTER: with the presets and effects on your tracks.");
    mastered.setTooltip ("AFTER + MASTER: presets, effects and mastering - exactly how the export will sound.");

    for (auto* l : { &listenInfo, &status, &rackTitle, &emptyText, &browserHint })
    {
        l->setFont (Theme::font (13.5f));
        l->setColour (juce::Label::textColourId, Theme::text);
        l->setJustificationType (juce::Justification::centredLeft);
    }
    status.setFont (Theme::font (14.0f, true));
    rackTitle.setFont (Theme::font (13.0f, true));
    rackTitle.setColour (juce::Label::textColourId, Theme::textDim);
    browserHint.setColour (juce::Label::textColourId, Theme::textDim);
    browserHint.setFont (Theme::font (12.5f));
    browserHint.setJustificationType (juce::Justification::topLeft);
    browserHint.setText ("Drag a preset or effect onto a track - or select a track and click one.", juce::dontSendNotification);
    summary.setFont (Theme::font (13.0f));
    summary.setJustificationType (juce::Justification::topLeft);
    summary.setMinimumHorizontalScale (0.85f);
    bleedToggle.setTooltip ("Your vocal mic also hears the guitar. SpasiX uses the guitar line to take it back out, so the vocal track is just your voice "
                            "and the guitar track is just the guitar. Recordings stay untouched - BEFORE always plays them as recorded.");
    bleedToggle.onClick = [this]
    {
        engine.setBleedCancel (bleedToggle.getToggleState());
        setStatus (bleedToggle.getToggleState() ? "Guitar removed from the vocal mic - press Play and compare with BEFORE." : "Bleed cleaning off: the vocal mic plays as recorded.",
                   bleedToggle.getToggleState() ? Theme::green : Theme::amber);
    };
    emptyText.setJustificationType (juce::Justification::centred);
    emptyText.setFont (Theme::font (16.0f));
    emptyText.setColour (juce::Label::textColourId, Theme::textDim);

    bvButton.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.4f));
    bvButton.setTooltip ("AI sings backing vocals from your own voice, on the parts where they fit (choruses first).");
    bvButton.onClick = [this] { aiBackingVocals(); };
    levelButton.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.6f));
    levelButton.setTooltip ("Sets every track to the studio-standard level: vocal in front (-18 dB average), guitar just under it (-21 dB). Change any fader after.");
    levelButton.onClick = [this] { autoLevel (false); };
    undoLevels.setColour (juce::TextButton::buttonColourId, Theme::amber.darker (0.5f));
    undoLevels.setTooltip ("Puts every volume back to how it was before 'AI: perfect levels'.");
    undoLevels.onClick = [this]
    {
        for (auto& [r, db] : levelUndo) setVolume (r, db);
        levelUndo.clear();
        for (auto* c : cards) c->refresh();
        undoLevels.setVisible (false);
        resized();
        setStatus ("AI levels undone - your volumes are back.", Theme::green);
    };
    addChildComponent (undoLevels);
    cleanButton.setColour (juce::TextButton::buttonColourId, Theme::cyan.darker (0.6f));
    cleanButton.setTooltip ("Removes clicks, short dropouts and background hiss / hum from your recorded tracks - "
                            "without changing your voice or guitar. The untouched originals are kept.");
    cleanButton.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, "Fix cuts and clicks  (the guitar stays in the vocal mic - natural, full voice)");
        m.addItem (2, "Fix cuts + take the guitar out of the vocal mic  (cleaner, but the voice can get thinner)");
        m.addSeparator();
        const bool aiRemoves = Theme::settings() != nullptr && Theme::settings()->getBoolValue ("removeBleed", false);
        m.addItem (3, "AI Producer also takes the guitar out of the vocal mic", true, aiRemoves);
        juce::Component::SafePointer<SoundPage> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&cleanButton), [safe, aiRemoves] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            if (r == 3) { if (auto* p = Theme::settings()) p->setValue ("removeBleed", ! aiRemoves); return; }
            safe->cleanUp (r == 2);
        });
    };
    produceButton.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.15f));
    produceButton.setTooltip ("One click and the AI does the studio work: trims the silence, cleans clicks and hiss, puts your VIP presets on every track "
                              "(fitted to this recording), sets the levels, masters the song and exports it with a dry copy. Everything stays undoable.");
    produceButton.onClick = [this] { if (onProduce) onProduce(); };
    addAndMakeVisible (produceButton);
    restoreButton.setTooltip ("Puts your untouched original recordings back (undo the clean-up).");
    restoreButton.onClick = [this]
    {
        Theme::confirm ("Restore the originals?", "Your recordings go back to exactly how they were recorded (before the clean-up).", "Restore", [this]
        {
            engine.restoreOriginals (engine.getSelectedTake());
            setStatus ("Original recordings restored.", Theme::green);
            resized();
        });
    };
    addChildComponent (cleanButton);
    suggestLabel.setFont (Theme::font (12.0f, true));
    suggestLabel.setColour (juce::Label::textColourId, Theme::magenta);
    addAndMakeVisible (suggestLabel);
    for (auto& b : suggestButtons)
    {
        b.setColour (juce::TextButton::buttonColourId, Theme::magenta.darker (0.6f));
        b.setTooltip ("One click: try this preset on the track (saved as a version - Undo with another preset or the Pool).");
        addChildComponent (b);
    }
    touchLabel.setFont (Theme::font (12.0f, true));
    touchLabel.setColour (juce::Label::textColourId, Theme::gold);
    addAndMakeVisible (touchLabel);
    for (auto* name : { "Gentle Tuning", "Hard Tune (robotic)", "Ping-Pong Echo", "Big Throw Echo", "Cathedral Shine", "Stereo Widener", "Vocal Grit", "Parallel Punch" })
    {
        auto* t = touches.add (new juce::ToggleButton (name));
        for (auto& e : PresetLibrary::effects()) if (e.name == name) t->setTooltip (e.description + "  (Tick: on top of the current sound. Untick: gone again.)");
        const juce::String n (name);
        t->onClick = [this, t, n] { setTouch (n, t->getToggleState()); };
        addAndMakeVisible (t);
    }
    suggestTouches.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
    suggestTouches.setTooltip ("The modern touches that suit your voice: gentle tuning and a ping-pong echo behind the long notes, on top of your sound.");
    suggestTouches.onClick = [this]
    {
        const bool voice = sourceOf (selected) == SourceType::Vocal || sourceOf (selected) == SourceType::BackingVocal;
        for (auto* t : touches)
        {
            const auto n = t->getButtonText();
            const bool want = voice ? (n == "Gentle Tuning" || n == "Ping-Pong Echo") : (n == "Stereo Widener");
            if (t->getToggleState() != want) { t->setToggleState (want, juce::dontSendNotification); setTouch (n, want); }
        }
    };
    addAndMakeVisible (suggestTouches);
    saveProfile.setTooltip ("Saves the whole sound (every track's preset, effects and level) under a name - use it on any song.");
    saveProfile.onClick = [this] { saveProfileAs(); };
    useProfile.setTooltip ("Use one of your saved sounds on this song.");
    useProfile.onClick = [this] { profileMenu(); };
    addAndMakeVisible (saveProfile);
    addAndMakeVisible (useProfile);
    addChildComponent (restoreButton);
    addChildComponent (overlay);
    checkButton.setTooltip ("The AI listens to your take: pitch, timing, level, noise - and tells you what to redo.");
    checkButton.onClick = [this] { if (onAICheck) onAICheck(); };
    mixAssistButton.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
    mixAssistButton.setTooltip ("Listens to every track like a mix engineer: parts fighting for the same frequencies, rumble, mud, harshness, "
                                "levels, everything stacked in the centre - and suggests the fixes, each with the reason. You tick what to apply.");
    mixAssistButton.onClick = [this] { runMixAssistant(); };
    addAndMakeVisible (mixAssistButton);
    importButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
    importButton.onClick = [this] { importSong(); };

    trackView.setViewedComponent (&trackHolder, false);
    trackView.setScrollBarsShown (true, false);
    moduleView.setViewedComponent (&moduleHolder, false);
    moduleView.setScrollBarsShown (false, false);   // one effect at a time, always whole
    pluginsTab.setTooltip ("Your installed VST3 plugins on this track (FabFilter, Waves...) - after its SpasiX effects");
    pluginsTab.setWantsKeyboardFocus (false);
    pluginsTab.onClick = [this] { setProMode (true); };
    spasixMode.setTooltip ("SpasiX's own presets, VIP presets and effects - what the AI uses");
    proMode.setTooltip ("Your installed professional plugins (FabFilter, Ozone, Waves...) with their own panels - kept separate from SpasiX's presets");
    groupsMode.setTooltip ("The whole band at once: every track in its group (vocals, backing vocals, guitars, bass, drums, keys...), "
                           "one fader and glue per group, and ONE shared room. 'AI: organise my session' sets it all up.");
    autoMode.setTooltip ("Make the mix move with the song: volume, pan and reverb of every track over time - draw it, record your moves, "
                         "or let the AI ride the vocal.");
    for (auto* b : { &spasixMode, &proMode, &groupsMode, &autoMode }) { b->setWantsKeyboardFocus (false); addAndMakeVisible (b); }
    addChildComponent (groupMixer);
    addChildComponent (automation);
    autoMode.onClick = [this] { showAutomationPage(); };
    groupsMode.onClick = [this] { showGroupsPage(); };
    spasixMode.onClick = [this] { setProMode (false); };
    proMode.onClick = [this] { setProMode (true); };
    myPluginsButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.15f));
    myPluginsButton.setTooltip ("Your installed plugins (FabFilter, Ozone, Waves...) on the selected track - their own panels, inside SpasiX");
    myPluginsButton.onClick = [this]
    {
        if (! selected.valid() || selected.track < 0) { setStatus ("Click a track first - then its plugins open.", Theme::amber); return; }
        setProMode (true);
    };
    addAndMakeVisible (myPluginsButton);
    addChildComponent (pluginsTab);
    addChildComponent (pluginRack);
    addEffect.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
    addEffect.onClick = [this] { addEffectMenu(); };
    saveVersion.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.55f));
    saveVersion.setTooltip ("Keep the sound you have now (every track's presets, effects and volumes) as a named version - find it in the Pool to load or compare.");
    saveVersion.onClick = [this]
    {
        const int sel = engine.getSelectedTake();
        if (sel < 0) return;
        auto* w = new juce::AlertWindow ("Save as version", "Name this sound - it's saved with today's date. Your recording is never changed.", juce::MessageBoxIconType::QuestionIcon);
        w->addTextEditor ("name", engine.describeCurrentSound(), "Name:");
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, sel] (int res)
        {
            const auto name = w->getTextEditorContents ("name").trim();
            if (res != 1 || name.isEmpty()) return;
            engine.saveVersion (sel, name);
            setStatus ("Saved version '" + name + "' - open the Pool to load it or compare it with others.", Theme::green);
        }), true);
    };
    clearRack.onClick = [this]
    {
        if (! selected.valid() || rackOf (selected).empty()) return;
        Theme::confirm ("Remove all effects?", "Every effect on " + nameOf (selected) + " will be removed. You can add them back from the presets.",
                        "Remove", [this] { setRack (selected, {}, {}); });
    };

    browser.setModel (this);
    browser.setRowHeight (30);
    browser.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    aiButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
    aiButton.onClick = [this] { aiBest(); };
    cubaseButton.onClick = [this] { importCubase(); };

    for (auto* c : std::initializer_list<juce::Component*> { &timeline, &playButton, &stopButton, &original, &improved, &mastered, &listenInfo, &status,
                                                             &levelButton, &bvButton, &checkButton, &importButton, &trackView, &rackTitle, &moduleView, &addEffect, &clearRack, &saveVersion,
                                                             &browser, &aiButton, &cubaseButton, &browserHint, &emptyText, &summary, &bleedToggle })
        addAndMakeVisible (c);
    engine.addChangeListener (this);
    startTimerHz (10);
    setListen (Listen::Improved);
}

SoundPage::~SoundPage() { engine.removeChangeListener (this); }

void SoundPage::setSongMode (bool s)
{
    songMode = s;
    timeline.setSongsOnly (s);
    selected = {};
    rebuildTracks();
    resized();
}

bool SoundPage::hasMaterial() const { return ! trackList().empty(); }

std::vector<SoundPage::TrackRef> SoundPage::trackList() const
{
    std::vector<TrackRef> out;
    const int sel = engine.getSelectedTake();
    if (sel < 0 || sel >= engine.getTakes().size()) return out;
    const auto& take = engine.getTakes().getReference (sel);
    const bool songTake = take.trackFiles.isEmpty();
    if (songTake != songMode) return out;
    for (int t = 0; t < juce::jmin (AudioEngine::maxTracks, take.trackFiles.size()); ++t) out.push_back ({ t, -1 });
    const auto stems = engine.getStems();
    for (int i = 0; i < (int) stems.size(); ++i)
        if (stems[(size_t) i].group != "band") out.push_back ({ -1, i });   // the AI band is retired
    return out;
}

juce::String SoundPage::nameOf (TrackRef r) const
{
    if (r.track >= 0)
    {
        const int sel = engine.getSelectedTake();
        if (sel >= 0 && r.track < engine.getTakes()[sel].trackNames.size()) return engine.getTakes()[sel].trackNames[r.track];
        return "Track " + juce::String (r.track + 1);
    }
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() ? stems[(size_t) r.stem].name : juce::String();   // nothing picked (-1): no name - it crashed here
}

SourceType SoundPage::sourceOf (TrackRef r) const
{
    if (r.track < 0) return SourceType::OneMicCombined;
    const int sel = engine.getSelectedTake();
    if (sel >= 0 && r.track < engine.getTakes()[sel].sources.size()) return (SourceType) engine.getTakes()[sel].sources[r.track];
    // older takes without it saved: read it from the track's name ("Guitar - pickup" is a guitar, not your vocal)
    {
        const auto n = nameOf (r).toLowerCase();
        if (n.contains ("pickup") || n.contains (" di")) return n.contains ("electric") ? SourceType::ElectricGuitarDI : SourceType::AcousticGuitarDI;
        if (n.contains ("guitar")) return n.contains ("electric") ? SourceType::ElectricGuitarMic : SourceType::AcousticGuitarMic;
        if (n.contains ("backing") || n.contains ("harmony")) return SourceType::BackingVocal;
        if (n.contains ("vocal") || n.contains ("voice")) return SourceType::Vocal;
        if (n.contains ("bass")) return SourceType::Bass;
        if (n.contains ("drum") || n.contains ("cajon")) return SourceType::Drums;
        if (n.contains ("piano") || n.contains ("keys")) return SourceType::Keys;
    }
    const auto& s = engine.getSession();
    return r.track < (int) s.tracks.size() ? s.tracks[(size_t) r.track].source : SourceType::Vocal;
}

juce::String SoundPage::subtitleOf (TrackRef r) const
{
    if (! editable (r)) return "AI backing vocal";
    const auto n = rackNameOf (r);
    juce::String kind = r.track >= 0 ? juce::String (toString (sourceOf (r))) : juce::String ("Whole song");
    if (r.stem >= 0 && r.stem < (int) engine.getStems().size() && engine.getStems()[(size_t) r.stem].group == "karaoke") kind = "Backing (YouTube)";
    return kind + (n.isNotEmpty() ? "  -  " + n : juce::String());
}

bool SoundPage::editable (TrackRef r) const
{
    if (r.track >= 0) return true;
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() && isSongStem (stems[(size_t) r.stem]);
}

std::vector<ModuleSettings> SoundPage::rackOf (TrackRef r) const
{
    if (r.track >= 0)
    {
        const auto s = engine.getTrackSettings (r.track);
        const bool flat = ! s.hpfOn && ! s.gateOn && ! s.deEssOn && ! s.compOn && ! s.comp2On && s.lowDb == 0 && s.mudDb == 0 && s.presenceDb == 0
                          && s.airDb == 0 && s.warmth == 0 && s.exciter == 0 && s.doubler == 0 && s.reverbSend == 0 && s.delaySend == 0;
        if (s.inserts.empty() && flat) return {};   // you removed every effect
        return s.inserts.empty() ? toRack (s).inserts : s.inserts;
    }
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() ? stems[(size_t) r.stem].rack : std::vector<ModuleSettings> {};
}

juce::String SoundPage::rackNameOf (TrackRef r) const
{
    if (r.track >= 0) return juce::String (engine.getTrackSettings (r.track).chainName);
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() ? stems[(size_t) r.stem].rackName : juce::String();
}

juce::String SoundPage::editedName (const juce::String& name)
{
    if (name.isEmpty() || name == "Custom" || name.endsWith (" (edited)")) return name;
    return name + " (edited)";
}

void SoundPage::toggleModule (TrackRef r, int index)
{
    auto rack = rackOf (r);
    if (index < 0 || index >= (int) rack.size()) return;
    auto& m = rack[(size_t) index];
    m.bypass = ! m.bypass;
    setRack (r, rack, rackNameOf (r));
    setStatus (moduleTitle (m) + (m.bypass ? " OFF on " : " ON on ") + nameOf (r) + " - listen to the difference.", m.bypass ? Theme::amber : Theme::green);
}

bool SoundPage::fxOnOf (TrackRef r) const
{
    const auto rack = rackOf (r);
    return std::any_of (rack.begin(), rack.end(), [] (const ModuleSettings& m) { return ! m.bypass; });
}

void SoundPage::setFxOn (TrackRef r, bool on)
{
    auto rack = rackOf (r);
    if (rack.empty()) return;
    for (auto& m : rack) m.bypass = ! on;
    setRack (r, rack, rackNameOf (r));
    setStatus (nameOf (r) + (on ? ":  preset ON - " + MixSummary::chain (rack, rackNameOf (r)) : juce::String (":  preset OFF - you hear this track dry")), on ? Theme::green : Theme::amber);
}

float SoundPage::reverbAmountOf (TrackRef r) const
{
    for (auto& m : rackOf (r)) if (m.type == ModuleType::Reverb && ! m.bypass) return m.mix;
    return 0.0f;
}

void SoundPage::setReverbAmount (TrackRef r, float mix)
{
    if (! editable (r)) return;
    auto rack = rackOf (r);
    auto it = std::find_if (rack.begin(), rack.end(), [] (const ModuleSettings& m) { return m.type == ModuleType::Reverb; });
    if (it == rack.end())
    {
        if (mix <= 0.001f) return;
        ModuleSettings m;   // the Vocal Plate
        m.type = ModuleType::Reverb; m.label = "Reverb";
        m.reverb.roomSize = 0.72f; m.reverb.damping = 0.6f; m.reverb.preDelayMs = 50;
        rack.push_back (m);
        it = rack.end() - 1;
    }
    it->bypass = mix <= 0.001f;
    it->mix = juce::jlimit (0.0f, 0.6f, mix);
    it->outputDb = -20.0f * std::log10 (1.0f - it->mix);   // the dry voice stays as loud
    setRack (r, rack, rackNameOf (r).isEmpty() ? juce::String ("Custom") : rackNameOf (r));
}

void SoundPage::setRack (TrackRef r, const std::vector<ModuleSettings>& rack, const juce::String& name)
{
    if (r.track >= 0)
    {
        auto s = engine.getTrackSettings (r.track);
        if (s.inserts.empty()) s = toRack (s);
        s.inserts = rack;
        s.chainName = name.toStdString();
        if (rack.empty())
        {
            // nothing left: switch the basic strip off too, so no hidden effect comes back
            s.reverbSend = 0; s.delaySend = 0; s.hpfOn = false; s.gateOn = false; s.deEssOn = false; s.compOn = false; s.comp2On = false;
            s.lowDb = s.mudDb = s.presenceDb = s.airDb = 0; s.warmth = s.exciter = s.doubler = 0;
        }
        engine.setTrackSettings (r.track, s);
    }
    else if (r.stem >= 0)
    {
        auto stems = engine.getStems();
        if (r.stem >= (int) stems.size()) return;
        auto st = stems[(size_t) r.stem];
        st.rack = rack;
        st.rackName = name;
        engine.setStem (r.stem, st);
    }
    if (listen == Listen::Original && ! rack.empty()) setListen (Listen::Improved);   // hear what you just changed
    for (auto* c : cards) c->repaint();
    if (r == selected) rebuildModules();
}

float SoundPage::volumeOf (TrackRef r) const
{
    if (r.track >= 0) return engine.getTrackSettings (r.track).faderDb;
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() ? stems[(size_t) r.stem].gainDb : 0.0f;
}

void SoundPage::setVolume (TrackRef r, float db)
{
    if (r.track >= 0) { auto s = engine.getTrackSettings (r.track); s.faderDb = db; engine.setTrackSettings (r.track, s); return; }
    auto stems = engine.getStems();
    if (r.stem < 0 || r.stem >= (int) stems.size()) return;
    auto st = stems[(size_t) r.stem]; st.gainDb = db; engine.setStem (r.stem, st);
}

bool SoundPage::mutedOf (TrackRef r) const
{
    if (r.track >= 0) return engine.getTrackSettings (r.track).mute;
    const auto stems = engine.getStems();
    return r.stem >= 0 && r.stem < (int) stems.size() && stems[(size_t) r.stem].mute;
}

void SoundPage::setMuted (TrackRef r, bool m)
{
    if (r.track >= 0) { auto s = engine.getTrackSettings (r.track); s.mute = m; engine.setTrackSettings (r.track, s); return; }
    auto stems = engine.getStems();
    if (r.stem < 0 || r.stem >= (int) stems.size()) return;
    auto st = stems[(size_t) r.stem]; st.mute = m; engine.setStem (r.stem, st);
}

void SoundPage::applyEntry (TrackRef r, const PresetLibrary::Entry& e)
{
    if (! editable (r)) { setStatus ("Pick a track (or the song) first.", Theme::amber); return; }
    auto rack = rackOf (r);
    if (e.isEffect)
    {
        rack.insert (rack.end(), e.settings.inserts.begin(), e.settings.inserts.end());
        setRack (r, rack, rackNameOf (r).isEmpty() ? juce::String ("Custom") : editedName (rackNameOf (r)));
        setStatus (e.name + " added to " + nameOf (r) + ".  Now on it:  " + MixSummary::chain (rack, {}), Theme::green);
        return;
    }
    if (r.track >= 0)
    {
        // the whole preset: chain, sends, low cut - your volume / pan / mute stay
        const auto cur = engine.getTrackSettings (r.track);
        auto s = toRack (e.settings);
        s.faderDb = cur.faderDb; s.pan = cur.pan; s.mute = cur.mute;
        s.chainName = e.name.toStdString();
        engine.setTrackSettings (r.track, s);
        if (r == selected) syncTouches();
        if (listen == Listen::Original) setListen (Listen::Improved);
        for (auto* c : cards) c->repaint();
        if (r == selected) rebuildModules();
    }
    else
    {
        const bool clears = e.group == "For the whole song" && e.settings.inserts.empty();
        setRack (r, clears ? std::vector<ModuleSettings> {} : toStereoRack (e.settings), clears ? juce::String() : e.name);
    }
    juce::String saved;
    if (r.track >= 0 && engine.getSelectedTake() >= 0 && ! batchApplying)
    {
        // every sound you try is kept as a version (Pool > Versions) - named after the presets, dated
        engine.saveVersion (engine.getSelectedTake(), engine.describeCurrentSound(), true);
        saved = "  Saved as a version in the Pool.";
    }
    setStatus ("Added to " + nameOf (r) + ":  " + MixSummary::chain (rackOf (r), e.name) + ".  Press BEFORE / AFTER to compare." + saved, Theme::green);
}

void SoundPage::select (TrackRef r)
{
    selected = r;
    for (auto* c : cards) c->repaint();
    rebuildBrowser();
    rebuildModules();
    syncTouches();
    resized();
    requestSuggestions();
}

const PresetLibrary::Entry* SoundPage::entryFromDrag (const juce::var& d) const
{
    const auto s = d.toString();
    if (! s.startsWith ("entry:")) return nullptr;
    const int i = s.fromFirstOccurrenceOf ("entry:", false, false).getIntValue();
    return i >= 0 && i < (int) entries.size() ? &entries[(size_t) i] : nullptr;
}

void SoundPage::rebuildTracks()
{
    const auto list = trackList();
    bool same = (int) list.size() == cards.size();
    for (int i = 0; same && i < cards.size(); ++i) same = cards[i]->ref == list[(size_t) i];
    if (! same)
    {
        cards.clear();
        for (auto& r : list) trackHolder.addAndMakeVisible (cards.add (new TrackCard (*this, r)));
    }
    else for (auto* c : cards) c->refresh();
    if (! list.empty() && std::find (list.begin(), list.end(), selected) == list.end()) selected = list.front();
    if (list.empty()) selected = {};
    emptyText.setText (songMode ? "Import a song or video to start. It plays exactly as it is until you add something."
                                : "Record a take first - then shape its sound here.", juce::dontSendNotification);
    emptyText.setVisible (list.empty());
    if (! same) { rebuildBrowser(); rebuildModules(); resized(); }
}

void SoundPage::rebuildBrowser()
{
    entries = PresetLibrary::browser (songMode || selected.track < 0, selected.track >= 0 ? sourceOf (selected) : SourceType::OneMicCombined);
    rows.clear();
    juce::String group;
    for (int i = 0; i < (int) entries.size(); ++i)
    {
        const auto& e = entries[(size_t) i];
        const juce::String g = e.group == "Cubase" ? "Your Cubase presets" : e.group == "SpasiX" ? "SpasiX presets" : e.group == "Your sound" ? "Your sound (made for you)" : e.group == "Your signature" ? "Your signature (built from your cover)" : e.group;
        if (g != group) { rows.push_back ({ true, g.toUpperCase(), -1 }); group = g; }
        rows.push_back ({ false, e.name, i });
    }
    browser.updateContent();
    browser.repaint();
}

void SoundPage::rebuildModules()
{
    moduleCards.clear();
    const bool can = selected.valid() && editable (selected);
    rackTitle.setText (can ? "EFFECTS ON " + nameOf (selected).toUpperCase() + "   (in order, top to bottom of the signal)" : juce::String(), juce::dontSendNotification);
    addEffect.setEnabled (can);
    clearRack.setEnabled (can);
    if (! can) { layoutModules(); return; }
    const auto rack = rackOf (selected);
    rackTitle.setText (rack.empty() ? "NO EFFECTS ON " + nameOf (selected).toUpperCase() + "  -  drag a preset or effect onto it, or press + Add effect"
                                    : rackTitle.getText(), juce::dontSendNotification);
    for (int i = 0; i < (int) rack.size(); ++i)
    {
        const TrackRef r = selected;
        auto* card = moduleCards.add (new ModuleCard (rack[(size_t) i],
            [this, r, i] (const ModuleSettings& m)
            {
                auto cur = rackOf (r);
                if (i >= (int) cur.size()) return;
                cur[(size_t) i] = m;
                // a knob turn must not rebuild the cards it lives in: write straight to the engine
                if (r.track >= 0)
                {
                    auto s = engine.getTrackSettings (r.track);
                    if (s.inserts.empty()) s = toRack (s);
                    s.inserts = cur;
                    engine.setTrackSettings (r.track, s);
                }
                else
                {
                    auto stems = engine.getStems();
                    if (r.stem >= (int) stems.size()) return;
                    auto st = stems[(size_t) r.stem]; st.rack = cur; engine.setStem (r.stem, st);
                }
                for (auto* c : cards) c->repaint();
            },
            [this, r, i]
            {
                auto cur = rackOf (r);
                if (i >= (int) cur.size()) return;
                recentlyRemoved.insert (recentlyRemoved.begin(), cur[(size_t) i]);   // so it can be put back
                if (recentlyRemoved.size() > 10) recentlyRemoved.pop_back();
                cur.erase (cur.begin() + i);
                const auto rk = cur;
                juce::MessageManager::callAsync ([this, r, rk] { setRack (r, rk, editedName (rackNameOf (r))); });   // not from inside the card being deleted
            }));
        if (r.track >= 0) card->attach (engine, r.track, i);
        moduleHolder.addAndMakeVisible (card);
    }
    // the effect tabs: "1  Mic clean-up EQ", "2  Leveler"... in the order the signal passes them
    moduleTabs.clear();
    shownModule = juce::jlimit (0, juce::jmax (0, (int) rack.size() - 1), shownModule);
    for (int i = 0; i < (int) rack.size(); ++i)
    {
        auto* b = moduleTabs.add (new juce::TextButton (juce::String (i + 1) + "   " + moduleTitle (rack[(size_t) i]) + (rack[(size_t) i].bypass ? "  (off)" : "")));
        b->setTooltip ("Show this effect's controls");
        b->setWantsKeyboardFocus (false);
        b->onClick = [this, i] { shownModule = i; showPlugins = false; resized(); };
        addAndMakeVisible (b);
    }
    layoutModules();
}

void SoundPage::setProMode (bool pro)
{
    if (pro && (! selected.valid() || selected.track < 0)) { setStatus ("Click a track first - then its plugins open.", Theme::amber); return; }
    showPlugins = pro;
    showGroups = false;
    showAutomation = false;
    // what you see is what you hear: the pro plugins page plays your plugins, the SpasiX page plays SpasiX
    engine.setPluginSound (pro && selected.valid() && selected.track >= 0 && engine.getNumPlugins (selected.track) > 0);
    resized();
}

bool SoundPage::showingProView()
{
    if (showAutomation) return true;   // the automation lines need room too
    if (showGroups || showPlugins || ! selected.valid() || selected.track < 0 || songMode) return false;
    const auto rack = rackOf (selected);
    if (shownModule < 0 || shownModule >= (int) rack.size()) return false;
    const auto t = rack[(size_t) shownModule].type;
    return t == ModuleType::EQ || t == ModuleType::Compressor || t == ModuleType::Limiter || t == ModuleType::DeEsser || t == ModuleType::Multiband;
}

void SoundPage::runMixAssistant()
{
    const int take = engine.getSelectedTake();
    if (take < 0 || take >= engine.getTakes().size() || engine.getTakes()[take].trackFiles.isEmpty())
    {
        setStatus ("Open a take with recorded tracks first.", Theme::amber);
        return;
    }
    engine.stop();
    overlay.start ("AI mix assistant", false, true);
    overlay.setProgress (0.0f, "Listening to every track: who fights with whom, rumble, mud, harshness, levels, placement...");
    juce::Component::SafePointer<SoundPage> safe (this);
    auto* eng = &engine;
    juce::Thread::launch ([safe, eng, take]
    {
        auto list = MixAssistant::analyse (*eng, take);
        juce::MessageManager::callAsync ([safe, list]
        {
            if (safe == nullptr) return;
            safe->overlay.hideNow();
            auto* panel = new MixAssistant::Panel (safe->engine, list, [safe] (const juce::String& msg)
            {
                if (safe == nullptr) return;
                if (msg.isNotEmpty())
                {
                    safe->refreshAfterProducer();
                    safe->setStatus (msg, Theme::green);
                }
                juce::Component* c = juce::Component::getCurrentlyModalComponent();
                if (auto* dw = dynamic_cast<juce::DialogWindow*> (c)) dw->exitModalState (0);
            });
            juce::DialogWindow::LaunchOptions o;
            o.content.setOwned (panel);
            o.dialogTitle = "AI mix assistant";
            o.dialogBackgroundColour = Theme::bg1;
            o.escapeKeyTriggersCloseButton = true;
            o.useNativeTitleBar = true;
            o.resizable = true;
            o.componentToCentreAround = safe.getComponent();
            o.launchAsync();
        });
    });
}

void SoundPage::showAutomationPage()
{
    showAutomation = true;
    showGroups = false;
    showPlugins = false;
    engine.setPluginSound (false);
    automation.refresh();
    resized();
}

void SoundPage::showGroupsPage()
{
    showAutomation = false;
    showGroups = true;
    showPlugins = false;
    engine.setPluginSound (false);
    groupMixer.refresh();
    resized();
}

void SoundPage::layoutModules()
{
    // the plugins tab: your installed VST3s on this track
    const bool pluginsAllowed = selected.valid() && selected.track >= 0 && ! songMode;
    if (! pluginsAllowed) showPlugins = false;
    pluginsTab.setVisible (false);   // the mode buttons on top lead there now
    proMode.setEnabled (pluginsAllowed);
    const bool pro = showPlugins;
    const bool sp = ! pro && ! showGroups && ! showAutomation;
    autoMode.setColour (juce::TextButton::buttonColourId, showAutomation ? Theme::violet.darker (0.1f) : Theme::bg1);
    autoMode.setColour (juce::TextButton::textColourOffId, showAutomation ? Theme::textOn (Theme::violet.darker (0.1f)) : Theme::text);
    automation.setVisible (showAutomation);
    spasixMode.setColour (juce::TextButton::buttonColourId, sp ? Theme::cyan.darker (0.25f) : Theme::bg1);
    spasixMode.setColour (juce::TextButton::textColourOffId, sp ? Theme::textOn (Theme::cyan.darker (0.25f)) : Theme::text);
    groupsMode.setColour (juce::TextButton::buttonColourId, showGroups ? Theme::gold.darker (0.3f) : Theme::bg1);
    groupsMode.setColour (juce::TextButton::textColourOffId, showGroups ? Theme::textOn (Theme::gold.darker (0.3f)) : Theme::text);
    groupMixer.setVisible (showGroups && ! showAutomation);
    proMode.setColour (juce::TextButton::buttonColourId, pro ? Theme::violet : Theme::bg1);
    proMode.setColour (juce::TextButton::textColourOffId, pro ? Theme::textOn (Theme::violet) : Theme::text);
    if (pluginsAllowed)
    {
        const int np = engine.getNumPlugins (selected.track);
        proMode.setButtonText (np > 0 ? "PRO PLUGINS  (" + juce::String (np) + " on " + nameOf (selected) + ")" : juce::String ("PRO PLUGINS  (FabFilter, Ozone, Waves...)"));
    }
    {
        const int np = pluginsAllowed ? engine.getNumPlugins (selected.track) : 0;
        pluginsTab.setButtonText (np > 0 ? "My plugins (" + juce::String (np) + ")" : juce::String ("+ My plugins (FabFilter...)"));
        pluginsTab.setColour (juce::TextButton::buttonColourId, showPlugins ? Theme::violet : Theme::bg1);
        pluginsTab.setColour (juce::TextButton::textColourOffId, showPlugins ? Theme::textOn (Theme::violet) : Theme::text);
        pluginsTab.setBounds (moduleTabArea.withLeft (moduleTabArea.getRight() - 170));
    }
    moduleView.setVisible (! showPlugins && ! showGroups && ! showAutomation);
    pluginRack.setVisible (showPlugins);
    if (showPlugins)
    {
        pluginRack.setBounds (moduleView.getBounds());
        pluginRack.setTrack (selected.track, nameOf (selected));
    }
    // the open effect fills the whole area: every knob and its value visible, nothing to scroll
    const int viewW = juce::jmax (300, moduleView.getWidth()), viewH = juce::jmax (60, moduleView.getHeight());
    for (int i = 0; i < moduleCards.size(); ++i)
    {
        auto* c = moduleCards[i];
        c->setVisible (i == shownModule);
        c->setBounds (0, 0, juce::jmin (viewW, juce::jmax (420, c->preferredWidth() + 40)), viewH);
    }
    moduleHolder.setSize (viewW, viewH);
    // the tabs, one per effect
    auto area = moduleTabArea;
    const int n = moduleTabs.size();
    const int w = n > 0 ? juce::jmin (210, (area.getWidth() - 6 * (n - 1)) / n) : 0;
    const auto rack = selected.valid() ? rackOf (selected) : std::vector<ModuleSettings> {};
    for (int i = 0; i < n; ++i)
    {
        auto* b = moduleTabs[i];
        const bool on = i == shownModule;
        const auto col = i < (int) rack.size() ? moduleColour (rack[(size_t) i].type) : Theme::violet;
        b->setColour (juce::TextButton::buttonColourId, on ? col.darker (0.15f) : Theme::bg1);
        b->setColour (juce::TextButton::textColourOffId, on ? Theme::textOn (col) : Theme::text);
        if (showPlugins) b->setColour (juce::TextButton::buttonColourId, Theme::bg1);
        b->setBounds (area.removeFromLeft (w));
        area.removeFromLeft (6);
    }
}

void SoundPage::addEffectMenu()
{
    if (! selected.valid() || ! editable (selected)) return;
    juce::PopupMenu m;
    // 1. every effect of this track's own preset (your VIP reverb, EQ, leveler... exactly as the preset has them)
    std::vector<ModuleSettings> fromPreset;
    const auto presetName = rackNameOf (selected);
    for (const auto& p : spasix::presetLibrary())
        if (juce::String (p.name) == presetName)
        {
            const auto rack = p.settings.inserts.empty() ? spasix::toRack (p.settings).inserts : p.settings.inserts;
            fromPreset.assign (rack.begin(), rack.end());
            break;
        }
    if (! fromPreset.empty())
    {
        m.addSectionHeader ("Put back from your preset: " + presetName);
        for (int i = 0; i < (int) fromPreset.size(); ++i) m.addItem (1000 + i, moduleTitle (fromPreset[(size_t) i]));
    }
    // 2. what you removed lately (with the settings it had)
    if (! recentlyRemoved.empty())
    {
        m.addSectionHeader ("Recently removed");
        for (int i = 0; i < (int) recentlyRemoved.size(); ++i) m.addItem (2000 + i, moduleTitle (recentlyRemoved[(size_t) i]));
    }
    // 3. the single effects from your VIP presets
    m.addSectionHeader ("VIP effects - from your presets");
    {
        // one sub-menu per VIP preset: "Vocal - Warm Ballad  >  Reverb, Echo..."
        const auto& vfx = PresetLibrary::vipEffects();
        juce::StringArray presets;
        std::vector<juce::PopupMenu> subs;
        for (int i = 0; i < (int) vfx.size(); ++i)
        {
            const auto& n = vfx[(size_t) i].name;
            const auto preset = n.upToLastOccurrenceOf ("  -  ", false, false), fx = n.fromLastOccurrenceOf ("  -  ", false, false);
            int k = presets.indexOf (preset);
            if (k < 0) { presets.add (preset); subs.emplace_back(); k = presets.size() - 1; }
            subs[(size_t) k].addItem (3000 + i, fx);
        }
        for (int k = 0; k < presets.size(); ++k) m.addSubMenu ("VIP " + presets[k], subs[(size_t) k]);
    }
    // 4. the studio's effects
    m.addSectionHeader ("Studio effects");
    const auto& fx = PresetLibrary::effects();
    for (int i = 0; i < (int) fx.size(); ++i) m.addItem (i + 1, fx[(size_t) i].name);
    const auto removed = recentlyRemoved;
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addEffect), [this, fromPreset, removed] (int res)
    {
        auto addModule = [this] (const ModuleSettings& mod)
        {
            auto cur = rackOf (selected);
            cur.push_back (mod);
            setRack (selected, cur, editedName (rackNameOf (selected)));
            shownModule = (int) cur.size() - 1;   // its tab opens
            setStatus ("Added " + moduleTitle (mod) + " to " + nameOf (selected) + " - it's the last tab.", Theme::green);
        };
        if (res >= 3000 && res - 3000 < (int) PresetLibrary::vipEffects().size()) applyEntry (selected, PresetLibrary::vipEffects()[(size_t) (res - 3000)]);
        else if (res >= 2000 && res - 2000 < (int) removed.size()) addModule (removed[(size_t) (res - 2000)]);
        else if (res >= 1000 && res - 1000 < (int) fromPreset.size()) addModule (fromPreset[(size_t) (res - 1000)]);
        else if (res > 0 && res <= (int) PresetLibrary::effects().size()) applyEntry (selected, PresetLibrary::effects()[(size_t) res - 1]);
    });
}

void SoundPage::setListen (Listen l)
{
    listen = l;
    engine.setFxBypass (l == Listen::Original);
    engine.setMasterPreview (l == Listen::Mastered);
    const std::pair<juce::TextButton*, Listen> btns[] = { { &original, Listen::Original }, { &improved, Listen::Improved }, { &mastered, Listen::Mastered } };
    for (auto& [b, which] : btns)
    {
        const bool on = which == l;
        b->setColour (juce::TextButton::buttonColourId, on ? (which == Listen::Original ? Theme::cyan.darker (0.5f) : which == Listen::Improved ? Theme::violet : Theme::goldDeep) : Theme::bg1);
        b->setColour (juce::TextButton::textColourOffId, on ? Theme::text : Theme::textDim);
    }
    listenInfo.setText (l == Listen::Original ? "BEFORE - as recorded, nothing added" : l == Listen::Improved ? "AFTER - with your presets" : "AFTER + MASTER - as exported",
                        juce::dontSendNotification);
}

void SoundPage::setStatus (const juce::String& text, juce::Colour c)
{
    status.setText (text, juce::dontSendNotification);
    status.setColour (juce::Label::textColourId, c);
}

void SoundPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    rebuildTracks();
    {
        // another take (or track) now: new suggestions
        const int ti = engine.getSelectedTake();
        const juce::String key = ti >= 0 && ti < engine.getTakes().size() && selected.track >= 0
                               ? engine.getTakes()[ti].folder.getFullPathName() + ":" + juce::String (selected.track) : juce::String();
        if (key != suggestKey && isShowing()) requestSuggestions();
    }
    if (bleedToggle.isVisible() != (engine.getSelectedTake() >= 0)) resized();
    if (engine.isFxBypassed() && listen != Listen::Original) setListen (Listen::Original);
    else if (! engine.isFxBypassed() && listen == Listen::Original) setListen (Listen::Improved);
    else if (! engine.isFxBypassed() && listen == Listen::Mastered && ! engine.isMasterPreview()) setListen (Listen::Improved);
    else if (! engine.isFxBypassed() && listen == Listen::Improved && engine.isMasterPreview()) setListen (Listen::Mastered);
}

void SoundPage::visibilityChanged()
{
    if (! isVisible()) return;
    if (engine.getState() == AudioEngine::State::Stopped)
    {
        // open on the right material: the newest song in Import mode, the newest recording in Record mode
        int pick = -1;
        const int sel = engine.getSelectedTake();
        const bool selOk = sel >= 0 && sel < engine.getTakes().size() && engine.getTakes()[sel].trackFiles.isEmpty() == songMode;
        if (! selOk)
            for (int i = engine.getTakes().size(); --i >= 0;)
                if (engine.getTakes()[i].trackFiles.isEmpty() == songMode) { pick = i; break; }
        if (pick >= 0) engine.selectTake (pick);
    }
    rebuildTracks();
    setListen (listen);
    requestSuggestions();
}

void SoundPage::timerCallback()
{
    if (busy) { spin += 0.15f; repaint (status.getBounds().expanded (40, 4)); }
    playButton.setButtonText (engine.getState() == AudioEngine::State::Playing ? "Playing..." : "Play");
    const bool have = hasMaterial();
    for (auto* b : { &playButton, &original, &improved, &mastered, &bvButton, &aiButton, &levelButton, &produceButton, &cleanButton, &checkButton, &saveVersion })
        b->setEnabled (have && ! busy);   // nothing recorded yet: nothing to mix, clean, check or produce
    produceButton.setTooltip (have ? "One click and the AI does the studio work: trims the silence, cleans clicks and hiss, puts your VIP presets on every track "
                                     "(fitted to this recording), sets the levels, masters the song and exports it with a dry copy. Everything stays undoable."
                                   : "Record a take first (Record tab) - or open one from the Pool.");
    checkButton.setEnabled (have && ! busy);
    if (++summaryTick % 4 == 0)
    {
        bleedToggle.setToggleState (engine.getSession().bleedCancel, juce::dontSendNotification);
        const auto t = MixSummary::text (engine);
        if (t != summary.getText()) summary.setText (t, juce::dontSendNotification);
    }
}

int SoundPage::getNumRows() { return (int) rows.size(); }

void SoundPage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool)
{
    if (row < 0 || row >= (int) rows.size()) return;
    const auto& r = rows[(size_t) row];
    if (r.header)
    {
        g.setColour (Theme::gold);
        g.setFont (Theme::font (11.5f, true));
        g.drawText (r.text, 6, 0, w - 12, h, juce::Justification::bottomLeft);
        return;
    }
    const auto& e = entries[(size_t) r.entry];
    const auto onTrack = selected.valid() ? rackNameOf (selected) : juce::String();
    const bool edited = onTrack == e.name + " (edited)";
    const bool current = onTrack == e.name || edited;
    auto box = juce::Rectangle<float> (2, 2, (float) w - 4, (float) h - 4);
    g.setColour (current ? Theme::violet.withAlpha (0.35f) : Theme::bg1);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (e.isEffect ? Theme::cyan : e.group == "Your sound" || e.group == "Your signature" ? Theme::gold : e.group == "Cubase" ? Theme::green : Theme::violet);
    g.fillRoundedRectangle (box.withWidth (3.0f), 1.5f);
    g.setColour (Theme::text);
    g.setFont (Theme::font (13.0f, current));
    g.drawText (e.name, box.withTrimmedLeft (12).withTrimmedRight (edited ? 60 : 0), juce::Justification::centredLeft, true);
    if (edited)
    {
        g.setColour (Theme::amber);
        g.setFont (Theme::font (11.0f, true));
        g.drawText ("EDITED", box.withTrimmedRight (8), juce::Justification::centredRight);
    }
}

juce::String SoundPage::getTooltipForRow (int row)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header) return {};
    const auto& e = entries[(size_t) rows[(size_t) row].entry];
    juce::String t = e.name;
    if (e.description.isNotEmpty()) t << "\n" << e.description;
    t << (e.isEffect ? "\n\nClick: adds this effect to the selected track (as its last tab)."
                     : "\n\nClick: puts this whole sound on the selected track. BEFORE / AFTER compares it with your dry recording.");
    return t;
}

void SoundPage::listBoxItemClicked (int row, const juce::MouseEvent& ev)
{
    if (ev.mouseWasDraggedSinceMouseDown()) return;
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header) return;
    const auto e = entries[(size_t) rows[(size_t) row].entry];
    if (selected.valid() && ! e.isEffect && rackNameOf (selected) == e.name + " (edited)")
    {
        Theme::confirm ("Put " + e.name + " back as it was?", "You changed this preset on " + nameOf (selected)
                        + " (removed or added effects). This puts every effect of the preset back the way it comes - your changes go.",
                        "Put it back", [this, e] { applyEntry (selected, e); browser.repaint(); });
        return;
    }
    applyEntry (selected, e);
    browser.repaint();
}

juce::var SoundPage::getDragSourceDescription (const juce::SparseSet<int>& sel)
{
    if (sel.isEmpty()) return {};
    const int row = sel[0];
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header) return {};
    return "entry:" + juce::String (rows[(size_t) row].entry);
}


// ---------------------------------------------------------------- song import

void SoundPage::importSong()
{
    chooser = std::make_unique<juce::FileChooser> ("Import a song or video", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma;*.mp4;*.mov;*.mkv;*.avi;*.webm;*.m4v;*.wmv");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (! file.existsAsFile()) return;
        setStatus ("Loading " + file.getFileName() + "...", Theme::cyan);
        juce::MouseCursor::showWaitCursor();
        const auto err = engine.importAudioAsTake ({ file }, { "Full song (stereo)" });
        juce::MouseCursor::hideWaitCursor();
        if (err.isNotEmpty()) { setStatus (err, Theme::red); return; }
        showSong (file);
        if (onImported) onImported();
    });
}

void SoundPage::showSong (const juce::File& file)
{
    rebuildTracks();
    setListen (Listen::Original);
    setStatus (file.getFileNameWithoutExtension() + " is loaded, untouched. Press Play, then drag a preset onto it.", Theme::green);
}

// ---------------------------------------------------------------- AI

namespace
{
    /** Reads a track (or the song) and picks the best entry from the candidates. Runs on a background thread. */
    PresetLibrary::Entry pickBest (const juce::File& file, bool song, SourceType source, const std::vector<PresetLibrary::Entry>& cands, juce::String& why)
    {
        PresetLibrary::Entry pick;
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (file) };
        if (rd == nullptr) return pick;
        juce::AudioBuffer<float> b (2, (int) rd->lengthInSamples);
        rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
        if (rd->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, b.getNumSamples());
        const double fs = rd->sampleRate;
        const int n = b.getNumSamples();
        if (n < (int) fs) return pick;

        if (song)
        {
            std::vector<std::string> notes;
            const auto p = suggestSongPolish (b.getReadPointer (0), b.getReadPointer (1), n, fs, notes);
            pick.name = "AI suggestion"; pick.group = "For the whole song";
            pick.settings.hpfOn = false;
            pick.settings.inserts = buildSongChain (p);
            juce::StringArray w; for (auto& x : notes) w.add (juce::String (x));
            why = w.joinIntoString ("  ");
        }
        else if (const auto* yours = Producer::bestPresetFor (source, 0.0);
                 yours != nullptr && juce::String (yours->name).contains ("Depth")
                 && std::any_of (cands.begin(), cands.end(), [yours] (const PresetLibrary::Entry& e) { return e.name == juce::String (yours->name); }))
        {
            // your studio preset, tuned by ear on your own sessions - the same one the AI Producer uses
            for (auto& e : cands) if (e.name == juce::String (yours->name)) pick = e;
            why = "Your studio sound, tuned on your own studio-mic + pickup sessions (the same one the AI Producer uses).";
        }
        else if (source == SourceType::AcousticGuitarMic || source == SourceType::AcousticGuitarDI)
        {
            const auto t = measureGuitar (b.getReadPointer (0), n, fs);
            const bool di = source == SourceType::AcousticGuitarDI;
            const bool strum = t.busy > 0.07f;
            juce::String name;
            juce::StringArray heard;
            if (t.low > 0.6f)       heard.add ("a lot of boom in the lows");
            else if (t.low < 0.2f)  heard.add ("a thin low end");
            if (t.high < 0.02f)     heard.add ("a dull top");
            else if (t.high > 0.15f) heard.add ("a bright, sharp top");
            heard.add (strum ? "strumming" : "fingerpicking / slow playing");
            if (di)
                name = t.low < 0.2f ? "Deep Ballad Guitar (pickup)" : strum ? "Pickup To Real Acoustic" : "Fingerpick Intimate (pickup)";
            else if (t.low > 0.6f) name = "Real Acoustic Guitar";
            else if (t.low < 0.2f) name = "Warm Acoustic Body";
            else if (t.high < 0.02f) name = strum ? "Bright Strum" : "Fingerstyle Deep";
            else name = strum ? "Real Acoustic Guitar" : "Fingerstyle Deep";
            for (auto& e : cands) if (e.name == name) pick = e;
            why = "I heard " + heard.joinIntoString (", ") + " - this preset balances that and keeps the guitar natural.";
        }
        else
        {
            const auto rep = analyzeTake (b.getReadPointer (0), n, fs, source);
            std::vector<ChainCandidate> cc;
            for (auto& e : cands) if (! e.isEffect && e.group != "For the whole song") cc.push_back ({ e.name.toStdString(), e.settings, false });
            const auto ranked = rankChains (b.getReadPointer (0), n, fs, rep, cc);
            if (! ranked.empty())
            {
                for (auto& e : cands) if (e.name.toStdString() == ranked[0].name) pick = e;
                juce::StringArray top;
                for (size_t i = 0; i < std::min<size_t> (3, ranked.size()); ++i) if (ranked[i].score > 0) top.add (juce::String (ranked[i].name) + " " + juce::String (ranked[i].score) + "%");
                why = (top.isEmpty() ? juce::String() : "Best matches: " + top.joinIntoString (",  ") + ".  ") + juce::String (ranked[0].why);
            }
        }
        return pick;
    }

    /** The AI chooses among YOUR presets (signature + made for you) when there are enough of them -
        never a lo-fi or rock preset you didn't ask for. */
    std::vector<PresetLibrary::Entry> personalFirst (const std::vector<PresetLibrary::Entry>& cands)
    {
        // the VIP presets were built from your own dry recordings: when there are any for this kind of track, only those
        std::vector<PresetLibrary::Entry> vip;
        for (auto& e : cands) if (! e.isEffect && e.name.startsWith ("VIP ")) vip.push_back (e);
        if (! vip.empty()) return vip;
        std::vector<PresetLibrary::Entry> mine;
        for (auto& e : cands) if (! e.isEffect && (e.group == "Your signature" || e.group == "Your sound")) mine.push_back (e);
        return mine.size() >= 2 ? mine : cands;
    }

    /** Fits a picked preset to the recording it goes on (same finished tone on a dark or a bright take). Background thread. */
    juce::String fitToTrack (spasix::ChannelSettings& settings, const juce::File& file, SourceType source)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (file) };
        if (rd == nullptr || rd->lengthInSamples < (juce::int64) (rd->sampleRate * 4.0)) return {};
        const int n = (int) juce::jmin ((juce::int64) rd->lengthInSamples, (juce::int64) (rd->sampleRate * 600.0));
        juce::AudioBuffer<float> b (1, n);
        rd->read (&b, 0, n, 0, true, false);
        std::vector<float> x (b.getReadPointer (0), b.getReadPointer (0) + n);
        return juce::String (spasix::fitToneToRecording (settings, x, rd->sampleRate, source));
    }

    /** Three presets to try for a track, best first; the score is shown only when the AI measured one. */
    std::vector<std::pair<juce::String, int>> suggestTop (const juce::File& file, SourceType source, const std::vector<PresetLibrary::Entry>& cands)
    {
        std::vector<std::pair<juce::String, int>> out;
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (file) };
        if (rd == nullptr) return out;
        const int n = (int) juce::jmin ((juce::int64) rd->lengthInSamples, (juce::int64) (rd->sampleRate * 120.0));   // two minutes is plenty
        juce::AudioBuffer<float> b (1, n);
        rd->read (&b, 0, n, 0, true, false);
        const double fs = rd->sampleRate;
        auto has = [&] (const juce::String& name) { for (auto& e : cands) if (e.name == name) return true; return false; };
        if (source == SourceType::AcousticGuitarMic || source == SourceType::AcousticGuitarDI)
        {
            const auto t = measureGuitar (b.getReadPointer (0), n, fs);
            const bool strum = t.busy > 0.07f;
            juce::StringArray order;
            if (source == SourceType::AcousticGuitarDI)
            {
                if (t.low < 0.2f) order = { "Deep Ballad Guitar (pickup)", "Pickup To Real Acoustic", "Fingerpick Intimate (pickup)" };
                else if (strum)   order = { "Pickup To Real Acoustic", "Deep Ballad Guitar (pickup)", "Natural Acoustic" };
                else              order = { "Fingerpick Intimate (pickup)", "Pickup To Real Acoustic", "Deep Ballad Guitar (pickup)" };
            }
            else
            {
                if (t.low > 0.6f)        order = { "Real Acoustic Guitar", "Bright Strum", "Fingerstyle Deep" };
                else if (t.low < 0.2f)   order = { "Warm Acoustic Body", "Fingerstyle Deep", "Real Acoustic Guitar" };
                else if (t.high < 0.02f) order = strum ? juce::StringArray { "Bright Strum", "Real Acoustic Guitar", "Warm Acoustic Body" }
                                                       : juce::StringArray { "Fingerstyle Deep", "Real Acoustic Guitar", "Warm Acoustic Body" };
                else                     order = strum ? juce::StringArray { "Real Acoustic Guitar", "Bright Strum", "Warm Acoustic Body" }
                                                       : juce::StringArray { "Fingerstyle Deep", "Warm Acoustic Body", "Real Acoustic Guitar" };
            }
            for (auto& o : order) if (has (o) && out.size() < 3) out.push_back ({ o, -1 });
            return out;
        }
        const auto rep = analyzeTake (b.getReadPointer (0), n, fs, source);
        std::vector<ChainCandidate> cc;
        for (auto& e : cands) if (! e.isEffect && e.group != "For the whole song") cc.push_back ({ e.name.toStdString(), e.settings, false });
        for (auto& m : rankChains (b.getReadPointer (0), n, fs, rep, cc))
            if (out.size() < 3 && m.score > 0) out.push_back ({ juce::String (m.name), m.score });
        return out;
    }

    juce::File fileOf (const Take& take, SoundPage::TrackRef ref)
    {
        if (ref.track >= 0 && ref.track < take.trackFiles.size()) return take.trackFiles[ref.track];
        for (auto& st : take.stems) if (isSongStem (st)) return st.file;
        return {};
    }
}

void SoundPage::importCubase()
{
    auto chooseFiles = [this]
    {
        auto start = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Steinberg").getChildFile ("Track Presets");
        if (! start.isDirectory()) start = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
        chooser = std::make_unique<juce::FileChooser> ("Choose Cubase track presets (.trackpreset)", start, "*.trackpreset;*.vstpreset");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& fc)
        {
            if (fc.getResults().isEmpty()) return;
            const auto msg = PresetLibrary::importFiles (fc.getResults());
            rebuildBrowser();
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Cubase presets", msg);
        });
    };

    const auto found = PresetLibrary::findCubasePresets();
    juce::StringArray where;
    for (auto& d : PresetLibrary::cubaseFolders()) where.add ("  " + d.getFullPathName());
    const juce::String how =
        "Cubase's own factory presets are locked inside Cubase - no other app can open them. To bring any preset over:\n"
        "  1. In Cubase, load the preset on a track (or set up your vocal chain).\n"
        "  2. Right-click the track name > 'Save Track Preset...' and give it a name.\n"
        "  3. Come back here and press 'Import Cubase presets' - SpasiX finds it by itself.\n"
        "(Single plug-in presets (.vstpreset) can't be read - save the whole track as a Track Preset.)";

    if (found.isEmpty())
    {
        auto* w = new juce::AlertWindow ("No Cubase track presets found yet",
            "SpasiX looked in:\n" + (where.isEmpty() ? juce::String ("  (no Steinberg folders on this computer)") : where.joinIntoString ("\n")) + "\n\n" + how,
            juce::MessageBoxIconType::InfoIcon);
        w->addButton ("Choose files myself...", 1);
        w->addButton ("OK", 0, juce::KeyPress (juce::KeyPress::returnKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([chooseFiles] (int r) { if (r == 1) chooseFiles(); }), true);
        return;
    }
    juce::StringArray names;
    for (int i = 0; i < juce::jmin (12, found.size()); ++i) names.add ("  " + found[i].getFileNameWithoutExtension());
    if (found.size() > 12) names.add ("  ... and " + juce::String (found.size() - 12) + " more");
    auto* w = new juce::AlertWindow ("Found " + juce::String (found.size()) + " Cubase preset" + (found.size() == 1 ? "" : "s"),
        names.joinIntoString ("\n") + "\n\nImport them all? They appear under YOUR CUBASE PRESETS - drag one onto a track.",
        juce::MessageBoxIconType::QuestionIcon);
    w->addButton ("Import all", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Choose files myself...", 2);
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, found, chooseFiles] (int r)
    {
        if (r == 2) { chooseFiles(); return; }
        if (r != 1) return;
        const auto msg = PresetLibrary::importFiles (found);
        rebuildBrowser();
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Cubase presets", msg);
    }), true);
}

void SoundPage::requestSuggestions()
{
    const int ti = engine.getSelectedTake();
    if (songMode || ti < 0 || ti >= engine.getTakes().size() || selected.track < 0) { showSuggestions ({}); return; }
    const auto& take = engine.getTakes().getReference (ti);
    if (selected.track >= take.trackFiles.size()) { showSuggestions ({}); return; }
    const juce::String key = take.folder.getFullPathName() + ":" + juce::String (selected.track);
    suggestKey = key;
    if (auto it = suggestCache.find (key); it != suggestCache.end()) { showSuggestions (it->second); return; }
    suggestLabel.setText ("AI is listening to " + nameOf (selected) + "...", juce::dontSendNotification);
    for (auto& b : suggestButtons) b.setVisible (false);
    const auto file = take.trackFiles[selected.track];
    const auto source = sourceOf (selected);
    const auto cands = personalFirst (PresetLibrary::browser (false, source));
    juce::Component::SafePointer<SoundPage> safe (this);
    juce::Thread::launch ([safe, file, source, cands, key]
    {
        auto top = suggestTop (file, source, cands);
        // your favourite always leads the three (e.g. VIP Vocal - Warm Ballad for your voice)
        const auto fav = Theme::favouritePreset ((int) source);
        if (fav.isNotEmpty())
        {
            bool exists = false;
            for (auto& e : cands) exists |= e.name == fav;
            if (exists)
            {
                top.erase (std::remove_if (top.begin(), top.end(), [&] (const auto& p) { return p.first == fav; }), top.end());
                top.insert (top.begin(), { fav, -1 });
                if (top.size() > 3) top.resize (3);
            }
        }
        juce::MessageManager::callAsync ([safe, top, key]
        {
            if (safe == nullptr) return;
            safe->suggestCache[key] = top;
            if (safe->suggestKey == key) safe->showSuggestions (top);
        });
    });
}

void SoundPage::showSuggestions (const std::vector<std::pair<juce::String, int>>& top)
{
    // nothing picked any more (the take or tab changed while the AI was listening): nothing to suggest
    if (top.empty() || (selected.track < 0 && selected.stem < 0)) { suggestLabel.setText ({}, juce::dontSendNotification); for (auto& b : suggestButtons) b.setVisible (false); return; }
    suggestLabel.setText ("AI SUGGESTS FOR " + nameOf (selected).toUpperCase() + ":", juce::dontSendNotification);
    for (size_t i = 0; i < suggestButtons.size(); ++i)
    {
        auto& b = suggestButtons[i];
        b.setVisible (i < top.size());
        if (i >= top.size()) continue;
        const auto name = top[i].first;
        b.setButtonText ((top[i].second < 0 ? juce::String ("Your favourite: ") : i == 0 ? juce::String ("Best: ") : juce::String()) + name
                         + (top[i].second > 0 ? "  " + juce::String (top[i].second) + "%" : juce::String()));
        b.onClick = [this, name]
        {
            for (auto& e : entries) if (e.name == name) { applyEntry (selected, e); return; }
            for (auto& e : PresetLibrary::browser (false, sourceOf (selected))) if (e.name == name) { applyEntry (selected, e); return; }
        };
    }
    resized();
}

juce::File SoundPage::profileFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("SpasiX Studio").getChildFile ("Profiles");
}

void SoundPage::saveProfileAs()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || songMode) return;
    auto* w = new juce::AlertWindow ("Save my sound", "Give this sound a name - every track's preset, effects and level is saved, and you can use it on any song.",
                                     juce::MessageBoxIconType::QuestionIcon);
    w->addTextEditor ("name", engine.describeCurrentSound(), "Name:");
    w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([this, w, ti] (int r)
    {
        const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
        if (r != 1 || name.isEmpty() || ti >= engine.getTakes().size()) return;
        juce::Array<juce::var> arr;
        const auto& take = engine.getTakes().getReference (ti);
        for (int t = 0; t < juce::jmin (AudioEngine::maxTracks, take.trackFiles.size()); ++t)
        {
            auto o = SettingsIO::obj();
            TrackRef ref; ref.track = t;
            SettingsIO::set (o, "source", (int) sourceOf (ref));
            SettingsIO::set (o, "settings", SettingsIO::toVar (engine.getTrackSettings (t)));
            arr.add (o);
        }
        profileFolder().createDirectory();
        profileFolder().getChildFile (name + ".json").replaceWithText (juce::JSON::toString (juce::var (arr)));
        setStatus ("Saved your sound '" + name + "' - use it on any song with 'My sounds...'.", Theme::green);
    }), true);
}

void SoundPage::profileMenu()
{
    auto files = profileFolder().findChildFiles (juce::File::findFiles, false, "*.json");
    files.sort();
    juce::PopupMenu m;
    if (files.isEmpty()) m.addItem (-1, "No saved sounds yet - press 'Save my sound...' first", false);
    juce::PopupMenu del;
    for (int i = 0; i < files.size(); ++i)
    {
        m.addItem (i + 1, "Use '" + files[i].getFileNameWithoutExtension() + "' on this song");
        del.addItem (1000 + i, files[i].getFileNameWithoutExtension());
    }
    if (! files.isEmpty()) { m.addSeparator(); m.addSubMenu ("Delete a saved sound", del); }
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&useProfile), [this, files] (int r)
    {
        if (r >= 1000 && r - 1000 < files.size()) { files[r - 1000].deleteFile(); setStatus ("Deleted.", Theme::green); return; }
        if (r < 1 || r > files.size()) return;
        const auto parsed = juce::JSON::parse (files[r - 1]);
        const auto* arr = parsed.getArray();
        const int ti = engine.getSelectedTake();
        if (arr == nullptr || ti < 0) return;
        const auto& take = engine.getTakes().getReference (ti);
        auto role = [] (SourceType s) { return s == SourceType::AcousticGuitarDI || s == SourceType::AcousticGuitarMic || s == SourceType::ElectricGuitarDI ? 1
                                             : s == SourceType::Vocal ? 0 : s == SourceType::OneMicCombined ? 2 : 3; };
        int applied = 0;
        for (int t = 0; t < juce::jmin (AudioEngine::maxTracks, take.trackFiles.size()); ++t)
        {
            TrackRef ref; ref.track = t;
            const auto src = sourceOf (ref);
            for (auto& v : *arr)
                if (role ((SourceType) (int) v["source"]) == role (src))
                {
                    auto s = SettingsIO::channelFromVar (v["settings"]);
                    const auto cur = engine.getTrackSettings (t);
                    s.pan = cur.pan; s.mute = cur.mute;   // your sound, this song's panning
                    engine.setTrackSettings (t, s);
                    ++applied;
                    break;
                }
        }
        for (auto* c : cards) c->refresh();
        rebuildModules();
        engine.saveVersion (ti, "My sound: " + files[r - 1].getFileNameWithoutExtension(), true);
        setStatus (applied > 0 ? "Using your sound '" + files[r - 1].getFileNameWithoutExtension() + "' on " + juce::String (applied) + " track(s) - saved as a version."
                               : juce::String ("That sound has no matching tracks (vocal / guitar) in this take."), applied > 0 ? Theme::green : Theme::amber);
    });
}

void SoundPage::cleanUp (bool removeBleed)
{
    const int ti = engine.getSelectedTake();
    if (busy || ti < 0) return;
    busy = true;
    overlay.start ("Cleaning up your recording", true);
    juce::Component::SafePointer<SoundPage> safe (this);
    auto* eng = &engine;
    auto* ov = &overlay;
    const int number = engine.getTakes()[ti].number;
    juce::Thread::launch ([safe, eng, ov, ti, number, removeBleed]
    {
        const auto msg = eng->repairTake (ti, 0.5f, [ov] (float p, const juce::String& what) { ov->setProgress (p, what); return ov->keepGoing(); }, removeBleed);
        juce::MessageManager::callAsync ([safe, msg, number]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            safe->engine.reloadTake (number);
            safe->overlay.finish (! msg.startsWith ("Stopped") && ! msg.startsWith ("Couldn't"), msg);
            safe->setStatus ("Clean-up done - compare with Restore original if you like.", Theme::green);
            safe->resized();
        });
    });
}

void SoundPage::aiBest()
{
    if (! selected.valid() || ! editable (selected) || busy) return;
    const int ti = engine.getSelectedTake();
    if (ti < 0) return;
    const auto take = engine.getTakes()[ti];
    const auto ref = selected;
    const auto source = sourceOf (ref);
    auto cands = entries;
    busy = true;
    setStatus ("The AI is listening to " + nameOf (ref) + "...", Theme::cyan);
    overlay.start ("AI is choosing the best sound", false, true);
    overlay.setProgress (0.0f, "Listening to " + nameOf (ref) + ": tone, level, boom, harshness...");
    juce::Component::SafePointer<SoundPage> safe (this);
    juce::Thread::launch ([safe, take, ref, source, cands]
    {
        juce::String why;
        const auto pick = pickBest (fileOf (take, ref), ref.track < 0, source, cands, why);
        juce::MessageManager::callAsync ([safe, ref, pick, why]
        {
            if (safe == nullptr) return;
            safe->busy = false;
            if (pick.name.isEmpty()) { safe->setStatus ("The AI couldn't decide - try a preset by ear.", Theme::amber); safe->overlay.finish (false, "The AI couldn't decide - try a preset by ear.", true); return; }
            safe->applyEntry (ref, pick);
            safe->setStatus ("AI chose " + pick.name + ". " + why, Theme::green);
            safe->overlay.finish (true, "Added " + pick.name + " to " + safe->nameOf (ref) + ".\n" + why, false);
        });
    });
}

void SoundPage::autoLevel (bool quiet)
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || ti >= engine.getTakes().size()) return;
    const auto take = engine.getTakes()[ti];
    struct Job { TrackRef ref; juce::File file; float target; juce::String name; };
    std::vector<Job> jobs;
    for (auto& r : trackList())
    {
        if (! editable (r) || r.track < 0) continue;   // a finished song keeps its own level
        const auto src = sourceOf (r);
        // standard levels (loudness of the singing / playing parts): vocal in front, instruments just under it
        const float target = src == SourceType::Vocal || src == SourceType::OneMicCombined ? -18.0f : -21.0f;
        jobs.push_back ({ r, fileOf (take, r), target, nameOf (r) });
    }
    if (jobs.empty()) { if (! quiet) setStatus ("Levels are for recorded tracks - a finished song keeps its own level (use AI master).", Theme::amber); return; }
    if (! quiet)
    {
        setStatus ("The AI is measuring every track...", Theme::cyan);
        overlay.start ("AI is setting the levels", false, true);
        overlay.setProgress (0.0f, "Measuring how loud you sing and play in every track...");
        levelUndo.clear();
        for (auto& j : jobs) levelUndo.push_back ({ j.ref, volumeOf (j.ref) });
    }
    const int number = take.number;
    juce::Component::SafePointer<SoundPage> safe (this);
    juce::Thread::launch ([safe, jobs, number, quiet]
    {
        std::vector<std::pair<TrackRef, float>> out;
        juce::StringArray lines;
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (auto& j : jobs)
        {
            std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (j.file) };
            if (rd == nullptr) continue;
            juce::AudioBuffer<float> b ((int) rd->numChannels, (int) rd->lengthInSamples);
            rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
            const int block = juce::jmax (1, (int) (rd->sampleRate * 0.05));
            std::vector<double> powers;
            for (int start = 0; start + block <= b.getNumSamples(); start += block)
            {
                double p = 0;
                for (int c = 0; c < b.getNumChannels(); ++c)
                    for (int i = 0; i < block; ++i) { const float x = b.getSample (c, start + i); p += (double) x * x; }
                powers.push_back (p / (block * b.getNumChannels()));
            }
            if (powers.empty()) continue;
            const double peak = *std::max_element (powers.begin(), powers.end());
            double sum = 0; int n = 0;
            for (auto p : powers) if (p > peak * 0.001) { sum += p; ++n; }   // only the parts you sing / play (gate 30 dB under the loudest)
            if (n == 0 || sum <= 0) continue;
            const float rmsDb = (float) (10.0 * std::log10 (sum / n));
            const float fader = juce::jlimit (-12.0f, 12.0f, std::round ((j.target - rmsDb) * 2.0f) / 2.0f);
            out.push_back ({ j.ref, fader });
            lines.add (j.name + " " + (fader >= 0 ? "+" : "") + juce::String (fader, 1) + " dB");
        }
        juce::MessageManager::callAsync ([safe, out, lines, number, quiet]
        {
            if (safe == nullptr) return;
            const int sel = safe->engine.getSelectedTake();
            if (sel < 0 || safe->engine.getTakes()[sel].number != number) return;
            for (auto& [r, db] : out) safe->setVolume (r, db);
            for (auto* c : safe->cards) c->refresh();
            if (! quiet && ! lines.isEmpty())
            {
                safe->setStatus ("Levels set to the studio standard: " + lines.joinIntoString (",  ") + ".  Vocal in front, guitar just under it.", Theme::green);
                safe->overlay.finish (true, "Levels set: " + lines.joinIntoString (",  ") + "\nVocal in front, guitar just under it. Don't like it? Press 'Undo AI levels'.", true);
                safe->undoLevels.setVisible (true);
                safe->resized();
            }
        });
    });
}

void SoundPage::autoPickTake()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || ti >= engine.getTakes().size()) return;
    const auto take = engine.getTakes()[ti];
    if (take.trackFiles.isEmpty()) return;
    struct Job { TrackRef ref; SourceType source; juce::String name; std::vector<PresetLibrary::Entry> cands; };
    std::vector<Job> jobs;
    for (int t = 0; t < juce::jmin (AudioEngine::maxTracks, take.trackFiles.size()); ++t)
    {
        TrackRef r; r.track = t;
        const auto src = sourceOf (r);
        jobs.push_back ({ r, src, nameOf (r), personalFirst (PresetLibrary::browser (false, src)) });
    }
    const int number = take.number;
    juce::Component::SafePointer<SoundPage> safe (this);
    juce::Thread::launch ([safe, take, jobs, number]
    {
        std::vector<std::pair<Job, PresetLibrary::Entry>> picks;
        for (auto& j : jobs)
        {
            juce::String why;
            auto pick = pickBest (fileOf (take, j.ref), false, j.source, j.cands, why);
            {
                const auto fav = Theme::favouritePreset ((int) j.source);
                for (auto& e : j.cands) if (fav.isNotEmpty() && e.name == fav) pick = e;   // your favourite wins
            }
            if (pick.name.isEmpty()) continue;
            // the 'Depth' presets were tuned by ear on your own sessions: they keep their EQ, de-esser and hall exactly
            if (! pick.name.contains ("Depth"))
            {
                fitToTrack (pick.settings, fileOf (take, j.ref), j.source);   // the preset meets THIS recording
                // a starting point, not a cathedral: keep the reverb natural - turn it up on the track if you want more
                for (auto& m : pick.settings.inserts) if (m.type == ModuleType::Reverb) m.mix = juce::jmin (m.mix, 0.14f);
                pick.settings.reverbSend = juce::jmin (pick.settings.reverbSend, 0.32f);
            }
            picks.push_back ({ j, pick });
        }
        juce::MessageManager::callAsync ([safe, picks, number]
        {
            if (safe == nullptr) return;
            const int sel = safe->engine.getSelectedTake();
            if (sel < 0 || safe->engine.getTakes()[sel].number != number) return;   // you moved on to another take
            juce::StringArray done;
            safe->batchApplying = true;
            for (auto& [j, pick] : picks)
            {
                if (! safe->rackOf (j.ref).empty()) continue;   // you already chose something yourself
                safe->applyEntry (j.ref, pick);
                done.add (j.name + ": " + pick.name);
            }
            safe->batchApplying = false;
            if (! done.isEmpty()) safe->engine.saveVersion (sel, "AI pick: " + safe->engine.describeCurrentSound(), true);
            safe->autoLevel (true);
            if (done.isEmpty()) return;
            const auto msg = "AI added the best preset - " + done.joinIntoString (",  ") + ".  Your recording stays dry: press BEFORE / AFTER to compare.";
            safe->setStatus (msg, Theme::green);
            if (safe->onAutoPicked) safe->onAutoPicked (msg + "  Levels set to the studio standard.");
        });
    });
}

void SoundPage::aiBackingVocals()
{
    const int ti = engine.getSelectedTake();
    if (ti < 0 || busy) return;
    const auto take = engine.getTakes()[ti];
    int lead = -1;
    for (int i = 0; i < take.sources.size(); ++i)
        if ((SourceType) take.sources[i] == SourceType::Vocal || (SourceType) take.sources[i] == SourceType::OneMicCombined) { lead = i; break; }
    if (! take.trackFiles.isEmpty() && lead < 0)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Backing vocals", "This take has no vocal track - the backing vocals are sung from your voice.");
        return;
    }
    auto go = [this, ti, take, lead]
    {
        busy = true;
        setStatus ("Singing your backing vocals... (about a minute)", Theme::cyan);
        overlay.start ("AI is singing your backing vocals", false, true);
        overlay.setProgress (0.0f, "Finding the song's key, chords and choruses, then singing harmonies from your own voice (about a minute)...");
        juce::Component::SafePointer<SoundPage> safe (this);
        juce::Thread::launch ([safe, ti, take, lead]
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::vector<float> voice, mix;
            double fs = 48000;
            auto load = [&] (const juce::File& f, bool centre)
            {
                std::unique_ptr<juce::AudioFormatReader> rd { fm.createReaderFor (f) };
                if (rd == nullptr) return;
                juce::AudioBuffer<float> b (2, (int) rd->lengthInSamples);
                rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
                if (rd->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, b.getNumSamples());
                fs = rd->sampleRate;
                const int n = b.getNumSamples();
                mix.resize ((size_t) n);
                for (int i = 0; i < n; ++i) mix[(size_t) i] = 0.5f * (b.getSample (0, i) + b.getSample (1, i));
                voice = centre ? extractCentre (b.getReadPointer (0), b.getReadPointer (1), n, fs) : mix;
            };
            if (take.trackFiles.isEmpty()) { for (auto& st : take.stems) if (isSongStem (st)) { load (st.file, true); break; } }
            else load (take.trackFiles[lead], false);
            std::vector<StemAudio> out;
            juce::String bvText;
            if (! voice.empty())
            {
                const auto song = analyseSong ({ mix.data() }, (int) mix.size(), fs, take.clickUsed ? take.bpm : 0.0);
                const auto style = song.bpm < 90 ? (song.keyMinor ? ProductionStyle::Soul : ProductionStyle::Classic) : ProductionStyle::Pop;
                const auto plan = suggestBackingVocals (song, style);
                for (auto& st : makeBackingVocals (voice.data(), (int) voice.size(), fs, song, plan))
                    out.push_back ({ juce::String (st.name), st.audio, {}, st.gainDb, st.pan, true });
                juce::StringArray why;
                for (auto& r : plan.reasons) why.addIfNotAlreadyThere (juce::String (r));
                bvText = juce::String ((int) out.size()) + " backing vocal parts, placed like this: " + why.joinIntoString ("  ");
            }
            juce::MessageManager::callAsync ([safe, ti, out, bvText]
            {
                if (safe == nullptr) return;
                safe->busy = false;
                if (out.empty()) { safe->setStatus ("Couldn't hear a voice to sing from.", Theme::amber); safe->overlay.finish (false, "Couldn't hear a voice to sing from.", false); return; }
                const auto err = safe->engine.addStems (ti, out, "vocals");
                safe->setStatus (err.isEmpty() ? bvText : err, err.isEmpty() ? Theme::green : Theme::red);
                safe->overlay.finish (err.isEmpty(), err.isEmpty() ? bvText : err, false);
            });
        });
    };
    bool existing = false;
    for (auto& st : take.stems) existing |= st.group == "vocals";
    if (existing) Theme::confirm ("Replace backing vocals?", "There are already AI backing vocals. Sing new ones?", "Replace", go);
    else go();
}

// ---------------------------------------------------------------- layout

void SoundPage::paint (juce::Graphics& g)
{
    Theme::drawPanel (g, tracksPanel.toFloat(), songMode ? "Your song" : "Your tracks", Theme::violet);
    if (! summaryPanel.isEmpty()) Theme::drawPanel (g, summaryPanel.toFloat(), "What's on your song", Theme::green);
    Theme::drawPanel (g, rackPanel.toFloat(), "Effects", Theme::cyan);
    Theme::drawPanel (g, browserPanel.toFloat(), "Presets & effects", Theme::gold);
    if (busy)
    {
        auto c = status.getBounds().toFloat().withWidth (24).translated (-30, 0).withSizeKeepingCentre (18, 18);
        juce::Path arc;
        arc.addCentredArc (c.getCentreX(), c.getCentreY(), 8, 8, spin, 0, juce::MathConstants<float>::pi * 1.4f, true);
        g.setColour (Theme::cyan);
        g.strokePath (arc, juce::PathStrokeType (2.5f));
    }
}

void SoundPage::resized()
{
    auto r = getLocalBounds().reduced (16, 10);
    headerRow = r.removeFromTop (40);
    {
        auto h = headerRow;
        playButton.setVisible (false);   // one transport for the whole studio: the bar at the bottom
        stopButton.setVisible (false);
        for (auto* b : { &original, &improved, &mastered }) { b->setBounds (h.removeFromLeft (112).reduced (0, 3)); h.removeFromLeft (4); }
        h.removeFromLeft (10);
        produceButton.setBounds (h.removeFromLeft (230).reduced (0, 2));
        h.removeFromLeft (10);
        importButton.setVisible (songMode);
        checkButton.setVisible (! songMode);
        if (songMode) { importButton.setBounds (h.removeFromRight (220).reduced (0, 3)); h.removeFromRight (8); }
        else { checkButton.setBounds (h.removeFromRight (170).reduced (0, 3)); h.removeFromRight (8); }
        mixAssistButton.setVisible (! songMode);
        if (! songMode) { mixAssistButton.setBounds (h.removeFromRight (180).reduced (0, 3)); h.removeFromRight (8); }
        bvButton.setVisible (false);   // the AI backing vocals / band are retired until our own production engine is ready
        levelButton.setVisible (! songMode);
        if (! songMode) { levelButton.setBounds (h.removeFromRight (170).reduced (0, 3)); h.removeFromRight (8); }
        if (undoLevels.isVisible()) { undoLevels.setBounds (h.removeFromRight (150).reduced (0, 3)); h.removeFromRight (8); }
        cleanButton.setVisible (! songMode);
        restoreButton.setVisible (! songMode && engine.hasOriginalsBackup (engine.getSelectedTake()));
        if (cleanButton.isVisible()) { cleanButton.setBounds (h.removeFromRight (170).reduced (0, 3)); h.removeFromRight (8); }
        if (restoreButton.isVisible()) { restoreButton.setBounds (h.removeFromRight (150).reduced (0, 3)); h.removeFromRight (8); }
        listenInfo.setBounds (h);
    }
    status.setBounds (r.removeFromBottom (26).withTrimmedLeft (36));
    r.removeFromBottom (4);
    r.removeFromTop (8);

    browserPanel = r.removeFromRight (juce::jlimit (260, 340, r.getWidth() / 4)).withTrimmedLeft (8);
    // lanes big enough to see each track's waveform: ~70 px per lane
    // the page fits the screen: a compact arrange, every track as a row, the effects with room for their knobs
    const int lanes = juce::jmax (1, (int) trackList().size());
    const int total = r.getHeight();
    // the effects need ~360 px to show a whole panel: on a short screen the arrange makes way (it's on the Record tab too)
    const bool roomForArrange = total >= 360 + 96 + 8 + 50 + 66;
    timeline.setVisible (roomForArrange);
    if (roomForArrange)
    {
        timeline.setBounds (r.removeFromTop (juce::jlimit (96, juce::jmax (96, total * 18 / 100), 34 + 24 + lanes * 34 + 8)));
        r.removeFromTop (8);
    }
    const int tracksWant = 50 + lanes * 66;
    // every track gets a readable row (name, instrument, preset, meter) - up to 5 without scrolling
    const int tracksMin = 50 + juce::jmin (lanes, 5) * 60;
    const bool pro = showingProView();
    const int rackMin = pro ? juce::jmax (360, r.getHeight() * 62 / 100) : 360;   // an EQ / dynamics screen: the effects get the room, tracks go compact
    rackPanel = r.removeFromBottom (juce::jlimit (juce::jmin (rackMin, r.getHeight() - tracksMin), r.getHeight() - tracksMin, r.getHeight() - tracksWant)).withTrimmedTop (4);
    tracksPanel = r.withTrimmedBottom (4);
    summaryPanel = {};
    summary.setVisible (false);       // the tracks show their presets themselves
    bleedToggle.setVisible (false);   // the guitar comes out of the vocal mic by itself after each take

    {
        auto p = tracksPanel.reduced (12, 10).withTrimmedTop (30);
        trackView.setBounds (p);
        // every track visible at once - no scrolling: full cards when there's room, slim one-line rows when not
        const int fit = cards.isEmpty() ? 100 : (p.getHeight() - 6 * (cards.size() - 1)) / cards.size();
        const int cardH = fit >= 96 ? juce::jmin (104, fit) : juce::jlimit (54, 64, fit);
        trackHolder.setSize (p.getWidth() - (cards.size() * (cardH + 6) > p.getHeight() ? trackView.getScrollBarThickness() : 0),
                             juce::jmax (p.getHeight(), cards.size() * (cardH + 6)));
        for (int i = 0; i < cards.size(); ++i) cards[i]->setBounds (0, i * (cardH + 6), trackHolder.getWidth(), cardH);
        emptyText.setBounds (tracksPanel.reduced (20));
    }
    {
        auto p = rackPanel.reduced (12, 10).withTrimmedTop (30);
        {
            // two separate worlds: SpasiX's presets & effects  |  your professional plugins
            auto mr = p.removeFromTop (34);
            const int mw = juce::jmin (340, (mr.getWidth() - 24) / 4);
            spasixMode.setBounds (mr.removeFromLeft (mw));
            mr.removeFromLeft (8);
            groupsMode.setBounds (mr.removeFromLeft (mw));
            mr.removeFromLeft (8);
            autoMode.setBounds (mr.removeFromLeft (mw));
            mr.removeFromLeft (8);
            proMode.setBounds (mr.removeFromLeft (mw));
            p.removeFromTop (8);
        }
        const bool pro = showPlugins || showGroups || showAutomation;
        if (showGroups || showAutomation)
        {
            for (juce::Component* c : { (juce::Component*) &addEffect, (juce::Component*) &clearRack, (juce::Component*) &rackTitle,
                                        (juce::Component*) &touchLabel, (juce::Component*) &suggestTouches, (juce::Component*) &suggestLabel,
                                        (juce::Component*) &saveVersion, (juce::Component*) &pluginRack })
                c->setVisible (false);
            for (auto* t : touches) t->setVisible (false);
            for (auto& b : suggestButtons) b.setVisible (false);
            for (auto* b : moduleTabs) b->setVisible (false);
            moduleTabArea = {};
            moduleView.setBounds (p);
            groupMixer.setBounds (p);
            automation.setBounds (p);
            layoutModules();
            return;
        }
        for (juce::Component* c : { (juce::Component*) &addEffect, (juce::Component*) &clearRack, (juce::Component*) &rackTitle,
                                    (juce::Component*) &touchLabel, (juce::Component*) &suggestTouches, (juce::Component*) &suggestLabel })
            c->setVisible (! pro);
        for (auto* t : touches) t->setVisible (! pro);
        if (pro)
        {
            for (auto& b : suggestButtons) b.setVisible (false);
            saveVersion.setVisible (false);
            for (auto* b : moduleTabs) b->setVisible (false);
            moduleTabArea = {};
            moduleView.setBounds (p);   // the plugins take the whole panel
            layoutModules();
            return;
        }
        for (auto* b : moduleTabs) b->setVisible (true);
        auto top = p.removeFromTop (30);
        addEffect.setBounds (top.removeFromRight (140).reduced (0, 2));
        top.removeFromRight (6);
        clearRack.setBounds (top.removeFromRight (160).reduced (0, 2));
        top.removeFromRight (6);
        saveVersion.setVisible (! songMode);
        if (! songMode) { saveVersion.setBounds (top.removeFromRight (170).reduced (0, 2)); top.removeFromRight (6); }
        rackTitle.setBounds (top);
        p.removeFromTop (4);
        const bool proScreen = showingProView();
        touchLabel.setVisible (! proScreen); suggestTouches.setVisible (! proScreen); suggestLabel.setVisible (! proScreen);
        for (auto* t : touches) t->setVisible (! proScreen);
        if (proScreen) for (auto& b : suggestButtons) b.setVisible (false);
        if (! proScreen)
        {
            // modern touches: a row of ticks
            auto tr = p.removeFromTop (26);
            touchLabel.setBounds (tr.removeFromLeft (120));
            suggestTouches.setBounds (tr.removeFromRight (190).reduced (0, 2));
            tr.removeFromRight (6);
            const int tw = tr.getWidth() / juce::jmax (1, touches.size());
            for (auto* t : touches) t->setBounds (tr.removeFromLeft (tw));
            const bool on = selected.valid() && selected.track >= 0 && ! songMode;
            for (auto* t : touches) t->setEnabled (on);
            suggestTouches.setEnabled (on);
            p.removeFromTop (4);
        }
        if (! proScreen)
        {
            auto sr = p.removeFromTop (28);
            suggestLabel.setBounds (sr.removeFromLeft (juce::jmin (300, sr.getWidth() / 4)));
            for (auto& b : suggestButtons) if (b.isVisible()) { b.setBounds (sr.removeFromLeft (juce::jmin (300, sr.getWidth() / 3 + 40)).reduced (2, 2)); sr.removeFromLeft (4); }
        }
        p.removeFromTop (4);
        moduleTabArea = p.removeFromTop (30);
        p.removeFromTop (4);
        moduleView.setBounds (p);
        layoutModules();
    }
    {
        auto p = browserPanel.reduced (12, 10).withTrimmedTop (30);
        aiButton.setBounds (p.removeFromTop (36));
        p.removeFromTop (6);
        cubaseButton.setBounds (p.removeFromTop (32));
        p.removeFromTop (6);
        myPluginsButton.setBounds (p.removeFromTop (32));
        p.removeFromTop (6);
        {
            auto pr = p.removeFromTop (32);
            saveProfile.setVisible (! songMode);
            useProfile.setVisible (! songMode);
            if (! songMode)
            {
                saveProfile.setBounds (pr.removeFromLeft (pr.getWidth() / 2 - 3));
                pr.removeFromLeft (6);
                useProfile.setBounds (pr);
                p.removeFromTop (6);
            }
        }
        browserHint.setBounds (p.removeFromTop (34));
        browser.setBounds (p);
    }
    overlay.setBounds (getLocalBounds());
}

void SoundPage::refreshAfterProducer()
{
    for (auto* c : cards) c->refresh();
    rebuildModules();
    resized();
    repaint();
}

void SoundPage::setTouch (const juce::String& effectName, bool on)
{
    if (! selected.valid() || selected.track < 0) return;
    auto rack = rackOf (selected);
    const auto label = "+ " + effectName;
    rack.erase (std::remove_if (rack.begin(), rack.end(), [&] (const ModuleSettings& m) { return juce::String (m.label) == label; }), rack.end());
    if (on)
        for (auto& e : PresetLibrary::effects())
            if (e.name == effectName && ! e.settings.inserts.empty())
            {
                auto m = e.settings.inserts.front();
                m.label = label.toStdString();
                // tuning goes early in the chain (on the clean voice); everything else at the end
                if (m.type == ModuleType::PitchCorrect) rack.insert (rack.begin() + juce::jmin ((int) rack.size(), 1), m);
                else rack.push_back (m);
            }
    setRack (selected, rack, rackNameOf (selected).isEmpty() ? juce::String ("Custom") : rackNameOf (selected));
    rebuildModules();
    setStatus ((on ? "Added " : "Removed ") + effectName + (on ? " on top of " : " from ") + nameOf (selected) + ".  Press BEFORE / AFTER to compare.", Theme::green);
}

void SoundPage::syncTouches()
{
    const auto rack = selected.valid() && selected.track >= 0 ? rackOf (selected) : std::vector<ModuleSettings> {};
    for (auto* t : touches)
    {
        bool on = false;
        for (auto& m : rack) on |= juce::String (m.label) == "+ " + t->getButtonText();
        t->setToggleState (on, juce::dontSendNotification);
    }
}
