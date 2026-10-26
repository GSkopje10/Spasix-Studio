#pragma once

#include <JuceHeader.h>

#include <atomic>

/** Plays SpasiX's output on a second audio device - e.g. Bluetooth headphones while recording from a
    Scarlett. The two devices run on independent clocks (and often different sample rates: 48 kHz
    interface, 44.1 kHz headphones), so audio is passed through a FIFO and resampled, with the ratio
    nudged continuously to keep the FIFO half full (no drift, no clicks). */
class OutputBridge : private juce::AudioIODeviceCallback
{
public:
    OutputBridge();
    ~OutputBridge() override;

    /** Opens the named output device of the given driver type. Returns an error or empty on success. */
    juce::String open (juce::AudioIODeviceType& type, const juce::String& outputName, double sourceRate);
    void close();
    bool isOpen() const                  { return device != nullptr; }
    juce::String getDeviceName() const   { return name; }
    double getDeviceRate() const         { return deviceRate; }
    double getLatencyMs() const;

    /** Called from the main audio callback with the finished stereo mix. */
    void push (const float* l, const float* r, int n) noexcept;

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}

    std::unique_ptr<juce::AudioIODevice> device;
    juce::String name;
    double sourceRate = 48000.0, deviceRate = 48000.0;

    static constexpr int capacity = 1 << 16;
    juce::AbstractFifo fifo { capacity };
    juce::AudioBuffer<float> ring { 2, capacity };
    juce::AudioBuffer<float> temp { 2, 8192 };
    juce::LagrangeInterpolator interpL, interpR;
    std::atomic<bool> primed { false };
    double smoothedFill = 0;
};
