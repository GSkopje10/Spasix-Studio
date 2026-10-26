#include "ScarlettPanel.h"

using namespace spasix;

namespace
{
    const juce::Colour focusriteRed { 0xffc0141f };
    const juce::Colour focusriteDark { 0xff6e0b12 };

    int signatureOf (const SessionSetup& s)
    {
        int sig = (int) s.mode + 3;
        for (auto& t : s.tracks) sig = sig * 31 + (int) t.source * 7 + t.inputChannel;
        return sig;
    }

    bool isMicSource (SourceType s)
    {
        return s == SourceType::Vocal || s == SourceType::OneMicCombined || s == SourceType::AcousticGuitarMic || s == SourceType::PhoneOrLaptopMic;
    }
}

juce::String ScarlettPanel::modelName (Model m)
{
    switch (m)
    {
        case Model::Solo:    return "Solo";
        case Model::TwoI2:   return "2i2";
        case Model::FourI4:  return "4i4";
        case Model::EightI6: return "8i6";
    }
    return "4i4";
}

ScarlettPanel::ScarlettPanel (AudioEngine& e) : engine (e)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    resetConfirmations();
    startTimerHz (30);
}

int ScarlettPanel::numInputs() const { return 2; }   // every Scarlett here has two front inputs

float ScarlettPanel::levelForInput (int input) const
{
    const auto& s = engine.getSession();
    for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
        if (s.tracks[(size_t) t].inputChannel == input) return engine.getInputPeak (t);
    return 0.0f;
}

void ScarlettPanel::resetConfirmations()
{
    switches.clear();
    const auto& s = engine.getSession();
    sessionSig = signatureOf (s);
    bool needPhantom = false;

    for (int in = 0; in < numInputs(); ++in)
    {
        const TrackSetup* track = nullptr;
        for (auto& t : s.tracks) if (t.inputChannel == in) track = &t;

        const bool used = track != nullptr;
        const bool micInput = used && isMicSource (track->source);
        const bool instInput = used && ! micInput;
        if (micInput && mic == MicType::Condenser) needPhantom = true;

        // the Solo's input 1 is mic-only, input 2 instrument-only
        if (! (model == Model::Solo && in == 0))
            switches.push_back ({ "INST", in, instInput, false, {} });
        if (! (model == Model::Solo && in == 1))
            switches.push_back ({ "AIR", in, micInput && mic == MicType::Dynamic, false, {} });
    }
    switches.push_back ({ "48V", -1, needPhantom, false, {} });
    layoutPanel();
}

bool ScarlettPanel::allSet() const
{
    for (auto& sw : switches) if (! sw.confirmed) return false;
    return true;
}

void ScarlettPanel::timerCallback()
{
    phase += 0.06f;
    if (signatureOf (engine.getSession()) != sessionSig) { resetConfirmations(); if (onChange) onChange(); }
    repaint();
}

void ScarlettPanel::resized() { layoutPanel(); }

void ScarlettPanel::layoutPanel()
{
    auto r = getLocalBounds().toFloat().reduced (8.0f);
    const float h = juce::jmin (r.getHeight() * 0.62f, r.getWidth() / 4.2f);
    body = r.removeFromTop (h).withSizeKeepingCentre (h * 4.2f, h);

    jacks.clear(); knobs.clear();
    auto b = body.reduced (body.getHeight() * 0.12f, body.getHeight() * 0.2f);
    b.removeFromTop (body.getHeight() * 0.08f);
    const float unit = b.getHeight();
    float x = b.getX();
    for (int in = 0; in < numInputs(); ++in)
    {
        jacks.push_back ({ x, b.getY() + unit * 0.12f, unit * 0.76f, unit * 0.76f });
        x += unit * 0.88f;
        knobs.push_back ({ x, b.getY() + unit * 0.2f, unit * 0.6f, unit * 0.6f });
        x += unit * 0.8f;
    }

    // switch column: one column per input for INST/AIR, plus 48V
    const float bw = unit * 0.46f, bh = unit * 0.22f;
    float sx = x + unit * 0.1f;
    for (int in = 0; in < numInputs(); ++in)
    {
        float sy = b.getY() + unit * 0.1f;
        for (auto& sw : switches)
            if (sw.input == in) { sw.bounds = { sx, sy, bw, bh }; sy += bh * 1.6f; }
        sx += bw * 1.25f;
    }
    for (auto& sw : switches) if (sw.input < 0) sw.bounds = { sx, b.getY() + unit * 0.1f, bw, bh };
    knobs.push_back ({ b.getRight() - unit * 2.1f, b.getY() + unit * 0.05f, unit * 0.85f, unit * 0.85f });   // monitor
    jacks.push_back ({ b.getRight() - unit * 1.05f, b.getY() + unit * 0.3f, unit * 0.42f, unit * 0.42f });   // headphones
    knobs.push_back ({ b.getRight() - unit * 0.5f, b.getY() + unit * 0.3f, unit * 0.42f, unit * 0.42f });
}

