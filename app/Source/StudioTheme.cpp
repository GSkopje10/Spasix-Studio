#include "StudioTheme.h"

namespace Theme
{
    juce::Font font (float size, bool bold)
    {
        return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
    }

    juce::Font display (float size)
    {
        return juce::Font (juce::FontOptions (size, juce::Font::bold).withKerningFactor (0.06f));
    }

    void drawGlow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float radius, float alpha)
    {
        for (int i = 4; i >= 1; --i)
        {
            const float grow = radius * (float) i / 4.0f;
            g.setColour (c.withAlpha (alpha * 0.18f / (float) i));
            g.fillRoundedRectangle (r.expanded (grow), 10.0f + grow);
        }
    }

    void drawPanel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, juce::Colour accent)
    {
        juce::ColourGradient grad (panelHi.withAlpha (0.92f), r.getX(), r.getY(), panel.withAlpha (0.92f), r.getX(), r.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 14.0f);

        // top sheen
        g.setColour (juce::Colours::white.withAlpha (0.035f));
        g.fillRoundedRectangle (r.withHeight (juce::jmin (r.getHeight(), 40.0f)), 14.0f);

        g.setColour (line);
        g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 1.0f);

        if (title.isNotEmpty())
        {
            auto t = r.reduced (18.0f, 12.0f).removeFromTop (22.0f);
            g.setColour (accent);
            g.fillRoundedRectangle (t.removeFromLeft (4.0f).reduced (0, 3.0f), 2.0f);
            t.removeFromLeft (10.0f);
            g.setColour (text);
            g.setFont (display (14.0f));
            g.drawText (title.toUpperCase(), t, juce::Justification::centredLeft);
        }
    }

    juce::Colour severityColour (int s)
    {
        switch (s)
        {
            case 0:  return cyan;
            case 1:  return amber;
            case 2:  return juce::Colour (0xffff7a45);
            default: return red;
        }
    }
}

// ================================================================= look and feel

StudioLookAndFeel::StudioLookAndFeel()
{
    using namespace Theme;
    setColour (juce::ResizableWindow::backgroundColourId, bg0);
    setColour (juce::DocumentWindow::backgroundColourId, bg0);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, bg1);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, line);
    setColour (juce::TextEditor::focusedOutlineColourId, violet);
    setColour (juce::TextEditor::highlightColourId, violet.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, gold);
    setColour (juce::ComboBox::backgroundColourId, bg1);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, line);
    setColour (juce::ComboBox::arrowColourId, gold);
    setColour (juce::PopupMenu::backgroundColourId, panelHi);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, violet.withAlpha (0.5f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::textColourId, text);
    setColour (juce::ScrollBar::thumbColourId, violet.withAlpha (0.5f));
    setColour (juce::Slider::textBoxTextColourId, textDim);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::buttonColourId, panelHi);
    setColour (juce::TextButton::buttonOnColourId, violet);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ToggleButton::tickColourId, gold);
    setColour (juce::ToggleButton::tickDisabledColourId, textDim);
    setColour (juce::AlertWindow::backgroundColourId, panelHi);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::GroupComponent::textColourId, text);
    setColour (juce::GroupComponent::outlineColourId, line);
    setColour (juce::TreeView::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ProgressBar::backgroundColourId, bg1);
    setColour (juce::ProgressBar::foregroundColourId, violet);

    auto scheme = getCurrentColourScheme();
    scheme.setUIColour (ColourScheme::windowBackground, bg0);
    scheme.setUIColour (ColourScheme::widgetBackground, panelHi);
    scheme.setUIColour (ColourScheme::menuBackground, panelHi);
    scheme.setUIColour (ColourScheme::outline, line);
    scheme.setUIColour (ColourScheme::defaultText, text);
    scheme.setUIColour (ColourScheme::defaultFill, violet);
    scheme.setUIColour (ColourScheme::highlightedText, juce::Colours::white);
    scheme.setUIColour (ColourScheme::highlightedFill, violet);
    scheme.setUIColour (ColourScheme::menuText, text);
    setColourScheme (scheme);
}

