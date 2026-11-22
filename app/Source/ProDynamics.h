#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "spasix/Modules.h"

/** SPASIX PRO DYNAMICS - see what the compressor / limiter / de-esser / multiband is doing:
    - the compressor's curve: input level across, output level up, the threshold and the ratio as a shape,
      with a moving dot showing where the track is right now
    - a scrolling history of how many dB it holds down (the last ~6 seconds), so you SEE when it works too hard
    - multiband: the three bands side by side, each with its own meter */
class DynamicsGraph : public juce::Component, private juce::Timer
{
public:
    DynamicsGraph (AudioEngine& e, int trackIndex, int moduleIndex, std::function<spasix::ModuleSettings()> getter)
        : engine (e), track (trackIndex), module (moduleIndex), get (std::move (getter))
    {
        for (auto& h : history) h.assign (historyLen, 0.0f);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        const auto m = get();
        auto r = getLocalBounds().toFloat();
        const bool curve = m.type == spasix::ModuleType::Compressor;
        auto hist = r;
        if (curve)
        {
            auto c = hist.removeFromLeft (juce::jmin (hist.getHeight(), hist.getWidth() * 0.32f));
            hist.removeFromLeft (10);
            drawTransfer (g, c, m.comp);
        }
        drawHistory (g, hist, m);
    }

private:
    void timerCallback() override
    {
        const bool playing = engine.getState() == AudioEngine::State::Playing;
        const auto m = get();
        const int lines = m.type == spasix::ModuleType::Multiband ? 3 : 1;
        for (int k = 0; k < lines; ++k)
        {
            const float v = playing ? engine.getModuleMeterDb (track, module, lines == 3 ? k : -1) : 0.0f;
            history[(size_t) k][(size_t) pos] = juce::jlimit (0.0f, 24.0f, v);
        }
        if (playing)
        {
            std::vector<float> x;
            engine.copyAnalyser (false, x, 1024);
            double e = 0; for (float v : x) e = juce::jmax (e, (double) std::abs (v));
            inputDb = (float) juce::Decibels::gainToDecibels (e, -60.0);
        }
        pos = (pos + 1) % historyLen;
        repaint();
    }

