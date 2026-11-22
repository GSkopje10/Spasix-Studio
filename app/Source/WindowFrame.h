#pragma once

#include <JuceHeader.h>
#include "StudioTheme.h"

/** SpasiX draws its own window frame: no white Windows title bar - the studio header IS the title bar
    (drag it to move, double-click to enlarge / restore), with minimise / enlarge / close built in. */
namespace WindowFrame
{
    inline juce::Rectangle<int> userArea (const juce::Component& w)
    {
        auto& displays = juce::Desktop::getInstance().getDisplays();
        if (auto* d = displays.getDisplayForRect (w.getScreenBounds())) return d->userArea;   // the screen minus the taskbar
        if (auto* p = displays.getPrimaryDisplay()) return p->userArea;
        return { 0, 0, 1600, 900 };
    }
    inline juce::Rectangle<int>& restoredBounds() { static juce::Rectangle<int> r; return r; }
    inline bool isEnlarged (const juce::Component& w) { return w.getBounds() == userArea (w); }
    inline void enlarge (juce::Component& w)
    {
        if (isEnlarged (w)) return;
        restoredBounds() = w.getBounds();
        w.setBounds (userArea (w));
    }
    inline void toggle (juce::Component& w)
    {
        if (! isEnlarged (w)) { enlarge (w); return; }
        auto area = userArea (w);
        auto r = restoredBounds();
        if (r.isEmpty() || r == area) r = area.withSizeKeepingCentre (area.getWidth() * 3 / 4, area.getHeight() * 3 / 4);
        w.setBounds (r);
    }

    /** minimise / enlarge / close, drawn in the studio's own colours */
    class Buttons : public juce::Component
    {
    public:
        Buttons() { setRepaintsOnMouseActivity (true); }
        void paint (juce::Graphics& g) override
        {
            auto* w = getTopLevelComponent();
            const bool big = w != nullptr && isEnlarged (*w);
            for (int i = 0; i < 3; ++i)
            {
                auto r = slot (i).toFloat();
                const bool over = isMouseOver() && slot (i).contains (getMouseXYRelative());
                if (over)
                {
                    g.setColour (i == 2 ? juce::Colour (0xffe0414f) : Theme::text.withAlpha (0.12f));
                    g.fillRoundedRectangle (r.reduced (2.0f), 8.0f);
                }
                g.setColour (over && i == 2 ? juce::Colours::white : Theme::text.withAlpha (0.85f));
                auto c = r.getCentre();
                const float s = 6.0f;
                if (i == 0) g.drawLine (c.x - s, c.y, c.x + s, c.y, 1.6f);
                else if (i == 1)
                {
                    if (big)
                    {
                        g.drawRect (juce::Rectangle<float> (c.x - s, c.y - s + 3, s * 2 - 3, s * 2 - 3), 1.4f);
                        g.drawLine (c.x - s + 3, c.y - s, c.x + s, c.y - s, 1.4f);
                        g.drawLine (c.x + s, c.y - s, c.x + s, c.y + s - 3, 1.4f);
                    }
                    else g.drawRect (juce::Rectangle<float> (c.x - s, c.y - s, s * 2, s * 2), 1.4f);
                }
                else
                {
                    g.drawLine (c.x - s, c.y - s, c.x + s, c.y + s, 1.6f);
                    g.drawLine (c.x + s, c.y - s, c.x - s, c.y + s, 1.6f);
                }
            }
        }
        void mouseMove (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            auto* w = dynamic_cast<juce::DocumentWindow*> (getTopLevelComponent());
            if (w == nullptr || ! getLocalBounds().contains (e.getPosition())) return;
            for (int i = 0; i < 3; ++i)
                if (slot (i).contains (e.getPosition()))
                {
                    if (i == 0) w->setMinimised (true);
                    else if (i == 1) { toggle (*w); repaint(); }
                    else w->closeButtonPressed();
                }
        }
    private:
        juce::Rectangle<int> slot (int i) const { const int sw = getWidth() / 3; return { i * sw, 0, sw, getHeight() }; }
    };
}
