#pragma once

#include <JuceHeader.h>
#include "AudioEngine.h"
#include "StudioTheme.h"

/** KARAOKE: a stage of its own. Find a song (YouTube or your own karaoke file), your mic live with a professional
    voice (studio sound, concert hall, stage echo...), a mic card that comes alive when your (wireless) mic is
    connected and hears you, your karaoke songs in a list, and one button to record your singing. */
class KaraokePage : public juce::Component, private juce::Timer, private juce::ListBoxModel
{
public:
    explicit KaraokePage (AudioEngine& e);
    ~KaraokePage() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** The voice the mic gets: one of the looks below, shaped by the three big controls. */
    static spasix::ChannelSettings voiceFor (int look, float reverb01, float echo01, float volumeDb);
    static const char* lookName (int i);
    static constexpr int numLooks = 5;

private:
    struct Song { juce::String title; juce::String file; int sung = 0; juce::int64 last = 0; };

    void timerCallback() override;
    int getNumRows() override { return (int) songs.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override { singSong (row); }
    void listBoxItemClicked (int row, const juce::MouseEvent& e) override;

    void enterStage();          // the karaoke session: your mic, live, with the chosen voice
    void applyVoice();
    void searchYouTube();
    void openInBrowser (const juce::URL& url);
    void openKaraokeFile();
    void singSong (int row);
    void rememberSong (const juce::String& title, const juce::String& file);
    void loadSongs();
    void saveSongs();
    void toggleRecord();
    void refreshInputs();

    AudioEngine& engine;
    juce::TextEditor search;
    juce::TextButton youtubeButton { "Find it on YouTube" }, fileButton { "Open a karaoke file..." },
                     recordButton { "RECORD MY SINGING" }, stopSongButton { "Stop the song" };
    juce::ToggleButton hearToggle { "Hear my voice with effects" }, captureToggle { "Also record the YouTube sound" };
    juce::ComboBox inputBox;
    juce::Slider reverb, echo, volume;
    juce::Label reverbLabel { {}, "REVERB" }, echoLabel { {}, "ECHO" }, volumeLabel { {}, "MY VOLUME" }, hint;
    juce::OwnedArray<juce::TextButton> lookButtons;
    juce::ListBox songList { "Karaoke songs", this };
    std::vector<Song> songs;
    std::unique_ptr<juce::FileChooser> chooser;

    int look = 0;
    float level = 0, shownLevel = 0, phase = 0, connectGlow = 0;
    double lastHeardMs = 0;
    bool connected = false;
    juce::Rectangle<float> leftCard, micCard, voiceCard;
};