void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    using namespace Theme;
    auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto c = bounds.getCentre();
    const float angle = start + pos * (end - start);
    const float track = juce::jmax (3.0f, radius * 0.13f);
    const bool hot = s.isMouseOverOrDragging();

    // knob body
    auto body = juce::Rectangle<float> (radius * 1.45f, radius * 1.45f).withCentre (c);
    if (hot) drawGlow (g, body, violet, 8.0f, 0.8f);
    juce::ColourGradient bodyGrad (juce::Colour (0xff2c2742), c.x, body.getY(), juce::Colour (0xff120f1c), c.x, body.getBottom(), false);
    g.setGradientFill (bodyGrad);
    g.fillEllipse (body);
    g.setColour (juce::Colours::white.withAlpha (0.08f));
    g.drawEllipse (body.reduced (1.0f), 1.0f);

    // background arc
    juce::Path bg;
    bg.addCentredArc (c.x, c.y, radius - track * 0.5f, radius - track * 0.5f, 0, start, end, true);
    g.setColour (line);
    g.strokePath (bg, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // value arc: bipolar knobs fill from the centre
    const bool bipolar = s.getMinimum() < 0 && s.getMaximum() > 0;
    const float zeroPos = bipolar ? (float) s.valueToProportionOfLength (0.0) : 0.0f;
    const float from = start + zeroPos * (end - start);
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, radius - track * 0.5f, radius - track * 0.5f, 0, juce::jmin (from, angle), juce::jmax (from, angle), true);
    juce::ColourGradient arcGrad (violet, c.x - radius, c.y, gold, c.x + radius, c.y, false);
    g.setGradientFill (arcGrad);
    g.strokePath (arc, juce::PathStrokeType (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // pointer
    const float pr = body.getWidth() * 0.5f - 5.0f;
    const juce::Point<float> tip (c.x + pr * std::sin (angle), c.y - pr * std::cos (angle));
    const juce::Point<float> base (c.x + pr * 0.35f * std::sin (angle), c.y - pr * 0.35f * std::cos (angle));
    g.setColour (gold);
    g.drawLine ({ base, tip }, 2.5f);
    g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (tip));
}

void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                          juce::Slider::SliderStyle style, juce::Slider& s)
{
    using namespace Theme;
    const bool horiz = style == juce::Slider::LinearHorizontal || style == juce::Slider::LinearBar;
    auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    auto trackR = horiz ? r.withSizeKeepingCentre (r.getWidth(), 6.0f) : r.withSizeKeepingCentre (6.0f, r.getHeight());
    g.setColour (line);
    g.fillRoundedRectangle (trackR, 3.0f);

    auto filled = horiz ? trackR.withRight (pos) : trackR.withTop (pos);
    juce::ColourGradient grad (violet, trackR.getX(), trackR.getBottom(), gold, trackR.getRight(), trackR.getY(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (filled, 3.0f);

    const auto thumbC = horiz ? juce::Point<float> (pos, r.getCentreY()) : juce::Point<float> (r.getCentreX(), pos);
    auto thumb = juce::Rectangle<float> (16.0f, 16.0f).withCentre (thumbC);
    if (s.isMouseOverOrDragging()) drawGlow (g, thumb, gold, 6.0f, 0.9f);
    g.setColour (gold);
    g.fillEllipse (thumb);
    g.setColour (bg0);
    g.fillEllipse (thumb.reduced (5.0f));
}

void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    using namespace Theme;
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const float corner = r.getHeight() * 0.5f;
    const bool on = b.getToggleState();
    auto fill = on ? b.findColour (juce::TextButton::buttonOnColourId) : base;
    if (! b.isEnabled()) fill = fill.withAlpha (0.4f);

    if (on || over) drawGlow (g, r, on ? fill : violet, on ? 7.0f : 4.0f, on ? 0.9f : 0.5f);

    juce::ColourGradient grad (fill.brighter (down ? 0.0f : 0.15f), r.getX(), r.getY(), fill.darker (0.25f), r.getX(), r.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (r, corner);
    g.setColour (on ? fill.brighter (0.4f) : (over ? violet.withAlpha (0.8f) : line));
    g.drawRoundedRectangle (r, corner, 1.0f);
}

void StudioLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                  .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (10, 2), juce::Justification::centred, 1);
}

void StudioLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    using namespace Theme;
    auto r = b.getLocalBounds().toFloat();
    auto sw = r.removeFromLeft (40.0f).withSizeKeepingCentre (36.0f, 20.0f);
    const bool on = b.getToggleState();

    g.setColour (on ? violet : line);
    g.fillRoundedRectangle (sw, 10.0f);
    if (on) drawGlow (g, sw, violet, 4.0f, 0.7f);
    auto knob = juce::Rectangle<float> (16.0f, 16.0f).withCentre ({ on ? sw.getRight() - 10.0f : sw.getX() + 10.0f, sw.getCentreY() });
    g.setColour (on ? gold : (over ? text : textDim));
    g.fillEllipse (knob);

    g.setColour (b.isEnabled() ? text : textDim);
    g.setFont (font (14.0f));
    g.drawText (b.getButtonText(), r.withTrimmedLeft (6.0f), juce::Justification::centredLeft);
}

void StudioLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    using namespace Theme;
    auto r = juce::Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (bg1);
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (box.isMouseOver (true) ? violet : line);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);

    juce::Path arrow;
    const float ax = (float) w - 18.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 5.0f, ay - 2.5f, ax + 5.0f, ay - 2.5f, ax, ay + 3.5f);
    g.setColour (gold);
    g.fillPath (arrow);
}

void StudioLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    g.fillAll (Theme::panelHi);
    g.setColour (Theme::line);
    g.drawRect (0, 0, w, h);
}

juce::Label* StudioLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (Theme::font (12.0f));
    l->setColour (juce::Label::textColourId, Theme::textDim);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    return l;
}

