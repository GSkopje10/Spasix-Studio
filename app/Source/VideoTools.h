#pragma once

#include <JuceHeader.h>

/** Video in, video out: SpasiX takes the sound out of a video, you mix / master it,
    and the finished sound goes back into the same picture (the video itself is copied, never re-encoded).
    Uses the ffmpeg.exe shipped next to SpasiX Studio.exe. */
namespace VideoTools
{
    bool isVideo (const juce::File& f);
    juce::String videoWildcard();                 // "*.mp4;*.mov;..."

    /** ffmpeg next to the app (or in an ffmpeg folder, or on PATH). Non-existent file if missing. */
    juce::File ffmpeg();
    bool available();

    /** Writes the video's sound as a 48 kHz stereo 24-bit WAV. Returns an error message, empty on success. */
    juce::String extractAudio (const juce::File& video, const juce::File& wavOut);

    /** Where the edited video should go for this source video and export base name. */
    juce::File outputFor (const juce::File& video, const juce::File& folder, const juce::String& baseName);

    /** 320 kbps MP3 copy of a WAV (for sharing). Returns an error message, empty on success. */
    juce::String encodeMp3 (const juce::File& wav, const juce::File& mp3Out);

    /** One small MP3 for sending a take to Claude: the vocal on the LEFT channel, the guitar on the RIGHT, kept fully separate
        (no joint stereo). guitar may be an invalid File (one-mic takes): then a mono MP3. Returns an error message, empty on success. */
    juce::String encodeAnalysisPack (const juce::File& vocal, const juce::File& guitar, const juce::File& mp3Out);

    /** Replaces the video's sound with `audio`. Returns an error message, empty on success. */
    juce::String replaceAudio (const juce::File& video, const juce::File& audio, const juce::File& videoOut);
}
