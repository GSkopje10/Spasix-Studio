#include "MainComponent.h"
#include <BinaryData.h>
#include "StudioTheme.h"

class SpasiXApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String&) override
    {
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
            setUsingNativeTitleBar (true);
            setContentOwned (new MainComponent(), true);
            setResizable (true, true);
            setResizeLimits (1180, 760, 4000, 3000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            setFullScreen (true);   // opens maximised; the title bar stays so it can be restored
            setIcon (juce::ImageCache::getFromMemory (BinaryData::logo_header_png, BinaryData::logo_header_pngSize));
        }

        void closeButtonPressed() override { JUCEApplication::getInstance()->systemRequestedQuit(); }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

private:
    std::unique_ptr<MainWindow> window;
};

START_JUCE_APPLICATION (SpasiXApplication)
