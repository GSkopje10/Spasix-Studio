#pragma once

#include <JuceHeader.h>
#include "StudioTheme.h"
#include "LastExport.h"

/** "Something is happening" made obvious: a big card over the page with what's being done, an animated
    progress bar, percent and time, optional Pause / Cancel, and a clear DONE (or error) at the end.
    Used for exporting, mastering and every AI button. Thread-safe progress updates. */
class BusyOverlay : public juce::Component, private juce::Timer
{
public:
    BusyOverlay()
    {
        setInterceptsMouseClicks (true, true);
        pauseButton.onClick = [this]
        {
            paused = ! paused.load();
            pauseButton.setButtonText (paused ? "Resume" : "Pause");
            if (onPause) onPause (paused);
        };
        cancelButton.onClick = [this] { cancelled = true; paused = false; stage = "Stopping..."; if (onCancel) onCancel(); };
        cancelButton.setColour (juce::TextButton::buttonColourId, Theme::red.darker (0.4f));
        okButton.onClick = [this] { hideNow(); };
        okButton.setColour (juce::TextButton::buttonColourId, Theme::green.darker (0.4f));
        openButton.onClick = [this] { if (openFolder.isDirectory()) openFolder.startAsProcess(); };
        openButton.setColour (juce::TextButton::buttonColourId, Theme::cyan.darker (0.5f));
        for (auto* b : { &pauseButton, &cancelButton, &okButton, &openButton }) addChildComponent (b);
        setVisible (false);
    }

    /** Shows the card. `indeterminate`: no percent known (an AI listening). */
    void start (const juce::String& title, bool canPauseAndCancel, bool indeterminate = false)
    {
        heading = title;
        stage = {};
        progress = 0.0f;
        unknown = indeterminate;
        finished = false;
        paused = false;
        cancelled = false;
        startMs = juce::Time::getMillisecondCounterHiRes();
        pauseButton.setButtonText ("Pause");
        pauseButton.setVisible (canPauseAndCancel);
        cancelButton.setVisible (canPauseAndCancel);
        okButton.setVisible (false);
        openButton.setVisible (false);
        setVisible (true);
        toFront (false);
        startTimerHz (30);
        resized();
    }

    void setProgress (float p, const juce::String& what = {})   // any thread
    {
        progress = juce::jlimit (0.0f, 1.0f, p);
        if (what.isNotEmpty()) { const juce::ScopedLock sl (textLock); stage = what; }
    }

    /** The end: a big tick (or a cross) with the result; stays until OK (or a few seconds for short jobs). */
    void finish (bool ok, const juce::String& message, bool autoHide = false)
    {
        finished = true;
        success = ok;
        { const juce::ScopedLock sl (textLock); stage = message; }
        progress = 1.0f;
        pauseButton.setVisible (false);
        cancelButton.setVisible (false);
        okButton.setVisible (true);
        // an export finished during this job: one click opens the folder with the files
        openFolder = ok ? LastExport::since (startMs) : juce::File();
        openButton.setVisible (openFolder.isDirectory());
        if (openFolder.isDirectory()) autoHide = false;
        hideAtMs = autoHide ? juce::Time::getMillisecondCounterHiRes() + 2600.0 : 0.0;
        resized();
        repaint();
    }

    void hideNow() { stopTimer(); setVisible (false); }

    /** For the worker: blocks while paused; false once Cancel was pressed. */
    bool keepGoing()
    {
        while (paused.load() && ! cancelled.load()) juce::Thread::sleep (50);
        return ! cancelled.load();
    }
    bool isCancelled() const { return cancelled.load(); }
    bool isActive() const    { return isVisible() && ! finished; }

