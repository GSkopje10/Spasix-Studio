#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** The plugin's own panel (FabFilter, Ozone...) in its own window - exactly as the maker designed it. */
class PluginWindow : public juce::DocumentWindow
{
public:
    explicit PluginWindow (juce::AudioPluginInstance& p)
        : juce::DocumentWindow (p.getName(), Theme::bg1, juce::DocumentWindow::closeButton), plugin (p)
    {
        setUsingNativeTitleBar (true);
        juce::AudioProcessorEditor* ed = p.createEditorIfNeeded();
        if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (p);   // plugins without a panel get sliders
        setContentOwned (ed, true);
        setResizable (ed->isResizable(), false);
        centreWithSize (getWidth(), getHeight());
        setAlwaysOnTop (true);
        setVisible (true);
    }
    ~PluginWindow() override { clearContentComponent(); }   // the editor goes before the plugin
    void closeButtonPressed() override { if (onClose) onClose(); }
    juce::AudioPluginInstance& plugin;
    std::function<void()> onClose;
};

/** Plugins on one track (or the master): add from your installed VST3s, open their panel, switch off, remove. */
class PluginRack : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    explicit PluginRack (AudioEngine& e) : engine (e)
    {
        addButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.1f));
        addButton.onClick = [this] { showAddMenu(); };
        scanButton.onClick = [this] { startScan(); };
        orderButton.setTooltip ("Puts your plugins in the professional order: EQ, de-esser, compressor, saturation, then reverb and delay last");
        orderButton.onClick = [this] { sortChain(); };
        addChildComponent (orderButton);
        folderButton.setTooltip ("Your plugins are somewhere else (e.g. a Steinberg or FabFilter folder)? Pick that folder - SpasiX looks there too, every time.");
        folderButton.onClick = [this]
        {
            folderChooser = std::make_unique<juce::FileChooser> ("The folder with your plugins (e.g. C:\\Program Files\\Steinberg\\VSTPlugins or FabFilter)",
                                                                  juce::File ("C:\\Program Files\\Common Files"));
            folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                        [this] (const juce::FileChooser& fc)
            {
                const auto dir = fc.getResult();
                if (! dir.isDirectory()) return;
                auto folders = extraFolders();
                folders.addIfNotAlreadyThere (dir.getFullPathName());
                if (auto* p = Theme::settings()) { p->setValue ("pluginFolders", folders.joinIntoString (";")); p->saveIfNeeded(); }
                startScan();
            });
        };
        scanButton.setTooltip ("Looks for the VST3 plugins installed on this computer (C:\\Program Files\\Common Files\\VST3) - FabFilter, Ozone, Waves...");
        for (auto* c : std::initializer_list<juce::Component*> { &title, &status, &addButton, &scanButton, &folderButton, &emptyText, &spasixSound, &pluginSound }) addAndMakeVisible (c);
        spasixSound.setTooltip ("Your dry tracks through SpasiX's presets (your plugins rest)");
        pluginSound.setTooltip ("Your dry tracks through ONLY your plugins (FabFilter...) - SpasiX's effects rest on the tracks that have plugins");
        spasixSound.onClick = [this] { engine.setPluginSound (false); syncSwitch(); };
        pluginSound.onClick = [this] { engine.setPluginSound (true); syncSwitch(); };
        title.setFont (Theme::font (13.0f, true));
        status.setFont (Theme::font (12.5f));
        status.setColour (juce::Label::textColourId, Theme::textDim);
        emptyText.setFont (Theme::font (14.0f));
        emptyText.setJustificationType (juce::Justification::centred);
        emptyText.setColour (juce::Label::textColourId, Theme::textDim);
        engine.addChangeListener (this);
        engine.onPluginRemoving = [] (juce::AudioPluginInstance* p) { closeWindowFor (p); };
        refresh();
    }
    ~PluginRack() override { engine.removeChangeListener (this); }

    /** -1 = the master. */
    void setTrack (int t, const juce::String& name)
    {
        track = t;
        trackName = name;
        refresh();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::bg1.withAlpha (0.6f));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto top = r.removeFromTop (30);
        scanButton.setBounds (top.removeFromRight (170).reduced (0, 1));
        top.removeFromRight (8);
        folderButton.setBounds (top.removeFromRight (190).reduced (0, 1));
        top.removeFromRight (8);
        orderButton.setBounds (top.removeFromRight (170).reduced (0, 1));
        top.removeFromRight (8);
        addButton.setBounds (top.removeFromRight (170).reduced (0, 1));
        top.removeFromRight (8);
        title.setBounds (top);
        r.removeFromTop (4);
        {
            auto sw = r.removeFromTop (32);
            spasixSound.setBounds (sw.removeFromLeft (juce::jmin (260, sw.getWidth() / 2 - 4)));
            sw.removeFromLeft (8);
            pluginSound.setBounds (sw.removeFromLeft (juce::jmin (260, sw.getWidth())));
        }
        r.removeFromTop (4);
        status.setBounds (r.removeFromTop (18));
        r.removeFromTop (4);
        emptyText.setBounds (r);
        const int rowH = juce::jlimit (30, 40, rows.isEmpty() ? 40 : r.getHeight() / juce::jmax (1, rows.size()));
        for (auto* row : rows) { row->setBounds (r.removeFromTop (rowH).reduced (0, 2)); }
    }

    /** Closes the panel of a plugin that is going away. */
    static void closeWindowFor (juce::AudioPluginInstance* p)
    {
        auto& wins = windows();
        for (int i = wins.size(); --i >= 0;) if (&wins[i]->plugin == p) wins.remove (i);
    }
    static void closeAllWindows() { windows().clear(); }

