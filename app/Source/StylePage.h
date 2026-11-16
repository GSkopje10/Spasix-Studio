#pragma once

#include "Styles.h"

/** Step 1: the sound of the song. One choice, and the AI uses it for every take (vocal + guitar presets, the master). */
class StylePage : public juce::Component, private juce::Timer
{
public:
    StylePage()
    {
        aiButton.setColour (juce::TextButton::buttonColourId, Theme::bg1);
        aiButton.setTooltip ("No fixed style: after each take the AI listens and picks the presets and the master by itself.");
        aiButton.onClick = [this] { pick (-1); };
        nextButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.1f));
        nextButton.onClick = [this] { if (onNext) onNext(); };
        addAndMakeVisible (aiButton);
        addAndMakeVisible (nextButton);
        setMouseCursor (juce::MouseCursor::NormalCursor);
        startTimerHz (30);
    }

    std::function<void()> onNext;       // "Next: Setup"
    std::function<void()> onChosen;     // a style was picked (the Mix / Master pages refresh)

    void paint (juce::Graphics& g) override
    {
        const int chosen = Styles::current();
        g.setColour (Theme::text);
        g.setFont (Theme::display (26.0f));
        g.drawText ("Choose the sound of your song", titleArea, juce::Justification::centredLeft);
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (15.0f));
        g.drawText ("One choice for the whole song: the AI puts these presets on your vocal and guitar after every take, and finishes the master in this style. "
                    "You can still change anything by hand on Mix and Master.", subtitleArea, juce::Justification::topLeft, true);

        for (int i = 0; i < Styles::styleCount; ++i)
        {
            auto r = cards[(size_t) i];
            const auto& st = Styles::styles[i];
            const auto col = juce::Colour (st.colour);
            const bool on = i == chosen, over = i == hover;
            if (on) Theme::drawGlow (g, r, col, 12.0f + 4.0f * pulse, 0.8f);
            if (on)
            {
                juce::ColourGradient grad (col.withAlpha (0.95f), r.getX(), r.getY(), col.darker (0.45f), r.getRight(), r.getBottom(), false);
                g.setGradientFill (grad);
            }
            else g.setColour (Theme::panel.interpolatedWith (col, over ? 0.16f : 0.06f));
            g.fillRoundedRectangle (r, 16.0f);
            g.setColour (col.withAlpha (on ? 1.0f : over ? 0.85f : 0.5f));
            g.drawRoundedRectangle (r.reduced (1.0f), 16.0f, on ? 2.5f : 1.5f);

            const auto ink = on ? Theme::textOn (col) : Theme::text;
            auto in = r.reduced (18.0f, 14.0f);
            // a coloured stripe and the name
            g.setColour (on ? ink : col);
            g.fillRoundedRectangle (in.removeFromTop (5.0f).withWidth (60.0f), 2.5f);
            in.removeFromTop (8.0f);
            auto top = in.removeFromTop (28.0f);
            if (i == 0)
            {
                auto badge = top.removeFromRight (118.0f).reduced (0, 3);
                g.setColour ((on ? ink : col).withAlpha (0.18f));
                g.fillRoundedRectangle (badge, 9.0f);
                g.setColour (on ? ink : col);
                g.setFont (Theme::font (11.0f, true));
                g.drawText ("YOUR FAVOURITE", badge, juce::Justification::centred);
            }
            g.setColour (ink);
            g.setFont (Theme::display (20.0f));
            g.drawFittedText (st.name, top.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            g.setColour (ink.withAlpha (0.85f));
            g.setFont (Theme::font (14.0f));
            g.drawFittedText (st.blurb, in.removeFromTop (40.0f).toNearestInt(), juce::Justification::topLeft, 2, 0.9f);
            in.removeFromTop (6.0f);
            g.setFont (Theme::font (12.5f));
            g.setColour (ink.withAlpha (on ? 0.9f : 0.65f));
            for (auto line : { juce::String ("Vocal:  ") + st.vocal, juce::String ("Guitar:  ") + st.guitar,
                               juce::String ("Master:  ") + Styles::masterTemplates[st.master].name })
                g.drawFittedText (line, in.removeFromTop (18.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            if (on)
            {
                g.setFont (Theme::font (12.5f, true));
                g.setColour (ink);
                g.drawText ("CHOSEN", r.reduced (18.0f, 12.0f).removeFromBottom (18.0f), juce::Justification::bottomRight);
            }
        }

        g.setColour (chosen >= 0 ? Theme::text : Theme::gold);
        g.setFont (Theme::font (15.0f, true));
        g.drawText (chosen >= 0 ? "Your song: " + juce::String (Styles::styles[chosen].name) + "  -  the AI uses it after every take, and Master starts from it."
                                : "No style chosen: the AI listens to each take and decides by itself.",
                    statusArea, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (28, 14);
        titleArea = r.removeFromTop (34).toFloat();
        subtitleArea = r.removeFromTop (44).toFloat();
        r.removeFromTop (8);
        auto bottom = r.removeFromBottom (48);
        nextButton.setBounds (bottom.removeFromRight (200).reduced (0, 4));
        bottom.removeFromRight (12);
        aiButton.setBounds (bottom.removeFromRight (260).reduced (0, 4));
        statusArea = bottom.toFloat();
        r.removeFromBottom (10);
        const int cols = r.getWidth() > 1300 ? 4 : 3;
        const int rows = (Styles::styleCount + cols - 1) / cols;
        const float gap = 16.0f;
        const float w = ((float) r.getWidth() - gap * (float) (cols - 1)) / (float) cols;
        const float h = juce::jmin (240.0f, ((float) r.getHeight() - gap * (float) (rows - 1)) / (float) rows);
        for (int i = 0; i < Styles::styleCount; ++i)
            cards[(size_t) i] = { (float) r.getX() + (float) (i % cols) * (w + gap), (float) r.getY() + (float) (i / cols) * (h + gap), w, h };
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        int h = -1;
        for (int i = 0; i < Styles::styleCount; ++i) if (cards[(size_t) i].contains (e.position)) h = i;
        if (h != hover) { hover = h; setMouseCursor (h >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor); repaint(); }
    }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < Styles::styleCount; ++i) if (cards[(size_t) i].contains (e.position)) { pick (i); return; }
    }

private:
    void pick (int i)
    {
        Styles::choose (i);
        if (onChosen) onChosen();
        repaint();
    }
    void timerCallback() override
    {
        pulse = 0.5f + 0.5f * std::sin ((float) juce::Time::getMillisecondCounter() * 0.004f);
        if (isShowing() && Styles::current() >= 0) repaint (cards[(size_t) Styles::current()].expanded (24.0f).toNearestInt());
    }

    std::array<juce::Rectangle<float>, Styles::styleCount> cards {};
    juce::Rectangle<float> titleArea, subtitleArea, statusArea;
    juce::TextButton aiButton { "No style - the AI decides" }, nextButton { "Next: Setup" };
    int hover = -1;
    float pulse = 0;
};