void ScarlettPanel::mouseUp (const juce::MouseEvent& e)
{
    for (auto& sw : switches)
        if (sw.bounds.expanded (6.0f).contains (e.position))
        {
            sw.confirmed = ! sw.confirmed;
            if (onChange) onChange();
            repaint();
            return;
        }
}

void ScarlettPanel::paint (juce::Graphics& g)
{
    // ---- body: brushed red aluminium
    juce::ColourGradient grad (focusriteRed.brighter (0.15f), body.getX(), body.getY(), focusriteDark, body.getX(), body.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (body, body.getHeight() * 0.1f);
    g.setColour (juce::Colours::white.withAlpha (0.04f));
    for (float y = body.getY() + 3; y < body.getBottom() - 3; y += 3) g.drawHorizontalLine ((int) y, body.getX() + 8, body.getRight() - 8);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.drawRoundedRectangle (body, body.getHeight() * 0.1f, 2.0f);

    const float unit = body.getHeight();
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.setFont (Theme::display (unit * 0.11f));
    g.drawText ("Focusrite", body.reduced (unit * 0.12f, unit * 0.06f).removeFromTop (unit * 0.16f), juce::Justification::topLeft);
    g.setFont (Theme::font (unit * 0.09f, true));
    g.drawText ("Scarlett " + modelName (model), body.reduced (unit * 0.12f, unit * 0.06f).removeFromTop (unit * 0.16f), juce::Justification::topRight);

    // ---- inputs: combo jacks + gain knobs with level halos
    for (int in = 0; in < numInputs() && in < (int) jacks.size(); ++in)
    {
        auto j = jacks[(size_t) in];
        g.setColour (juce::Colour (0xff1a1a1d));
        g.fillEllipse (j);
        g.setColour (juce::Colour (0xff3a3a40));
        g.drawEllipse (j.reduced (2.0f), 2.0f);
        g.setColour (juce::Colours::black);
        g.fillEllipse (j.withSizeKeepingCentre (j.getWidth() * 0.32f, j.getWidth() * 0.32f));   // jack hole
        for (int p = 0; p < 3; ++p)                                                             // XLR pins
        {
            const float a = juce::MathConstants<float>::pi * (0.75f + 0.5f * (float) p);
            g.fillEllipse (juce::Rectangle<float> (unit * 0.05f, unit * 0.05f)
                               .withCentre (j.getCentre() + juce::Point<float> (std::cos (a), std::sin (a)) * j.getWidth() * 0.3f));
        }
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.setFont (Theme::font (unit * 0.07f, true));
        g.drawText (juce::String (in + 1), j.withY (j.getBottom()).withHeight (unit * 0.12f), juce::Justification::centred);

        // halo: green -> amber -> red, glow follows the level
        auto k = knobs[(size_t) in];
        const float level = levelForInput (in);
        const float db = juce::Decibels::gainToDecibels (level, -80.0f);
        const auto halo = db > -3.0f ? Theme::red : (db > -12.0f ? Theme::amber : (db > -50.0f ? Theme::green : juce::Colour (0xff3a3a40)));
        const float glow = juce::jlimit (0.0f, 1.0f, (db + 50.0f) / 50.0f);
        if (glow > 0.05f) Theme::drawGlow (g, k.expanded (unit * 0.05f), halo, unit * 0.12f, glow);
        g.setColour (halo.withAlpha (0.35f + 0.65f * glow));
        g.drawEllipse (k.expanded (unit * 0.04f), unit * 0.035f);
        g.setColour (juce::Colour (0xff141416));
        g.fillEllipse (k);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        const float ang = juce::MathConstants<float>::pi * (-0.75f + 1.5f * 0.6f);
        g.drawLine ({ k.getCentre(), k.getCentre() + juce::Point<float> (std::sin (ang), -std::cos (ang)) * k.getWidth() * 0.4f }, 2.0f);
        g.setFont (Theme::font (unit * 0.07f, true));
        g.drawText ("GAIN", k.withY (k.getBottom() + unit * 0.05f).withHeight (unit * 0.1f), juce::Justification::centred);
    }

    // ---- switches: LEDs show the confirmed state, pulsing gold rings show what still needs doing
    for (auto& sw : switches)
    {
        auto r = sw.bounds;
        const bool ledOn = sw.confirmed && sw.shouldBeOn;
        g.setColour (juce::Colour (0xff1c1c20));
        g.fillRoundedRectangle (r, r.getHeight() * 0.3f);
        auto led = juce::Rectangle<float> (r.getHeight() * 0.36f, r.getHeight() * 0.36f).withCentre ({ r.getX() + r.getHeight() * 0.42f, r.getCentreY() });
        const auto ledColour = sw.label == "48V" ? Theme::red : (sw.label == "AIR" ? Theme::amber : Theme::green);
        if (ledOn) Theme::drawGlow (g, led, ledColour, r.getHeight() * 0.4f, 1.0f);
        g.setColour (ledOn ? ledColour : juce::Colour (0xff404048));
        g.fillEllipse (led);
        g.setColour (juce::Colours::white.withAlpha (0.85f));
        g.setFont (Theme::font (r.getHeight() * 0.5f, true));
        g.drawText (sw.label, r.withTrimmedLeft (r.getHeight() * 0.8f), juce::Justification::centredLeft);

        if (! sw.confirmed)
        {
            const float pulse = 0.5f + 0.5f * std::sin (phase * 2.0f);
            g.setColour (Theme::gold.withAlpha (0.4f + 0.6f * pulse));
            g.drawRoundedRectangle (r.expanded (3.0f + 2.0f * pulse), r.getHeight() * 0.4f, 2.0f);
        }
        else
        {
            g.setColour (Theme::green);
            g.drawRoundedRectangle (r.expanded (2.0f), r.getHeight() * 0.4f, 1.2f);
        }
    }

    // ---- monitor + headphones
    if (knobs.size() > (size_t) numInputs())
    {
        auto m = knobs[(size_t) numInputs()];
        g.setColour (juce::Colour (0xff141416));
        g.fillEllipse (m);
        g.setColour (juce::Colour (0xff4a4a52));
        g.drawEllipse (m, 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.setFont (Theme::font (unit * 0.07f, true));
        g.drawText ("MONITOR", m.withY (m.getBottom() + unit * 0.02f).withHeight (unit * 0.1f), juce::Justification::centred);
    }
    if (jacks.size() > (size_t) numInputs())
    {
        auto hp = jacks.back();
        g.setColour (juce::Colour (0xff1a1a1d)); g.fillEllipse (hp);
        g.setColour (juce::Colours::black); g.fillEllipse (hp.withSizeKeepingCentre (hp.getWidth() * 0.4f, hp.getWidth() * 0.4f));
        auto hk = knobs.back();
        g.setColour (juce::Colour (0xff141416)); g.fillEllipse (hk);
        g.setColour (juce::Colours::white.withAlpha (0.8f));
        g.drawText ("PHONES", hp.getUnion (hk).withY (hk.getBottom() + unit * 0.05f).withHeight (unit * 0.1f), juce::Justification::centred);
    }

    // USB LED: lit when SpasiX is talking to the Scarlett
    auto usb = juce::Rectangle<float> (unit * 0.06f, unit * 0.06f).withCentre ({ body.getRight() - unit * 0.12f, body.getBottom() - unit * 0.1f });
    const bool live = engine.isUsingFocusrite();
    if (live) Theme::drawGlow (g, usb, Theme::green, unit * 0.06f, 0.9f);
    g.setColour (live ? Theme::green : juce::Colour (0xff404048));
    g.fillEllipse (usb);

    // ---- checklist under the panel
    auto list = getLocalBounds().toFloat().reduced (12.0f).withTop (body.getBottom() + 14.0f);
    const auto& s = engine.getSession();
    g.setFont (Theme::font (14.0f));
    for (int in = 0; in < numInputs(); ++in)
    {
        juce::String name = "not used";
        for (auto& t : s.tracks) if (t.inputChannel == in) name = juce::String (t.name);
        juce::String line = "Input " + juce::String (in + 1) + "  (" + name + "):   ";
        for (auto& sw : switches)
            if (sw.input == in) line << sw.label << (sw.shouldBeOn ? " ON" : " off") << (sw.confirmed ? "  [ok]   " : "  [press]   ");
        const float db = juce::Decibels::gainToDecibels (levelForInput (in), -80.0f);
        if (name != "not used") line << "   level " << (db < -60 ? juce::String ("--") : juce::String (juce::roundToInt (db)) + " dB");
        g.setColour (Theme::text);
        g.drawText (line, list.removeFromTop (22.0f), juce::Justification::centredLeft);
    }
    for (auto& sw : switches)
        if (sw.input < 0)
        {
            g.setColour (Theme::text);
            g.drawText (juce::String ("48V phantom power: ") + (sw.shouldBeOn ? "ON (condenser mic)" : "OFF (dynamic mic / guitar)")
                            + (sw.confirmed ? "  [ok]" : "  [press]"), list.removeFromTop (22.0f), juce::Justification::centredLeft);
        }
    list.removeFromTop (6.0f);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f));
    g.drawFittedText ("This picture is a checklist, not a remote control: Focusrite doesn't let any app (SpasiX, Cubase...) read or flip "
                      "INST / AIR / 48V. Press them on the Scarlett itself (or in Focusrite Control 2), then click them here to tick. "
                      "Turn each GAIN knob while singing / playing your loudest part until its halo glows green, never red - SpasiX checks the levels.",
                      list.toNearestInt(), juce::Justification::topLeft, 4);
}