private:
    struct Row : public juce::Component
    {
        Row (PluginRack& o, int i) : owner (o), index (i)
        {
            openButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.15f));
            openButton.onClick = [this] { owner.open (index); };
            onButton.setClickingTogglesState (true);
            onButton.onClick = [this] { owner.engine.setPluginBypassed (owner.track, index, ! onButton.getToggleState()); };
            removeButton.setColour (juce::TextButton::buttonColourId, Theme::red.withAlpha (0.35f));
            removeButton.onClick = [this]
            {
                const auto name = nameLabel.getText();
                juce::Component::SafePointer<PluginRack> safe (&owner);
                const int t = owner.track, i = index;
                Theme::confirm ("Remove " + name + "?", "Takes this plugin off - its settings go with it.", "Remove",
                                [safe, t, i] { if (safe != nullptr) safe->engine.removePlugin (t, i); });
            };
            upButton.setTooltip ("Earlier in the chain (the sound goes top to bottom)");
            downButton.setTooltip ("Later in the chain");
            upButton.onClick = [this] { owner.engine.movePlugin (owner.track, index, -1); };
            downButton.onClick = [this] { owner.engine.movePlugin (owner.track, index, 1); };
            for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &openButton, &onButton, &removeButton, &upButton, &downButton }) addAndMakeVisible (c);
            nameLabel.setFont (Theme::font (14.0f, true));
        }
        void paint (juce::Graphics& g) override
        {
            g.setColour (Theme::panelHi);
            g.fillRoundedRectangle (getLocalBounds().toFloat(), 7.0f);
            g.setColour (Theme::violet);
            g.fillRoundedRectangle (getLocalBounds().toFloat().withWidth (4.0f), 2.0f);
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced (10, 3);
            removeButton.setBounds (r.removeFromRight (34)); r.removeFromRight (6);
            downButton.setBounds (r.removeFromRight (34)); r.removeFromRight (4);
            upButton.setBounds (r.removeFromRight (34)); r.removeFromRight (6);
            onButton.setBounds (r.removeFromRight (70)); r.removeFromRight (6);
            openButton.setBounds (r.removeFromRight (140)); r.removeFromRight (10);
            nameLabel.setBounds (r);
        }
        PluginRack& owner;
        int index;
        juce::Label nameLabel;
        juce::TextButton openButton { "Open its panel" }, onButton { "ON" }, removeButton { "X" }, upButton { juce::CharPointer_UTF8 ("\xe2\x96\xb2") }, downButton { juce::CharPointer_UTF8 ("\xe2\x96\xbc") };
    };

    static juce::OwnedArray<PluginWindow>& windows() { static juce::OwnedArray<PluginWindow> w; return w; }

    void syncSwitch()
    {
        const bool pl = engine.isPluginSound();
        spasixSound.setColour (juce::TextButton::buttonColourId, ! pl ? Theme::gold.darker (0.1f) : Theme::bg1);
        spasixSound.setColour (juce::TextButton::textColourOffId, ! pl ? Theme::textOn (Theme::gold) : Theme::text);
        pluginSound.setColour (juce::TextButton::buttonColourId, pl ? Theme::violet : Theme::bg1);
        pluginSound.setColour (juce::TextButton::textColourOffId, pl ? Theme::textOn (Theme::violet) : Theme::text);
        spasixSound.setButtonText (! pl ? "HEARING: SpasiX sound" : "SpasiX sound");
        pluginSound.setButtonText (pl ? "HEARING: Plugin sound" : "Plugin sound (your plugins)");
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        syncSwitch();
        bool same = rows.size() == engine.getNumPlugins (track);
        for (int i = 0; same && i < rows.size(); ++i)
            if (auto* p = engine.getPlugin (track, i)) same = rows[i]->nameLabel.getText().contains (p->getName());
        if (! same) refresh();
        else for (int i = 0; i < rows.size(); ++i) syncRow (*rows[i]);
    }

    void syncRow (Row& row)
    {
        const bool off = engine.isPluginBypassed (track, row.index);
        row.onButton.setToggleState (! off, juce::dontSendNotification);
        row.onButton.setButtonText (off ? "OFF" : "ON");
        row.onButton.setColour (juce::TextButton::buttonOnColourId, Theme::green.darker (0.2f));
    }

    void refresh()
    {
        rows.clear();
        const int n = engine.getNumPlugins (track);
        for (int i = 0; i < n; ++i)
        {
            auto* row = rows.add (new Row (*this, i));
            if (auto* p = engine.getPlugin (track, i))
                row->nameLabel.setText (juce::String (i + 1) + "   " + p->getName() + "   -   " + p->getPluginDescription().manufacturerName, juce::dontSendNotification);
            syncRow (*row);
            addAndMakeVisible (row);
        }
        title.setText (track < 0 ? juce::String ("MASTER PLUGINS  -  after the SpasiX master (e.g. Ozone, Pro-L)")
                                 : "PLUGINS ON " + trackName.toUpperCase() + "  -  top to bottom: EQ, de-esser, compressor, saturation, reverb / delay last", juce::dontSendNotification);
        orderButton.setVisible (n > 1);
        const int found = countEffects();
        if (! scanning)
            status.setText (found == 0 ? juce::String ("No plugins found yet - press 'Find my plugins' (FabFilter, Ozone, Waves... installed as VST3).")
                                       : juce::String (found) + " plugins installed on this computer.  Your own licences - SpasiX uses the copies you installed.",
                            juce::dontSendNotification);
        emptyText.setVisible (n == 0);
        syncSwitch();
        emptyText.setText (found == 0 ? "Press 'Find my plugins' first." : "No plugins here yet - press '+ Add plugin'.", juce::dontSendNotification);
        addButton.setEnabled (found > 0 && ! scanning);
        resized();
        repaint();
    }

    int countEffects() const
    {
        int n = 0;
        for (auto& d : engine.getKnownPlugins().getTypes()) if (! d.isInstrument) ++n;
        return n;
    }

    void showAddMenu()
    {
        // grouped by maker: FabFilter > Pro-Q 3, Pro-C 2...
        auto types = engine.getKnownPlugins().getTypes();
        std::sort (types.begin(), types.end(), [] (const juce::PluginDescription& a, const juce::PluginDescription& b)
        {
            return a.manufacturerName == b.manufacturerName ? a.name < b.name : a.manufacturerName < b.manufacturerName;
        });
        juce::PopupMenu menu;
        juce::StringArray makers;
        std::vector<juce::PopupMenu> subs;
        std::vector<juce::PluginDescription> list;
        for (auto& d : types)
        {
            if (d.isInstrument) continue;   // instruments come with MIDI tracks (later)
            int k = makers.indexOf (d.manufacturerName);
            if (k < 0) { makers.add (d.manufacturerName); subs.emplace_back(); k = makers.size() - 1; }
            subs[(size_t) k].addItem ((int) list.size() + 1, d.name);
            list.push_back (d);
        }
        for (int k = 0; k < makers.size(); ++k) menu.addSubMenu (makers[k].isEmpty() ? juce::String ("Other") : makers[k], subs[(size_t) k]);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton),
                            [safe = juce::Component::SafePointer<PluginRack> (this), list] (int res)
        {
            if (safe == nullptr || res <= 0 || res > (int) list.size()) return;
            const auto err = safe->engine.addPlugin (safe->track, list[(size_t) res - 1]);
            if (err.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "The plugin didn't load", err);
            else
            {
                safe->sortChain();   // a new plugin goes where it belongs (a reverb last, an EQ first)
                const auto name = list[(size_t) res - 1].name;
                for (int i = 0; i < safe->engine.getNumPlugins (safe->track); ++i)
                    if (auto* p = safe->engine.getPlugin (safe->track, i); p != nullptr && p->getName() == name) { safe->open (i); break; }
            }
        });
    }

    void open (int index)
    {
        auto* p = engine.getPlugin (track, index);
        if (p == nullptr) return;
        for (auto* w : windows()) if (&w->plugin == p) { w->toFront (true); return; }
        auto* w = windows().add (new PluginWindow (*p));
        w->onClose = [p] { closeWindowFor (p); };
    }

    // ---- finding the installed plugins: one file per tick, so SpasiX stays responsive
    void startScan()
    {
        auto& fm = engine.getPluginFormats();
        if (fm.getNumFormats() == 0) { status.setText ("This build can't load plugins.", juce::dontSendNotification); return; }
        scanning = true;
        formatIndex = 0;
        scanned = 0;
        nextFormat();
        startTimer (20);
        scanButton.setEnabled (false);
        addButton.setEnabled (false);
    }
    static juce::StringArray extraFolders()
    {
        auto* p = Theme::settings();
        auto a = juce::StringArray::fromTokens (p != nullptr ? p->getValue ("pluginFolders") : juce::String(), ";", "");
        a.removeEmptyStrings();
        return a;
    }
    void nextFormat()
    {
        auto& fm = engine.getPluginFormats();
        scanner.reset();
        while (formatIndex < fm.getNumFormats())
        {
            auto* f = fm.getFormat (formatIndex++);
            const auto deadMans = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                      .getChildFile ("SpasiX Studio").getChildFile ("PluginScan.tmp");
            auto where = f->getDefaultLocationsToSearch();
            // the usual other places (Steinberg's folder, FabFilter's own) and the folders you added
            for (auto& d : { juce::String ("C:\\Program Files\\Steinberg\\VSTPlugins"), juce::String ("C:\\Program Files\\Common Files\\Steinberg\\VST3"),
                             juce::String ("C:\\Program Files\\FabFilter"), juce::String ("C:\\Program Files\\VSTPlugins") })
                if (juce::File (d).isDirectory()) where.addIfNotAlreadyThere (juce::File (d));
            for (auto& d : extraFolders()) if (juce::File (d).isDirectory()) where.addIfNotAlreadyThere (juce::File (d));
            scanner = std::make_unique<juce::PluginDirectoryScanner> (engine.getKnownPlugins(), *f, where, true, deadMans);
            return;
        }
    }
    void timerCallback() override
    {
        if (scanner == nullptr) { finishScan(); return; }
        juce::String name;
        if (! scanner->scanNextFile (true, name)) { nextFormat(); if (scanner == nullptr) finishScan(); return; }
        ++scanned;
        status.setText ("Looking at " + name + "   (" + juce::String (juce::roundToInt (scanner->getProgress() * 100.0f)) + " %)", juce::dontSendNotification);
    }
    void finishScan()
    {
        stopTimer();
        scanner.reset();
        scanning = false;
        engine.saveKnownPlugins();
        scanButton.setEnabled (true);
        refresh();
        const int n = countEffects();
        juce::StringArray makers;
        for (auto& d : engine.getKnownPlugins().getTypes()) if (! d.isInstrument) makers.addIfNotAlreadyThere (d.manufacturerName);
        status.setText (n > 0 ? "Found " + juce::String (n) + " plugins (" + makers.joinIntoString (", ") + "). Press '+ Add plugin' to choose one."
                              : juce::String ("No VST3 plugins found. Install them as VST3 (64-bit), or press 'Add a plugin folder...'."),
                        juce::dontSendNotification);
    }

    AudioEngine& engine;
    int track = 0;
    juce::String trackName;
    juce::Label title, status, emptyText;
    juce::TextButton orderButton { "Put in the right order" };
    /** EQ -> de-esser -> gate -> compressor -> saturation -> modulation -> delay -> reverb -> limiter. */
    static int stageOf (const juce::String& name, const juce::String& cat)
    {
        const auto n = (name + " " + cat).toLowerCase();
        auto has = [&] (std::initializer_list<const char*> ws) { for (auto* w : ws) if (n.contains (w)) return true; return false; };
        if (has ({ "limit", "pro-l", "maximi", "ozone", "l2", "l3" })) return 9;
        if (has ({ "reverb", "verb", "pro-r", "hall", "plate", "room" })) return 8;
        if (has ({ "delay", "echo", "timeless" })) return 7;
        if (has ({ "chorus", "flanger", "phaser", "doubler", "width", "stereo" })) return 6;
        if (has ({ "satur", "saturn", "tape", "tube", "drive", "warm", "exciter" })) return 5;
        if (has ({ "compress", "pro-c", "pro-mb", "multiband", "1176", "la-2", "cla", "leveler" })) return 4;
        if (has ({ "gate", "pro-g", "expander" })) return 3;
        if (has ({ "de-ess", "deess", "pro-ds", "sibil" })) return 2;
        if (has ({ "eq", "pro-q", "filter", "volcano", "simplon", "micro" })) return 1;
        if (has ({ "tune", "pitch", "melodyne" })) return 0;
        return 5;
    }
    void sortChain()
    {
        // simple, safe bubble sort through the engine's own move (the audio never sees a half-sorted chain)
        const int n = engine.getNumPlugins (track);
        for (int pass = 0; pass < n; ++pass)
            for (int i = 0; i + 1 < n; ++i)
            {
                auto* a = engine.getPlugin (track, i);
                auto* b = engine.getPlugin (track, i + 1);
                if (a == nullptr || b == nullptr) continue;
                if (stageOf (a->getName(), a->getPluginDescription().category) > stageOf (b->getName(), b->getPluginDescription().category))
                    engine.movePlugin (track, i, 1);
            }
        refresh();
        status.setText ("In the professional order now: EQ, de-esser, compressor, saturation, reverb / delay last.", juce::dontSendNotification);
    }
    juce::TextButton addButton { "+ Add plugin" }, scanButton { "Find my plugins" }, folderButton { "Add a plugin folder..." }, spasixSound, pluginSound;
    std::unique_ptr<juce::FileChooser> folderChooser;
    juce::OwnedArray<Row> rows;
    std::unique_ptr<juce::PluginDirectoryScanner> scanner;
    int formatIndex = 0, scanned = 0;
    bool scanning = false;
};
