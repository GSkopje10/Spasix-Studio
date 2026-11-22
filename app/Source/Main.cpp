#include "MainComponent.h"
#include <BinaryData.h>
#include "StudioTheme.h"
#include "CrashReport.h"
#include "WindowFrame.h"

class SpasiXApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override
    {
        CrashReport::install();   // a crash leaves a report behind (Documents\\SpasiX Studio\\Crash reports)
        CrashReport::context() = "SpasiX Studio v" + getApplicationVersion();
        // the colour theme must be set before any component is built
        juce::PropertiesFile::Options opts;
        opts.applicationName = "SpasiX Studio";
        opts.filenameSuffix = ".settings";
        opts.folderName = "SpasiX Studio";
        opts.osxLibrarySubFolder = "Application Support";
        { juce::PropertiesFile p (opts); Theme::applyTheme (p.getIntValue ("theme", 0)); }
        window = std::make_unique<MainWindow> (getApplicationName());
    }
    void shutdown() override                            { window = nullptr; }

    /** A new theme on the open window: the old studio saves and closes its audio, the new one is built in its place. */
    void rebuildWithTheme (int theme, int previous)
    {
        if (window == nullptr) return;
        window->clearContentComponent();          // the old studio saves its song and settings and lets go of the audio device
        Theme::applyTheme (theme);
        window->setBackgroundColour (Theme::bg0);
        auto* mc = new MainComponent();
        window->setContentOwned (mc, false);      // keep the window's size and place
        if (previous >= 0) mc->askKeepTheme (previous);
    }
    void systemRequestedQuit() override
    {
        if (window != nullptr)
            if (auto* mc = dynamic_cast<MainComponent*> (window->getContentComponent())) { mc->requestQuit ([this] { quit(); }); return; }
        quit();
    }

    class MainWindow : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (const juce::String& name)
            : DocumentWindow (name, Theme::bg0, DocumentWindow::allButtons)
        {
            // SpasiX's own frame: the studio header is the title bar (no white Windows bar)
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setContentOwned (new MainComponent(), false);
            setResizable (true, false);   // drag any edge to resize
            setResizeLimits (1180, 760, 8000, 5000);
            setBounds (WindowFrame::userArea (*this));   // always opens enlarged: the whole screen above the taskbar
            setVisible (true);
            setIcon (juce::ImageCache::getFromMemory (BinaryData::logo_header_png, BinaryData::logo_header_pngSize));
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    std::unique_ptr<MainWindow> window;
};

void rebuildStudioWindow (int theme, int previous)
{
    // after the current click has finished (the old studio is deleted)
    juce::MessageManager::callAsync ([theme, previous]
    {
        if (auto* app = dynamic_cast<SpasiXApplication*> (juce::JUCEApplication::getInstance())) app->rebuildWithTheme (theme, previous);
    });
}

START_JUCE_APPLICATION (SpasiXApplication)
