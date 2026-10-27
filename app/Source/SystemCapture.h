#pragma once

#include <JuceHeader.h>

/** Records what the computer is playing - YouTube in the browser, Spotify, anything - to a WAV file,
    so you can sing karaoke straight over a YouTube video and keep the music with your vocal.

    Windows only (WASAPI loopback). On Windows 10 2004 / Windows 11 SpasiX's own sound (your voice in
    the headphones) is left out of the capture; on older Windows everything you hear is captured. */
class SystemCapture : private juce::Thread
{
public:
    SystemCapture();
    ~SystemCapture() override;

    static bool isSupported();

    /** Starts writing to `wav`. Returns an error message, empty when it's running. */
    juce::String start (const juce::File& wav);
    /** Stops and closes the file. */
    void stop();

    bool isCapturing() const          { return isThreadRunning(); }
    /** juce::Time::getMillisecondCounterHiRes() at the file's first sample (0 until audio arrived). */
    double getStartWallMs() const     { return startWallMs.load(); }
    double getSampleRate() const      { return rate.load(); }
    bool excludesSpasiX() const       { return excludesSelf.load(); }
    float getLevel() const            { return level.load(); }
    juce::String getLastError() const { const juce::ScopedLock sl (errLock); return lastError; }

private:
    void run() override;
    void setError (const juce::String& e) { const juce::ScopedLock sl (errLock); lastError = e; }

    juce::File target;
    std::atomic<double> startWallMs { 0 }, rate { 48000 };
    std::atomic<bool> excludesSelf { false }, started { false };
    std::atomic<float> level { 0 };
    juce::CriticalSection errLock;
    juce::String lastError;
    juce::WaitableEvent startedEvent;
};
