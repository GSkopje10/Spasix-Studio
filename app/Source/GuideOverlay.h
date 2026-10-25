#pragma once

#include "Pages.h"

/** Big clickable card used by the guide (icon, title, one line of description). */
class ChoiceCard : public juce::Component, private juce::Timer
{
public:
    ChoiceCard (juce::String title, juce::String subtitle, Theme::Icon icon, juce::Colour accent);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override    { if (onClick) onClick(); }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; }
    void mouseExit (const juce::MouseEvent&) override  { hover = false; }
    void setSelected (bool s) { selected = s; }
    std::function<void()> onClick;

private:
    void timerCallback() override;
    juce::String title, subtitle;
    Theme::Icon icon;
    juce::Colour accent;
    bool selected = false, hover = false, drawIcon = true;
    float glow = 0;
};

/** Step-by-step "record a new song" guide shown over the studio. */
class GuideOverlay : public juce::Component
{
public:
    GuideOverlay (AudioEngine& e, std::function<bool()> getShowAtStartup, std::function<void (bool)> setShowAtStartup);
    ~GuideOverlay() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void open();

    /** Called when the guide closes; true = go straight to the Record tab. */
    std::function<void (bool)> onClose;

    struct Step : public juce::Component
    {
        virtual juce::String title() const = 0;
        virtual juce::String subtitle() const = 0;
        virtual void entered() {}
        virtual bool canContinue() const { return true; }
    };

private:
    void showStep (int i);

    AudioEngine& engine;
    juce::OwnedArray<Step> steps;
    int current = 0;
    juce::TextButton back { "Back" }, next { "Next" }, skip { "Skip guide" };
    juce::ToggleButton showAtStart { "Show this guide when SpasiX starts" };
    std::function<bool()> getShow;
    std::function<void (bool)> setShow;
    juce::Rectangle<int> panel;
};
