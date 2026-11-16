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
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void resized() override;

    /** Editing: an edit bar (zoom, cut, silence, keep only, fades, undo / redo); drag on the lanes to select. */
    void setEditable (bool e);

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
        int live = -1;               // >= 0: a new part being added - shows that input live
    };

    void timerCallback() override;
    std::vector<Row> buildRows() const;
    double lengthSec() const;
    double visibleLen() const   { return viewLen > 0 ? juce::jmin (viewLen, lengthSec()) : lengthSec(); }
    double timeForX (float x) const;
    float xForTime (double t, juce::Rectangle<float> lane) const;
    void zoomBy (double factor, double aroundSec);
    void edit (TimelineEdit::Type type);
    bool hasSelection() const   { return selA >= 0 && selB >= 0 && std::abs (selB - selA) > 0.02; }
    void seekFrom (const juce::MouseEvent&);
    void drawPeaks (juce::Graphics&, juce::Rectangle<float> r, const juce::AudioBuffer<float>& b, juce::Colour c, int cacheKey);

    AudioEngine& engine;
    bool compact = false, songsOnly = false, recordingsOnly = false, sessionOnly = false;
    std::vector<Row> rows;
    juce::Rectangle<float> laneArea;
    struct Peaks { const void* data = nullptr; int cols = 0; double vs = -1, vl = -1, len = -1; std::vector<float> v; };
    std::map<int, Peaks> peakCache;
    double viewStart = 0, viewLen = 0;          // 0 = the whole song
    double selA = -1, selB = -1, downT = 0;
    bool selecting = false, editable = false;
    bool moving = false;          // dragging a selected part of one track to a new place
    double moveOffset = 0;
    int selTrack = -1;                          // the lane a selection started on (Silence works on that track)
    juce::Rectangle<float> rulerArea;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" }, zoomFit { "Whole song" }, cutButton { "Cut out" }, silenceButton { "Silence" },
                     keepButton { "Keep only this" }, fadeInButton { "Fade in" }, fadeOutButton { "Fade out" }, undoButton { "Undo" }, redoButton { "Redo" },
                     duplicateButton { "Duplicate" };
    juce::Label selInfo;
    static constexpr float barH = 34.0f;
    std::vector<float> hist;
    static constexpr float headerW = 190.0f, rulerH = 24.0f;
};
