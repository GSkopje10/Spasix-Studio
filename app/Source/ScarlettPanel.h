#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** A live drawing of the Focusrite Scarlett front panel.

    - Gain halos light up green / amber / red from the real input levels, like on the hardware.
    - The INST / 48V / AIR buttons SpasiX recommends for this session pulse until you confirm them.
    - Focusrite does not let other software switch the hardware buttons, so you press them on the
      Scarlett and tick them here; SpasiX checks the result with the live levels. */
class ScarlettPanel : public juce::Component, private juce::Timer
{
public:
    enum class Model { Solo, TwoI2, FourI4, EightI6 };
    enum class MicType { Dynamic, Condenser };

    explicit ScarlettPanel (AudioEngine& e);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

    void setModel (Model m)        { model = m; resetConfirmations(); repaint(); }
    void setMicType (MicType m)    { mic = m; resetConfirmations(); repaint(); }
    Model getModel() const         { return model; }
    MicType getMicType() const     { return mic; }

    /** True when every recommended switch is confirmed and every used input has signal in range. */
    bool allSet() const;
    std::function<void()> onChange;

    static juce::String modelName (Model m);

private:
    struct Switch { juce::String label; int input; bool shouldBeOn; bool confirmed = false; juce::Rectangle<float> bounds; };

    void timerCallback() override;
    void resetConfirmations();
    void layoutPanel();
    int  numInputs() const;
    float levelForInput (int input) const;

    AudioEngine& engine;
    Model model = Model::FourI4;
    MicType mic = MicType::Dynamic;
    std::vector<Switch> switches;
    juce::Rectangle<float> body;
    std::vector<juce::Rectangle<float>> jacks, knobs;
    float phase = 0;
    int sessionSig = 0;
};
