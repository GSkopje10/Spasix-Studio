#pragma once

#include "GuideOverlay.h"
#include "SoundPage.h"
#include "PoolPage.h"
#include "KaraokePage.h"
#include "Updater.h"
#include "BusyOverlay.h"
#include "Producer.h"
#include "StylePage.h"
#include "CrashReport.h"
#include "WindowFrame.h"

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
        {
            // dark looks first, then light ones - the id is the look's number + 1, so the groups never change what is saved
            const auto names = Theme::themeNames();
            themeBox.addSectionHeading ("Dark looks");
            for (int i = 0; i < names.size(); ++i) if (! Theme::isLightTheme (i)) themeBox.addItem (names[i], i + 1);
            themeBox.addSectionHeading ("Light looks");
            for (int i = 0; i < names.size(); ++i) if (Theme::isLightTheme (i)) themeBox.addItem (names[i], i + 1);
        }
        themeBox.setSelectedId (Theme::currentTheme() + 1, juce::dontSendNotification);
        themeBox.setTooltip ("The colours of your studio: pick one and it is on right away - it stays until you pick another.");
        themeBox.onChange = [this] { if (onTheme && themeBox.getSelectedId() > 0) onTheme (themeBox.getSelectedId() - 1); };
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
    std::function<void (int choice)> onChoose;   // 0 record, 1 sing over a song, 2 import, 3 the Pool, 4 karaoke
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
    juce::Rectangle<float> cards[4];
    juce::TextButton poolButton { "My songs, takes & exports  (Pool)" };
    juce::Label themeLabel { {}, "STUDIO LOOK" }, versionLabel;
    juce::TextButton updateCheck { "Check for updates" };
    bool updateReady = false;
    juce::ComboBox themeBox;
    int hover = -1;
    float t = 0;
};

/** A round transport button with a drawn symbol: record, play / pause, stop, back to the start. */
class TransportButton : public juce::Button
{
public:
    enum Kind { Rec, Play, Stop, ToStart };
    TransportButton (Kind k, const juce::String& name) : juce::Button (name), kind (k) { setWantsKeyboardFocus (false); setMouseClickGrabsKeyboardFocus (false); }
    bool playing = false;   // Play shows a pause symbol while the song plays
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (2.0f);
        const auto base = kind == Rec ? Theme::red : kind == Play ? Theme::violet : Theme::textDim;
        const bool lit = kind == Rec ? getToggleState() : kind == Play && playing;
        if (lit) Theme::drawGlow (g, r, base, 10.0f, 0.7f);
        g.setColour (base.darker (kind == Stop || kind == ToStart ? 0.35f : 0.1f).withAlpha (! isEnabled() ? 0.3f : lit ? 1.0f : (down ? 0.95f : over ? 0.92f : 0.82f)));
        g.fillRoundedRectangle (r, r.getHeight() / 2);
        g.setColour (base.brighter (0.4f).withAlpha (isEnabled() ? 0.9f : 0.3f));
        g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() / 2, 1.5f);
        // symbol + word
        auto icon = r.removeFromLeft (r.getHeight()).reduced (r.getHeight() * 0.3f);
        const auto ink = juce::Colours::white.withAlpha (isEnabled() ? 1.0f : 0.5f);
        g.setColour (ink);
        juce::Path p;
        if (kind == Rec) p.addEllipse (icon);
        else if (kind == Stop) p.addRoundedRectangle (icon.reduced (1.0f), 2.0f);
        else if (kind == Play && playing) { p.addRoundedRectangle (icon.withWidth (icon.getWidth() * 0.36f), 1.5f); p.addRoundedRectangle (icon.withTrimmedLeft (icon.getWidth() * 0.64f), 1.5f); }
        else if (kind == Play) p.addTriangle (icon.getX(), icon.getY(), icon.getX(), icon.getBottom(), icon.getRight(), icon.getCentreY());
        else { p.addRectangle (icon.withWidth (icon.getWidth() * 0.18f)); p.addTriangle (icon.getRight(), icon.getY(), icon.getRight(), icon.getBottom(), icon.getX() + icon.getWidth() * 0.2f, icon.getCentreY()); }
        g.fillPath (p);
        g.setFont (Theme::font (14.0f, true));
        g.drawText (kind == Play ? (playing ? "Pause" : "Play") : getName(), r.withTrimmedRight (10), juce::Justification::centred);
    }
private:
    Kind kind;
};

/** Puts a new colour theme on the open studio (Main.cpp): the window's content is rebuilt in place, nothing closes.
    previous >= 0: the new studio asks 'Keep this look?' and goes back to `previous` if you say no. */
void rebuildStudioWindow (int theme, int previous);

class MainComponent : public juce::Component, public juce::FileDragAndDropTarget, private juce::Timer, private juce::ChangeListener, private juce::FocusChangeListener
{
public:
    enum class Mode { Home, Record, Import, Karaoke };
    MainComponent();
    ~MainComponent() override;
    // drop recordings from Windows anywhere on SpasiX: they go into the Pool of the open song
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragEnter (const juce::StringArray&, int, int) override { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dropHover = false; repaint(); }
    void filesDropped (const juce::StringArray& paths, int, int) override;
    void drawDrop (juce::Graphics&);
    // the header is the window's title bar: drag to move, double-click to enlarge / restore
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    juce::ComponentDragger windowDragger;
    bool draggingWindow = false;
    WindowFrame::Buttons windowButtons;
    bool dropHover = false;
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
    StylePage style;
    SetupPage setup { engine };
    RecordPage record { engine };
    SoundPage sound { engine };
    CoachPage coach { engine };   // shown in a window from the Sound page ("AI check my take")
    MasterPage master { engine };
    PoolPage pool { engine };
    KaraokePage karaoke { engine };
    std::array<juce::Component*, 7> pages {};
    HomeScreen home;

    juce::TooltipWindow tooltipWindow { this, 450 };   // hover any button or knob for a short explanation
    std::unique_ptr<GuideOverlay> guide;
    juce::TextButton guideButton { "Guided setup" }, homeButton { "Home" }, saveButton { "Save" }, updateButton { "Update available" }, keysButton { "Shortcuts" };
    void showShortcuts();
    void showWhatsNew();
    void rememberPlace();               // where you are (song, take, tab, position) - for 'pick up where you were'
    void restorePlace (const juce::var& place);
    void offerRecovery (bool crashed, juce::File report);   // once after each update: what's new and how to use it
    void checkForUpdate (bool userAsked);
    void installUpdate();
    BusyOverlay updateOverlay, producerOverlay;
    Producer producer { engine, producerOverlay };
    void runProducer (bool exportToo, bool askWhere = true);
    std::unique_ptr<juce::FileChooser> produceChooser;
    void startProducer (juce::File dest, bool exportToo = true);
    TransportButton recButton { TransportButton::Rec, "REC" }, playButton { TransportButton::Play, "Play" }, stopButton { TransportButton::Stop, "Stop" },
                    toStartButton { TransportButton::ToStart, "Start" };
    void globalFocusChanged (juce::Component* focused) override;
    juce::Label transportInfo, deviceInfo, nextText, volumeLabel { {}, "VOLUME" };
    juce::Slider volume;
    juce::TextButton nextButton, fxButton { "HEARING: PRODUCED" };
    std::function<void()> nextAction;
    Timeline overview { engine };
    juce::Rectangle<int> nextBar;
    int saveCounter = 0;
    LevelMeter meterL, meterR;
    juce::Rectangle<int> header, transport;
    float t = 0;
};