    std::function<void (bool)> onPause;
    std::function<void()> onCancel;

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Theme::bg0.withAlpha (0.72f));
        auto c = card.toFloat();
        Theme::drawGlow (g, c, finished ? (success ? Theme::green : Theme::red) : Theme::violet, 20.0f, 0.6f);
        g.setColour (Theme::panelHi);
        g.fillRoundedRectangle (c, 18.0f);
        g.setColour (finished ? (success ? Theme::green : Theme::red) : Theme::violet);
        g.drawRoundedRectangle (c, 18.0f, 2.0f);

        auto r = c.reduced (30, 24);
        auto top = r.removeFromTop (44);
        // spinner / tick / cross
        auto icon = top.removeFromLeft (44).reduced (4);
        if (! finished)
        {
            juce::Path arc;
            arc.addCentredArc (icon.getCentreX(), icon.getCentreY(), icon.getWidth() / 2, icon.getHeight() / 2, phase, 0, juce::MathConstants<float>::pi * 1.4f, true);
            g.setColour (Theme::cyan);
            g.strokePath (arc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        else
        {
            g.setColour (success ? Theme::green : Theme::red);
            g.fillEllipse (icon);
            juce::Path p;
            if (success) { p.startNewSubPath (icon.getX() + 9, icon.getCentreY()); p.lineTo (icon.getCentreX() - 2, icon.getBottom() - 10); p.lineTo (icon.getRight() - 8, icon.getY() + 10); }
            else { p.startNewSubPath (icon.getX() + 10, icon.getY() + 10); p.lineTo (icon.getRight() - 10, icon.getBottom() - 10);
                   p.startNewSubPath (icon.getRight() - 10, icon.getY() + 10); p.lineTo (icon.getX() + 10, icon.getBottom() - 10); }
            g.setColour (Theme::bg0);
            g.strokePath (p, juce::PathStrokeType (4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        top.removeFromLeft (14);
        g.setColour (Theme::text);
        g.setFont (Theme::display (24.0f));
        g.drawText (finished ? (success ? "Done" : "Stopped") : heading, top, juce::Justification::centredLeft, true);

        r.removeFromTop (14);
        juce::String s;
        { const juce::ScopedLock sl (textLock); s = stage; }
        g.setColour (Theme::text.withAlpha (0.9f));
        g.setFont (Theme::font (16.0f));
        g.drawFittedText (s.isEmpty() ? juce::String ("Working...") : s, r.removeFromTop (finished ? juce::jmax (110.0f, r.getHeight() - 60.0f) : 48.0f).toNearestInt(), juce::Justification::topLeft, finished ? 40 : 2, 1.0f);

        if (! finished)
        {
            r.removeFromTop (6);
            auto bar = r.removeFromTop (22);
            g.setColour (Theme::bg1);
            g.fillRoundedRectangle (bar, 11.0f);
            const float p = progress.load();
            auto fill = unknown ? bar.withWidth (bar.getWidth() * 0.3f).withX (bar.getX() + (bar.getWidth() * 0.7f) * (0.5f + 0.5f * std::sin (phase * 0.6f)))
                                : bar.withWidth (juce::jmax (22.0f, bar.getWidth() * p));
            g.setGradientFill (juce::ColourGradient (Theme::violet, fill.getX(), 0, Theme::cyan, fill.getRight(), 0, false));
            g.fillRoundedRectangle (fill, 11.0f);
            // moving stripes so it always looks alive
            g.saveState();
            g.reduceClipRegion (fill.toNearestInt());
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            for (float x = fill.getX() - 40 + std::fmod (phase * 12.0f, 24.0f); x < fill.getRight(); x += 24.0f)
            {
                juce::Path st;
                st.addQuadrilateral (x, fill.getBottom(), x + 12, fill.getBottom(), x + 24, fill.getY(), x + 12, fill.getY());
                g.fillPath (st);
            }
            g.restoreState();
            r.removeFromTop (8);
            const double secs = (juce::Time::getMillisecondCounterHiRes() - startMs) / 1000.0;
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (14.0f, true));
            g.drawText ((unknown ? juce::String() : juce::String (juce::roundToInt (p * 100.0f)) + " %    ")
                          + juce::String ((int) secs / 60) + ":" + juce::String ((int) secs % 60).paddedLeft ('0', 2)
                          + (paused.load() ? "    PAUSED" : ""), r.removeFromTop (20), juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        // a long report (the AI Producer's) gets a taller card, so the buttons never cover the text
        int lines = 0;
        { const juce::ScopedLock sl (textLock); lines = juce::StringArray::fromLines (stage).size(); }
        const int textH = finished ? juce::jlimit (110, getHeight() - 260, lines * 21 + 20) : 48;
        card = getLocalBounds().withSizeKeepingCentre (juce::jmin (finished ? 760 : 640, getWidth() - 40), finished ? textH + 180 : 250);
        auto b = card.reduced (30, 22).removeFromBottom (40);
        if (finished)
        {
            okButton.setBounds (b.removeFromRight (140));
            b.removeFromRight (12);
            openButton.setBounds (b.removeFromRight (220));
        }
        else
        {
            cancelButton.setBounds (b.removeFromRight (130));
            b.removeFromRight (10);
            pauseButton.setBounds (b.removeFromRight (130));
        }
    }

    void mouseDown (const juce::MouseEvent&) override {}   // the page underneath waits

private:
    void timerCallback() override
    {
        phase += 0.12f;
        if (finished && hideAtMs > 0 && juce::Time::getMillisecondCounterHiRes() > hideAtMs) { hideNow(); return; }
        repaint();
    }

    juce::String heading, stage;
    juce::CriticalSection textLock;
    std::atomic<float> progress { 0 };
    std::atomic<bool> paused { false }, cancelled { false };
    bool unknown = false, finished = false, success = true;
    double startMs = 0, hideAtMs = 0;
    float phase = 0;
    juce::Rectangle<int> card;
    juce::TextButton pauseButton { "Pause" }, cancelButton { "Cancel" }, okButton { "OK" }, openButton { "Open folder" };
    juce::File openFolder;
};
