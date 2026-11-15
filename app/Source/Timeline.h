#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** Arrange view: bar ruler, one lane per track and per stem (backing vocals, AI band, imported beats),
    live input while recording, playhead, click anywhere to jump there, mute / solo per lane. */
class Timeline : public juce::Component, private juce::Timer
{
public:
    explicit Timeline (AudioEngine& e);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;

    /** Compact mode: just the overview waveform + playhead (for the transport bar). */
    void setCompact (bool c) { compact = c; repaint(); }

    /** Song tab: only show an imported song (and its AI parts), nothing from the recording setup. */
    void setSongsOnly (bool s) { songsOnly = s; repaint(); }
    /** Record tab: never show an imported song there. */
    void setRecordingsOnly (bool r) { recordingsOnly = r; repaint(); }
    void setSessionOnly (bool s)    { sessionOnly = s; repaint(); }

private:
    struct Row
    {
        juce::String name, sub;
        juce::Colour colour;
        int track = -1, stem = -1;   // which engine item this lane shows
        bool mute = false, solo = false;
        int fx = -1;                 // -1 not shown, 0 dry, 1 effects on
    };

    void timerCallback() override;
    std::vector<Row> buildRows() const;
    double lengthSec() const;
    float xForTime (double t, juce::Rectangle<float> lane) const;
    void seekFrom (const juce::MouseEvent&);
    void drawPeaks (juce::Graphics&, juce::Rectangle<float> r, const juce::AudioBuffer<float>& b, juce::Colour c, int cacheKey);

    AudioEngine& engine;
    bool compact = false, songsOnly = false, recordingsOnly = false, sessionOnly = false;
    std::vector<Row> rows;
    juce::Rectangle<float> laneArea;
    std::map<int, std::pair<const void*, std::vector<float>>> peakCache;
    std::vector<float> hist;
    static constexpr float headerW = 190.0f, rulerH = 24.0f;
};
