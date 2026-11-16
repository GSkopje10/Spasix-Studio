#pragma once

#include "GuideOverlay.h"
#include "SoundPage.h"
#include "PoolPage.h"
#include "Updater.h"
#include "BusyOverlay.h"
#include "Producer.h"

/** Animated tab strip: 01 SETUP  02 RECORD  03 AI PRODUCER  04 MIX  05 MASTER */
class TabStrip : public juce::Component, private juce::Timer
{
public:
    TabStrip();
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; }
    void setCurrent (int i);
    void setNames (const juce::StringArray& n) { names = n; current = 0; indicator = 0; repaint(); }
    int getCurrent() const { return current; }
    std::function<void (int)> onChange;

private:
    void timerCallback() override;
    juce::Rectangle<float> tabBounds (int i) const;
    juce::StringArray names { "Setup", "Record", "Song", "AI Producer", "AI Band", "Mix", "Master" };
    int current = 0, hover = -1;
    float indicator = 0;
};

/** The first thing you see: record something, or work on a song / video you already have. */
class HomeScreen : public juce::Component, private juce::Timer
{
public:
    HomeScreen()
    {
        poolButton.setColour (juce::TextButton::buttonColourId, Theme::bg1);
        poolButton.setTooltip ("All your songs, takes, versions and exports - listen, compare, export. No recording needed.");
        poolButton.onClick = [this] { if (onChoose) onChoose (3); };
        addAndMakeVisible (poolButton);
        themeLabel.setFont (Theme::font (12.0f, true));
        themeLabel.setColour (juce::Label::textColourId, Theme::textDim);
        themeLabel.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (themeLabel);
        themeBox.addItemList (Theme::themeNames(), 1);
        themeBox.setSelectedItemIndex (Theme::currentTheme(), juce::dontSendNotification);
        themeBox.setTooltip ("The colours of your studio: pick one to see it right away, then keep it or go back.");
        themeBox.onChange = [this] { if (onTheme) onTheme (themeBox.getSelectedItemIndex()); };
        addAndMakeVisible (themeBox);
        versionLabel.setFont (Theme::font (12.5f, true));
        versionLabel.setColour (juce::Label::textColourId, Theme::textDim);
        versionLabel.setText ("SpasiX Studio " + Updater::versionText(), juce::dontSendNotification);
        addAndMakeVisible (versionLabel);
        updateCheck.setTooltip ("Looks for a newer SpasiX. If there is one, one click installs it - your songs and settings stay.");
        updateCheck.onClick = [this]
        {
            auto& action = updateReady ? onInstallUpdate : onCheckUpdates;
            if (action) action();
        };
        addAndMakeVisible (updateCheck);
        startTimerHz (30);
    }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; }
    void mouseUp (const juce::MouseEvent&) override;
    std::function<void (int choice)> onChoose;   // 0 record, 1 sing over a song, 2 import, 3 the Pool
    std::function<void (int theme)> onTheme;
    std::function<void()> onCheckUpdates, onInstallUpdate;
    /** Shown next to the version: "up to date", "checking...", or a newer version ready (the button then installs it). */
    void setUpdateStatus (const juce::String& status, bool newerReady, const juce::String& newTag = {})
    {
        updateReady = newerReady;
        versionLabel.setText ("SpasiX Studio " + Updater::versionText() + (status.isNotEmpty() ? "   -   " + status : juce::String()), juce::dontSendNotification);
        updateCheck.setButtonText (newerReady ? "Update to " + newTag : juce::String ("Check for updates"));
        updateCheck.setColour (juce::TextButton::buttonColourId, newerReady ? Theme::goldDeep : Theme::bg1);
    }

private:
    void timerCallback() override { t += 1.0f / 30.0f; repaint(); }
    juce::Rectangle<float> cards[3];
    juce::TextButton poolButton { "My songs, takes & exports  (Pool)" };
    juce::Label themeLabel { {}, "STUDIO LOOK" }, versionLabel;
    juce::TextButton updateCheck { "Check for updates" };
    bool updateReady = false;
    juce::ComboBox themeBox;
    int hover = -1;
    float t = 0;
};

/** Puts a new colour theme on the open studio (Main.cpp): the window's content is rebuilt in place, nothing closes.
    previous >= 0: the new studio asks 'Keep this look?' and goes back to `previous` if you say no. */
void rebuildStudioWindow (int theme, int previous);

class MainComponent : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    enum class Mode { Home, Record, Import };
    MainComponent();
    ~MainComponent() override;
    /** Closing: asks to save the song if it has changes (Save / Don't save / Cancel), then calls quit. */
    void requestQuit (std::function<void()> quit);
    void saveProject();
    /** After a live theme switch: keep the new look, or go back to the previous one. */
    void askKeepTheme (int previous);
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void updateNextStep();
    int seenTakes = 0;
    juce::String autoNote;
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void showPage (int i);
    void setMode (Mode m);
    void goTo (juce::Component* page);
    void openCoach();
    Mode mode = Mode::Home;
    std::vector<juce::Component*> modePages;
    void saveSettings();
    juce::PropertiesFile& props();

    // your settings, open before any page is built (the pages read them) and released after the last one is gone
    struct SettingsHolder
    {
        SettingsHolder()
        {
            juce::PropertiesFile::Options opts;
            opts.applicationName = "SpasiX Studio";
            opts.filenameSuffix = ".settings";
            opts.folderName = "SpasiX Studio";
            opts.osxLibrarySubFolder = "Application Support";
            props.setStorageParameters (opts);
            Theme::setSettings (props.getUserSettings());
        }
        ~SettingsHolder() { Theme::setSettings (nullptr); }
        juce::ApplicationProperties props;
    } settingsHolder;
    juce::ApplicationProperties& appProps = settingsHolder.props;

    // installed as the default look-and-feel before any page is constructed
    struct LookAndFeelHolder
    {
        LookAndFeelHolder()  { juce::LookAndFeel::setDefaultLookAndFeel (&lnf); }
        ~LookAndFeelHolder() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
        StudioLookAndFeel lnf;
    } lnfHolder;
    AudioEngine engine;
    TabStrip tabs;
    SetupPage setup { engine };
    RecordPage record { engine };
    SoundPage sound { engine };
    CoachPage coach { engine };   // shown in a window from the Sound page ("AI check my take")
    MasterPage master { engine };
    PoolPage pool { engine };
    std::array<juce::Component*, 5> pages {};
    HomeScreen home;

    std::unique_ptr<GuideOverlay> guide;
    juce::TextButton guideButton { "Guided setup" }, homeButton { "Home" }, saveButton { "Save" }, updateButton { "Update available" };
    void checkForUpdate (bool userAsked);
    void installUpdate();
    BusyOverlay updateOverlay, producerOverlay;
    Producer producer { engine, producerOverlay };
    void runProducer (bool exportToo, bool askWhere = true);
    std::unique_ptr<juce::FileChooser> produceChooser;
    void startProducer (juce::File dest, bool exportToo = true);
    juce::TextButton recButton { "REC" }, playButton { "Play" }, stopButton { "Stop" };
    juce::Label transportInfo, deviceInfo, nextText, volumeLabel { {}, "VOLUME" };
    juce::Slider volume;
    juce::TextButton nextButton, fxButton { "HEARING: AFTER" };
    std::function<void()> nextAction;
    Timeline overview { engine };
    juce::Rectangle<int> nextBar;
    int saveCounter = 0;
    LevelMeter meterL, meterR;
    juce::Rectangle<int> header, transport;
    float t = 0;
};
