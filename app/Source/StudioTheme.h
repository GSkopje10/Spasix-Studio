#pragma once

#include <JuceHeader.h>

#include "spasix/Session.h"

#include <functional>

/** SpasiX Studio visual identity: deep midnight surfaces, gold + violet accents, glowing controls. */
namespace Theme
{
    inline juce::Colour bg0       { 0xff07060b };
    inline juce::Colour bg1       { 0xff0e0c16 };
    inline juce::Colour panel     { 0xff151220 };
    inline juce::Colour panelHi   { 0xff1e1a2e };
    inline juce::Colour line      { 0xff2b2541 };
    inline juce::Colour text      { 0xffefeafd };
    inline juce::Colour textDim   { 0xff9a93b6 };
    inline juce::Colour gold      { 0xfff2c46d };
    inline juce::Colour goldDeep  { 0xffc8913a };
    inline juce::Colour violet    { 0xff8b5cf6 };
    inline juce::Colour magenta   { 0xffec4899 };
    inline juce::Colour cyan      { 0xff22d3ee };
    inline juce::Colour green     { 0xff34d399 };
    inline juce::Colour amber     { 0xfffbbf24 };
    inline juce::Colour red       { 0xffff3b5c };

    /** Colour themes: Midnight Gold (the original), Studio Light, Royal Velvet, Ocean Teal, Emerald Lounge.
        Applied before any window is built (SpasiX restarts to switch). */
    juce::StringArray themeNames();
    bool isLightTheme (int index);   // for the picker: light looks and dark looks in their own groups
    void applyTheme (int index);
    bool isLight();   // a bright theme (dark text)
    int currentTheme();
    /** Readable text on top of a coloured button / chip (dark text on light colours, light on dark). */
    juce::Colour textOn (juce::Colour background);

    juce::Font font (float size, bool bold = false);
    juce::Font display (float size);   // headings

    /** Rounded glass panel with soft border and optional title. */
    void drawPanel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title = {}, juce::Colour accent = violet);
    void drawGlow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float radius, float alpha);
    juce::Colour severityColour (int severity);   // spasix::Severity as int

    enum class Icon { Mic, Guitar, MicAndGuitar, OneMic, Phone, Karaoke, Headphones };
    void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour);
    Icon iconFor (spasix::RecordingMode m);
    juce::Colour accentFor (spasix::RecordingMode m);

    /** The SpasiX logo mark (from the app icon). */
    juce::Image logo();

    /** App-wide settings file (set once by the main window). May be null in tests. */
    juce::PropertiesFile* settings();
    /** Which Scarlett input the vocal mic is in (0 = input 1, 1 = input 2), as the user set it. */
    inline int vocalInput() { return settings() != nullptr ? settings()->getIntValue ("vocalInput", 0) : 0; }
    void setSettings (juce::PropertiesFile* p);
    /** Your favourite preset for a kind of track (always first in the AI's top 3, and the AI Producer's choice).
        Your voice: "VIP Vocal - Warm Ballad" until you pick another. */
    inline juce::String favouritePreset (int sourceType)
    {
        const juce::String def = sourceType == 0 ? "VIP Vocal - Warm Ballad" : juce::String();
        return settings() != nullptr ? settings()->getValue ("favPreset" + juce::String (sourceType), def) : def;
    }
    inline void setFavouritePreset (int sourceType, const juce::String& name) { if (settings() != nullptr) settings()->setValue ("favPreset" + juce::String (sourceType), name); }

    /** Yes / Cancel confirmation box; onYes runs only when confirmed. */
    void confirm (const juce::String& title, const juce::String& message, const juce::String& yesText, std::function<void()> onYes);
}

class StudioLookAndFeel : public juce::LookAndFeel_V4
{
public:
    StudioLookAndFeel();

    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override        { return Theme::font (14.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return Theme::font (14.0f, true); }
    juce::Font getLabelFont (juce::Label&) override              { return Theme::font (14.0f); }
    juce::Font getPopupMenuFont() override                       { return Theme::font (14.0f); }
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    juce::Label* createSliderTextBox (juce::Slider&) override;
};

/** Animated vertical or horizontal level meter fed by a getter (linear peak). */
class LevelMeter : public juce::Component, private juce::Timer
{
public:
    explicit LevelMeter (std::function<float()> source, bool vertical = true);
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    std::function<float()> source;
    bool vertical;
    float level = 0, hold = 0;
    int holdFrames = 0;
};

/** Rotary knob with a caption underneath and a value read-out. */
class Knob : public juce::Component
{
public:
    Knob (const juce::String& caption, double min, double max, double def, const juce::String& suffix = {}, double step = 0.1);
    void resized() override;
    void paint (juce::Graphics&) override;

    juce::Slider slider;
    std::function<void (double)> onChange;
    void setValueSilently (double v) { slider.setValue (v, juce::dontSendNotification); }

private:
    juce::String caption;
};

/** Pill-shaped status badge. */
class Badge : public juce::Component
{
public:
    void set (const juce::String& t, juce::Colour c) { text = t; colour = c; repaint(); }
    void paint (juce::Graphics&) override;
private:
    juce::String text;
    juce::Colour colour { Theme::violet };
};

/** Draws a min/max waveform of a mono buffer, with optional highlighted ranges. */
void drawWaveform (juce::Graphics& g, juce::Rectangle<float> area, const juce::AudioBuffer<float>& buffer,
                   juce::Colour colour, double playheadFraction = -1.0);