// ================================================================= level meter

LevelMeter::LevelMeter (std::function<float()> s, bool v) : source (std::move (s)), vertical (v) { startTimerHz (40); }

void LevelMeter::timerCallback()
{
    const float target = source ? source() : 0.0f;
    level = target > level ? target : level * 0.86f + target * 0.14f;
    if (level >= hold) { hold = level; holdFrames = 40; }
    else if (--holdFrames < 0) hold *= 0.95f;
    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    using namespace Theme;
    auto r = getLocalBounds().toFloat();
    g.setColour (bg0);
    g.fillRoundedRectangle (r, 3.0f);

    auto toProp = [] (float lin)
    {
        const float db = juce::Decibels::gainToDecibels (lin, -60.0f);
        return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f);
    };
    const float p = toProp (level), hp = toProp (hold);

    juce::ColourGradient grad = vertical
        ? juce::ColourGradient (green, r.getX(), r.getBottom(), red, r.getX(), r.getY(), false)
        : juce::ColourGradient (green, r.getX(), r.getY(), red, r.getRight(), r.getY(), false);
    grad.addColour (0.72, cyan);
    grad.addColour (0.86, amber);
    g.setGradientFill (grad);

    if (vertical)
    {
        g.fillRoundedRectangle (r.withTop (r.getBottom() - r.getHeight() * p), 3.0f);
        g.setColour (hold > 0.99f ? red : text);
        g.fillRect (r.withTop (r.getBottom() - r.getHeight() * hp).withHeight (2.0f));
    }
    else
    {
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * p), 3.0f);
        g.setColour (hold > 0.99f ? red : text);
        g.fillRect (r.withX (r.getX() + r.getWidth() * hp - 2.0f).withWidth (2.0f));
    }
}

// ================================================================= knob

Knob::Knob (const juce::String& c, double min, double max, double def, const juce::String& suffix, double step) : caption (c)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
    slider.setRange (min, max, step);
    slider.setValue (def, juce::dontSendNotification);
    slider.setDoubleClickReturnValue (true, def);
    slider.setTextValueSuffix (suffix);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    slider.onValueChange = [this] { if (onChange) onChange (slider.getValue()); };
    addAndMakeVisible (slider);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromBottom (18);
    slider.setBounds (r);
}

void Knob::paint (juce::Graphics& g)
{
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.0f, true));
    g.drawText (caption.toUpperCase(), getLocalBounds().removeFromBottom (18), juce::Justification::centred);
}

// ================================================================= badge

void Badge::paint (juce::Graphics& g)
{
    if (text.isEmpty()) return;
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (colour.withAlpha (0.18f));
    g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
    g.setColour (colour);
    g.drawRoundedRectangle (r, r.getHeight() * 0.5f, 1.2f);
    g.setFont (Theme::font (13.0f, true));
    g.drawText (text, r, juce::Justification::centred);
}

// ================================================================= waveform

void drawWaveform (juce::Graphics& g, juce::Rectangle<float> area, const juce::AudioBuffer<float>& b, juce::Colour colour, double playhead)
{
    const int n = b.getNumSamples();
    if (n == 0 || area.getWidth() < 2) return;
    const float* d = b.getReadPointer (0);
    const int cols = (int) area.getWidth();
    const float mid = area.getCentreY(), half = area.getHeight() * 0.5f;

    juce::Path p;
    std::vector<float> mx ((size_t) cols, 0.0f);
    for (int c = 0; c < cols; ++c)
    {
        const int s0 = (int) ((long long) c * n / cols), s1 = (int) ((long long) (c + 1) * n / cols);
        float m = 0;
        const int stride = juce::jmax (1, (s1 - s0) / 256);   // sparse scan keeps long takes fast
        for (int i = s0; i < s1; i += stride) m = juce::jmax (m, std::abs (d[i]));
        mx[(size_t) c] = juce::jmin (1.0f, std::sqrt (m));   // sqrt: easier to see quiet parts
    }
    p.startNewSubPath (area.getX(), mid);
    for (int c = 0; c < cols; ++c) p.lineTo (area.getX() + (float) c, mid - mx[(size_t) c] * half);
    for (int c = cols - 1; c >= 0; --c) p.lineTo (area.getX() + (float) c, mid + mx[(size_t) c] * half);
    p.closeSubPath();

    juce::ColourGradient grad (colour.withAlpha (0.95f), area.getX(), area.getY(), colour.withAlpha (0.35f), area.getX(), mid, true);
    g.setGradientFill (grad);
    g.fillPath (p);

    if (playhead >= 0.0 && playhead <= 1.0)
    {
        const float x = area.getX() + (float) playhead * area.getWidth();
        g.setColour (Theme::gold);
        g.fillRect (x - 1.0f, area.getY(), 2.0f, area.getHeight());
        Theme::drawGlow (g, { x - 1.0f, area.getY(), 2.0f, area.getHeight() }, Theme::gold, 4.0f, 0.6f);
    }
}
