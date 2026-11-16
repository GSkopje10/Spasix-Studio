#pragma once

#include <optional>

#include "AudioEngine.h"
#include "StudioTheme.h"

/** SpasiX instruments, on the Record tab: pick piano / e-piano / organ / pad / strings / bass / drums and play -
    on a MIDI keyboard, on the computer keyboard (A W S E D F T G Y H U J K = one octave, Z / X = octave down / up),
    or with the mouse. "Record it" makes it a track (a new part on this take, or a new take). */
class InstrumentPanel : public juce::Component, private juce::Timer
{
public:
    explicit InstrumentPanel (AudioEngine& e) : engine (e), keyboard (e.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
    {
        title.setFont (Theme::font (13.0f, true));
        title.setColour (juce::Label::textColourId, Theme::gold);
        addAndMakeVisible (title);
        int i = 0;
        for (auto p : spasix::allInstrumentPatches)
        {
            auto* b = patchButtons.add (new juce::TextButton (spasix::toString (p)));
            b->setClickingTogglesState (true);
            b->setRadioGroupId (4242);
            b->setColour (juce::TextButton::buttonOnColourId, Theme::violet);
            b->onClick = [this, p] { choose (p); };
            b->setToggleState (i == (int) engine.getInstrumentPatch(), juce::dontSendNotification);
            addAndMakeVisible (b);
            ++i;
        }
        keyboard.setAvailableRange (24, 96);
        keyboard.setOctaveForMiddleC (4);   // middle C = C4, as on most keyboards
        keyboard.setKeyPressBaseOctave (5);
        keyboard.setColour (juce::MidiKeyboardComponent::keyDownOverlayColourId, Theme::violet.withAlpha (0.7f));
        keyboard.setColour (juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, Theme::gold.withAlpha (0.35f));
        keyboard.setVelocity (0.8f, true);
        addAndMakeVisible (keyboard);

        const std::pair<int, const char*> pads[] = {
            { spasix::Drum::Kick, "Kick" }, { spasix::Drum::Snare, "Snare" }, { spasix::Drum::ClosedHat, "Hi-hat" }, { spasix::Drum::OpenHat, "Open hat" },
            { spasix::Drum::Clap, "Clap" }, { spasix::Drum::Rim, "Rim" }, { spasix::Drum::LowTom, "Low tom" }, { spasix::Drum::MidTom, "Mid tom" },
            { spasix::Drum::HighTom, "High tom" }, { spasix::Drum::Crash, "Crash" }, { spasix::Drum::Ride, "Ride" }, { spasix::Drum::Shaker, "Shaker" } };
        const char* keys[] = { "Q", "W", "E", "R", "T", "Y", "A", "S", "D", "F", "G", "H" };
        const juce::uint32 cols[] = { 0xffe5484d, 0xffd4a537, 0xff21b5b0, 0xff22d3ee, 0xffe0457b, 0xfff08c2e,
                                      0xff8b5cf6, 0xff7c5cf6, 0xff6a5cf6, 0xfff2c46d, 0xff3b82f6, 0xff2fb67c };
        int k = 0;
        for (auto& [note, name] : pads)
        {
            auto* pad = drumPads.add (new Pad (engine.getKeyboardState(), note, name));
            pad->key = keys[k]; pad->colour = juce::Colour (cols[k]); ++k;
            addChildComponent (pad);
        }

        octDown.onClick = [this] { shiftOctave (-1); };
        octUp.onClick = [this] { shiftOctave (1); };
        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 18);
        volume.setRange (-24.0, 6.0, 0.5);
        volume.setTextValueSuffix (" dB");
        volume.setValue (0.0, juce::dontSendNotification);
        volume.onValueChange = [this] { engine.setInstrumentVolumeDb ((float) volume.getValue()); };
        recordButton.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.3f));
        recordButton.setTooltip ("Makes this instrument a track: on a loaded take it's a new part (you hear the take while you play); otherwise a new take. Then press REC.");
        recordButton.onClick = [this] { if (onRecordIt) onRecordIt (engine.getInstrumentPatch()); };
        closeButton.onClick = [this] { if (onClose) onClose(); };
        midiInfo.setFont (Theme::font (12.0f));
        midiInfo.setColour (juce::Label::textColourId, Theme::textDim);
        for (auto* c : std::initializer_list<juce::Component*> { &octDown, &octUp, &volume, &recordButton, &closeButton, &midiInfo, &octLabel })
            addAndMakeVisible (c);
        octLabel.setFont (Theme::font (12.0f, true));
        octLabel.setJustificationType (juce::Justification::centred);
        updateMode();
    }

    std::function<void (spasix::InstrumentPatch)> onRecordIt;
    std::function<void()> onClose;

    void visibilityChanged() override
    {
        engine.setInstrumentActive (isVisible());
        if (isVisible())
        {
            const auto midi = engine.enableMidiInputs();
            midiInfo.setText (midi.isEmpty() ? "No MIDI keyboard found - play with the computer keys A W S E D F T G Y H U J K (Z / X change the octave) or the mouse."
                                             : "MIDI keyboard: " + midi.joinIntoString (", ") + "   (or the computer keys A-K, Z / X for octaves)",
                              juce::dontSendNotification);
            keyboard.grabKeyboardFocus();
            startTimerHz (30);
        }
        else stopTimer();
    }

    void paint (juce::Graphics& g) override
    {
        Theme::drawPanel (g, getLocalBounds().toFloat(), "SpasiX instruments - play and record", Theme::gold);
        // level meter next to the volume
        auto m = meterArea.toFloat();
        g.setColour (Theme::bg1);
        g.fillRoundedRectangle (m, 3.0f);
        const float lv = juce::jlimit (0.0f, 1.0f, std::sqrt (engine.getInstrumentLevel()));
        g.setColour (lv > 0.95f ? Theme::red : Theme::green);
        g.fillRoundedRectangle (m.withWidth (m.getWidth() * lv), 3.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16, 10);
        r.removeFromTop (30);
        title.setBounds ({});
        auto row = r.removeFromTop (32);
        closeButton.setBounds (row.removeFromRight (150));
        row.removeFromRight (8);
        recordButton.setBounds (row.removeFromRight (230));
        row.removeFromRight (12);
        const int bw = juce::jmax (60, row.getWidth() / juce::jmax (1, patchButtons.size()));
        for (auto* b : patchButtons) { b->setBounds (row.removeFromLeft (bw - 6)); row.removeFromLeft (6); }
        r.removeFromTop (8);
        auto bottom = r.removeFromBottom (26);
        octDown.setBounds (bottom.removeFromLeft (44));
        octLabel.setBounds (bottom.removeFromLeft (90));
        octUp.setBounds (bottom.removeFromLeft (44));
        bottom.removeFromLeft (16);
        auto vol = bottom.removeFromLeft (260);
        volume.setBounds (vol);
        bottom.removeFromLeft (8);
        meterArea = bottom.removeFromLeft (120).reduced (0, 8);
        bottom.removeFromLeft (16);
        midiInfo.setBounds (bottom);
        r.removeFromBottom (8);
        keyboard.setBounds (r);
        keyboard.setKeyWidth ((float) r.getWidth() / 43.0f);   // all six octaves (C1 - C7) fill the width
        keyboard.setLowestVisibleKey (24);
        // drum pads: 2 rows of 6
        auto pads = r;
        const int cols = 6, rowsN = 2;
        const int pw = pads.getWidth() / cols, ph = pads.getHeight() / rowsN;
        for (int i = 0; i < drumPads.size(); ++i)
            drumPads[i]->setBounds (juce::Rectangle<int> (pads.getX() + (i % cols) * pw, pads.getY() + (i / cols) * ph, pw, ph).reduced (4));
    }