    void drawTransfer (juce::Graphics& g, juce::Rectangle<float> r, const spasix::CompressorParams& p)
    {
        g.setColour (Theme::bg0.withAlpha (0.85f));
        g.fillRoundedRectangle (r, 8.0f);
        auto plot = r.reduced (10);
        auto toX = [&] (float db) { return plot.getX() + plot.getWidth() * (db + 60.0f) / 60.0f; };
        auto toY = [&] (float db) { return plot.getBottom() - plot.getHeight() * (db + 60.0f) / 60.0f; };
        g.setColour (Theme::line.withAlpha (0.5f));
        for (float db : { -48.f, -36.f, -24.f, -12.f }) { g.drawVerticalLine ((int) toX (db), plot.getY(), plot.getBottom()); g.drawHorizontalLine ((int) toY (db), plot.getX(), plot.getRight()); }
        g.setColour (Theme::textDim.withAlpha (0.5f));
        g.drawLine (toX (-60), toY (-60), toX (0), toY (0), 1.0f);   // 1:1 - no compression
        juce::Path pth;
        for (float in = -60.0f; in <= 0.0f; in += 0.5f)
        {
            const float out = in - spasix::Compressor::reductionFor (in, p) + p.makeupDb;
            const float y = juce::jlimit (plot.getY(), plot.getBottom(), toY (out));
            if (in == -60.0f) pth.startNewSubPath (toX (in), y); else pth.lineTo (toX (in), y);
        }
        g.setColour (Theme::violet.brighter (0.3f));
        g.strokePath (pth, juce::PathStrokeType (2.2f));
        // threshold
        g.setColour (Theme::gold.withAlpha (0.8f));
        g.drawVerticalLine ((int) toX (p.thresholdDb), plot.getY(), plot.getBottom());
        g.setFont (Theme::font (10.5f, true));
        g.drawText ("threshold", (int) toX (p.thresholdDb) + 3, (int) plot.getY(), 70, 12, juce::Justification::left);
        // where the track is now
        if (engine.getState() == AudioEngine::State::Playing && inputDb > -59.0f)
        {
            const float out = inputDb - spasix::Compressor::reductionFor (inputDb, p) + p.makeupDb;
            g.setColour (Theme::cyan);
            g.fillEllipse (toX (inputDb) - 5, juce::jlimit (plot.getY(), plot.getBottom(), toY (out)) - 5, 10, 10);
        }
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (10.5f));
        g.drawText ("in -> out   " + juce::String (p.ratio, 1) + ":1", plot.removeFromBottom (14), juce::Justification::right);
    }

    void drawHistory (juce::Graphics& g, juce::Rectangle<float> r, const spasix::ModuleSettings& m)
    {
        g.setColour (Theme::bg0.withAlpha (0.85f));
        g.fillRoundedRectangle (r, 8.0f);
        auto plot = r.reduced (10, 8);
        const float range = 12.0f;
        g.setFont (Theme::font (10.5f));
        for (float db : { 3.f, 6.f, 9.f })
        {
            const float y = plot.getY() + plot.getHeight() * db / range;
            g.setColour (Theme::line.withAlpha (0.5f));
            g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
            g.setColour (Theme::textDim);
            g.drawText ("-" + juce::String ((int) db) + " dB", (int) plot.getRight() - 44, (int) y - 12, 42, 11, juce::Justification::right);
        }
        const int lines = m.type == spasix::ModuleType::Multiband ? 3 : 1;
        const juce::Colour cols[] = { Theme::red, Theme::gold, Theme::cyan };
        const juce::String names[] = { "low", "mid", "high" };
        float now[3] = { 0, 0, 0 };
        for (int k = 0; k < lines; ++k)
        {
            juce::Path p;
            const auto& h = history[(size_t) k];
            for (int i = 0; i < historyLen; ++i)
            {
                const float v = h[(size_t) ((pos + i) % historyLen)];
                const float x = plot.getX() + plot.getWidth() * (float) i / (float) (historyLen - 1);
                const float y = plot.getY() + plot.getHeight() * juce::jmin (1.0f, v / range);
                if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            now[k] = h[(size_t) ((pos + historyLen - 1) % historyLen)];
            const auto c = lines == 1 ? Theme::gold : cols[k];
            juce::Path f (p);
            f.lineTo (plot.getRight(), plot.getY());
            f.lineTo (plot.getX(), plot.getY());
            f.closeSubPath();
            g.setColour (c.withAlpha (0.16f));
            g.fillPath (f);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (1.6f));
        }
        g.setColour (Theme::text);
        g.setFont (Theme::font (12.0f, true));
        juce::String label;
        if (lines == 3) label << "holding down:  low " << juce::String (now[0], 1) << "   mid " << juce::String (now[1], 1) << "   high " << juce::String (now[2], 1) << " dB";
        else label << (m.type == spasix::ModuleType::DeEsser ? "taming the 's': " : m.type == spasix::ModuleType::Limiter ? "limiting: " : "holding down: ")
                   << juce::String (now[0], 1) << " dB";
        if (engine.getState() != AudioEngine::State::Playing) label = "Press Play - you'll see here how much it works, over the last few seconds.";
        else if (lines == 1 && now[0] > 8.0f) label << "   - a lot: it may sound squashed";
        g.drawText (label, plot.removeFromBottom (16), juce::Justification::left, true);
    }

    static constexpr int historyLen = 180;   // 6 s at 30 fps
    AudioEngine& engine;
    const int track, module;
    std::function<spasix::ModuleSettings()> get;
    std::array<std::vector<float>, 3> history;
    int pos = 0;
    float inputDb = -60.0f;
};
