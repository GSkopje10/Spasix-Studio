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
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;
    /** How tall each lane may be (Record: big lanes; Mix: compact so the rest of the page has room). */
    void setLaneHeightRange (float minH, float maxH) { minLaneH = minH; maxLaneH = maxH; repaint(); }
    void deleteSelection();

    /** The "+ Add track" lane under the tracks calls this (Record tab). */
    std::function<void()> onAddTrack;
    std::function<void (int track)> onStartOver;   // re-record one track of the take (after asking)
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
        bool fromSession = false;    // a track of the setup (nothing recorded on it yet), not of a take
        bool armed = true;           // a setup line switched off is not recorded
        int input = -1;              // the input it records from (setup tracks)
        juce::String when;           // "Take 3 - 16 Nov 2026 08:45"
    };

    float rowHeight() const;                    // every lane the same, comfortable height; the list scrolls when it is long
    int rowAt (float y) const;                  // index into rows, -2 = the "+ Add track" lane, -1 = nothing
    juce::Rectangle<float> rowBounds (int i) const;
    bool showsAddRow() const    { return onAddTrack != nullptr && editable && ! songsOnly; }
    void showTrackMenu (int rowIndex);
    void renameRow (int rowIndex);
    void setRowColour (int rowIndex, juce::Colour c);
    void setRowKind (int rowIndex, spasix::SourceType kind);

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
    bool scrubbing = false;       // dragging the playhead
    double moveOffset = 0;
    int selTrack = -1;                          // the lane a selection started on (Silence works on that track)
    int selectedRow = -1;                       // the track you clicked (highlighted)
    float scrollY = 0;                          // the lanes scroll when there are many tracks
    juce::Rectangle<float> rulerArea;
    juce::TextButton zoomOut { "-" }, zoomIn { "+" }, zoomFit { "Whole song" }, cutButton { "Cut out" }, silenceButton { "Silence" },
                     keepButton { "Keep only this" }, deleteButton { "Delete" }, fadeInButton { "Fade in" }, fadeOutButton { "Fade out" }, undoButton { "Undo" }, redoButton { "Redo" },
                     duplicateButton { "Duplicate" };
    juce::Label selInfo;
    static constexpr float barH = 34.0f;
    std::vector<float> hist;
    static constexpr float headerW = 236.0f, rulerH = 24.0f, addRowH = 46.0f;
    float minLaneH = 84.0f, maxLaneH = 150.0f;
};