private:
    /** A drum pad: press = hit (velocity from how high on the pad you click), release = nothing (drums ring out). */
    struct Pad : public juce::Component
    {
        Pad (juce::MidiKeyboardState& s, int n, const char* label) : state (s), note (n), name (label) {}
        void paint (juce::Graphics& g) override
        {
            // a big coloured pad that flashes and fades every time it's hit (mouse, computer key or MIDI)
            auto r = getLocalBounds().toFloat().reduced (2.0f);
            if (flash > 0.02f) Theme::drawGlow (g, r, colour, 14.0f, flash);
            juce::ColourGradient grad (colour.withAlpha (0.25f + 0.75f * flash), r.getX(), r.getY(),
                                       colour.darker (0.6f).withAlpha (0.35f + 0.6f * flash), r.getRight(), r.getBottom(), false);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (r, 14.0f);
            g.setColour (colour.withAlpha (0.9f));
            g.drawRoundedRectangle (r.reduced (1.0f), 14.0f, 2.0f);
            const auto ink = flash > 0.4f ? Theme::textOn (colour) : Theme::text;
            g.setColour (ink);
            g.setFont (Theme::display (juce::jlimit (14.0f, 26.0f, r.getHeight() * 0.18f)));
            g.drawText (name, r.withTrimmedBottom (r.getHeight() * 0.2f), juce::Justification::centred);
            g.setFont (Theme::font (13.0f, true));
            g.setColour (ink.withAlpha (0.7f));
            g.drawText ("key  " + key, r.reduced (10.0f).removeFromBottom (20.0f), juce::Justification::centred);
        }
        /** Called ~30 times a second: lights up when the drum sounds, then fades. */
        void tick()
        {
            const bool on = state.isNoteOnForChannels (0xffff, note);
            if (on && ! wasOn) flash = 1.0f;
            wasOn = on;
            if (flash > 0.0f) { flash = on ? juce::jmax (flash, 0.75f) : flash * 0.82f; if (flash < 0.02f) flash = 0.0f; repaint(); }
        }
        float flash = 0.0f;
        bool wasOn = false;
        juce::String key;
        juce::Colour colour { 0xffd4a537 };
        void mouseDown (const juce::MouseEvent& e) override
        {
            down = true; repaint();
            const float vel = juce::jlimit (0.3f, 1.0f, 1.0f - e.position.y / (float) juce::jmax (1, getHeight()) * 0.6f);
            state.noteOn (1, note, vel);
        }
        void mouseUp (const juce::MouseEvent&) override { down = false; repaint(); state.noteOff (1, note, 0.0f); }
        juce::MidiKeyboardState& state;
        int note;
        juce::String name;
        bool down = false;
    };

    void choose (spasix::InstrumentPatch p)
    {
        engine.getKeyboardState().allNotesOff (0);
        engine.setInstrumentPatch (p);
        updateMode (p);
        if (p != spasix::InstrumentPatch::DrumKit) keyboard.grabKeyboardFocus();
    }

    void updateMode (std::optional<spasix::InstrumentPatch> p = {})
    {
        const auto patch = p.value_or (engine.getInstrumentPatch());
        const bool drums = patch == spasix::InstrumentPatch::DrumKit;
        keyboard.setVisible (! drums);
        setWantsKeyboardFocus (true);
        if (drums && isShowing()) grabKeyboardFocus();
        if (drums) midiInfo.setText ("Drums: click the pads, hit them on a MIDI keyboard / pad controller, or use the computer keys Q W E R T Y and A S D F G H.", juce::dontSendNotification);
        for (auto* pad : drumPads) pad->setVisible (drums);
        const bool bass = patch == spasix::InstrumentPatch::SynthBass || patch == spasix::InstrumentPatch::FingerBass;
        if (bass && baseOctave > 3) { baseOctave = 3; keyboard.setKeyPressBaseOctave (3); }
        if (! bass && ! drums && baseOctave < 4) { baseOctave = 5; keyboard.setKeyPressBaseOctave (5); }
        octLabel.setText ("Octave " + juce::String (baseOctave - 1), juce::dontSendNotification);
        for (auto* b : { &octDown, &octUp }) b->setVisible (! drums);
        octLabel.setVisible (! drums);
        recordButton.setButtonText ("Record " + juce::String (spasix::toString (patch)) + " as a track");
        resized();
    }

    void shiftOctave (int d)
    {
        const int o = juce::jlimit (1, 7, baseOctave + d);
        baseOctave = o;
        keyboard.setKeyPressBaseOctave (o);
        octLabel.setText ("Octave " + juce::String (o - 1), juce::dontSendNotification);
        keyboard.grabKeyboardFocus();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (engine.getInstrumentPatch() == spasix::InstrumentPatch::DrumKit)
        {
            // drums on the computer: Q W E R T Y = top row of pads, A S D F G H = bottom row
            const juce::String keys ("qwertyasdfgh");
            const int i = keys.indexOfChar (juce::CharacterFunctions::toLowerCase (k.getTextCharacter()));
            if (i >= 0 && i < drumPads.size())
            {
                engine.getKeyboardState().noteOn (1, drumPads[i]->note, 0.85f);
                engine.getKeyboardState().noteOff (1, drumPads[i]->note, 0.0f);   // drums ring out by themselves
                return true;
            }
        }
        if (k.getTextCharacter() == 'z' || k.getTextCharacter() == 'Z') { shiftOctave (-1); return true; }
        if (k.getTextCharacter() == 'x' || k.getTextCharacter() == 'X') { shiftOctave (1); return true; }
        return false;
    }

    void timerCallback() override
    {
        repaint (meterArea);
        for (auto* p : drumPads) if (p->isVisible()) p->tick();
    }

    AudioEngine& engine;
    juce::Label title { {}, "SPASIX INSTRUMENTS" };
    juce::OwnedArray<juce::TextButton> patchButtons;
    juce::MidiKeyboardComponent keyboard;
    juce::OwnedArray<Pad> drumPads;
    juce::TextButton octDown { "-" }, octUp { "+" }, recordButton { "Record it as a track" }, closeButton { "Back to tracks" };
    juce::Label octLabel, midiInfo;
    juce::Slider volume;
    juce::Rectangle<int> meterArea;
    int baseOctave = 5;
};
