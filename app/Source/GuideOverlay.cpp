#include "GuideOverlay.h"
#include "ScarlettPanel.h"

using namespace spasix;

// ======================================================================= choice card

ChoiceCard::ChoiceCard (juce::String t, juce::String s, Theme::Icon i, juce::Colour a)
    : title (std::move (t)), subtitle (std::move (s)), icon (i), accent (a)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    startTimerHz (40);
}

void ChoiceCard::timerCallback()
{
    const float target = selected ? 1.0f : (hover ? 0.45f : 0.0f);
    if (std::abs (target - glow) > 0.005f) { glow += (target - glow) * 0.2f; repaint(); }
}

void ChoiceCard::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (8.0f);
    if (glow > 0.01f) Theme::drawGlow (g, r, accent, 10.0f, glow);
    Theme::drawPanel (g, r);
    if (selected)
    {
        g.setColour (accent);
        g.drawRoundedRectangle (r.reduced (0.5f), 14.0f, 2.0f);
    }
    auto inner = r.reduced (14.0f, 12.0f);
    const float iconH = juce::jmin (64.0f, inner.getHeight() * 0.45f);
    Theme::drawIcon (g, icon, inner.removeFromTop (iconH).withSizeKeepingCentre (iconH * 1.6f, iconH), selected ? accent : Theme::textDim);
    inner.removeFromTop (8);
    g.setColour (selected ? accent : Theme::text);
    g.setFont (Theme::display (16.0f));
    g.drawText (title, inner.removeFromTop (22), juce::Justification::centred);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (12.5f));
    g.drawFittedText (subtitle, inner.toNearestInt(), juce::Justification::centredTop, 3, 0.85f);
}

// ======================================================================= shared helpers

namespace
{
    struct GuideState
    {
        bool karaoke = false;
        SoundStyle style = SoundStyle::Pop;
        bool styleChosen = false;
    };

    void styleText (juce::TextEditor& ed, float size = 15.0f)
    {
        ed.setMultiLine (true);
        ed.setReadOnly (true);
        ed.setCaretVisible (false);
        ed.setScrollbarsShown (true);
        ed.setFont (Theme::font (size));
        ed.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        ed.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    }

    void styleCaption (juce::Label& l)
    {
        l.setFont (Theme::font (11.5f, true));
        l.setColour (juce::Label::textColourId, Theme::textDim);
    }

    bool sessionHasGuitar (const SessionSetup& s)
    {
        for (auto& t : s.tracks) if (isGuitar (t.source)) return true;
        return false;
    }

    bool sessionHasVocal (const SessionSetup& s)
    {
        for (auto& t : s.tracks) if (t.source == SourceType::Vocal) return true;
        return false;
    }

    // ------------------------------------------------------------------ 1. what are you recording
    struct WhatStep : public GuideOverlay::Step
    {
        struct Choice { const char* title; const char* sub; Theme::Icon icon; RecordingMode mode; bool karaoke; juce::Colour accent; };

        WhatStep (AudioEngine& e, GuideState& st) : engine (e), state (st)
        {
            const Choice list[] = {
                { "Vocals + Guitar", "Mic and guitar on separate inputs - two clean tracks", Theme::Icon::MicAndGuitar, RecordingMode::SplitRig, false, Theme::violet },
                { "Vocals only", "Just your voice", Theme::Icon::Mic, RecordingMode::VocalOnly, false, Theme::magenta },
                { "Guitar first, then vocal", "Best quality: guitar on mic + pickup (2 lines), then your vocal alone", Theme::Icon::Guitar, RecordingMode::GuitarFirst, false, Theme::green },
                { "Sing over a backing track", "Karaoke-style: load a track and sing on top", Theme::Icon::Karaoke, RecordingMode::VocalOnly, true, Theme::cyan },
                { "Live: one mic for both", "Voice and guitar together through one mic", Theme::Icon::OneMic, RecordingMode::OneMic, false, Theme::gold },
                { "Laptop / internal mic", "No interface needed - one track, demo quality", Theme::Icon::Phone, RecordingMode::QuickSketch, false, Theme::cyan },
            };
            for (const auto& c : list)
            {
                choices.push_back (c);
                auto* card = cards.add (new ChoiceCard (c.title, c.sub, c.icon, c.accent));
                const int idx = cards.size() - 1;
                card->onClick = [this, idx] { choose (idx); };
                addAndMakeVisible (card);
            }
        }

        juce::String title() const override    { return "What are you recording today?"; }
        juce::String subtitle() const override { return "Pick one - SpasiX sets up the tracks, presets and tips for you."; }
        bool canContinue() const override      { return chosen >= 0; }

        void entered() override
        {
            if (chosen < 0)
                for (int i = 0; i < (int) choices.size(); ++i)
                    if (choices[(size_t) i].mode == engine.getSession().mode && ! choices[(size_t) i].karaoke) { chosen = i; break; }
            for (int i = 0; i < cards.size(); ++i) cards[i]->setSelected (i == chosen);
        }

        void choose (int i)
        {
            chosen = i;
            for (int k = 0; k < cards.size(); ++k) cards[k]->setSelected (k == i);
            const auto& c = choices[(size_t) i];
            state.karaoke = c.karaoke;
            auto s = SessionSetup::defaultsFor (c.mode, SourceType::AcousticGuitarDI, Theme::vocalInput());
            s.bpm = engine.getSession().bpm;
            engine.setSession (s);
            if (auto* p = findParentComponentOfClass<GuideOverlay>()) p->resized();   // refresh Next
        }

        void resized() override
        {
            auto r = getLocalBounds();
            const int w = r.getWidth() / 3, h = r.getHeight() / 2;
            for (int i = 0; i < cards.size(); ++i)
                cards[i]->setBounds (r.getX() + (i % 3) * w, r.getY() + (i / 3) * h, w, h);
        }

        AudioEngine& engine;
        GuideState& state;
        std::vector<Choice> choices;
        juce::OwnedArray<ChoiceCard> cards;
        int chosen = -1;
    };

    // ------------------------------------------------------------------ 2. connect
    struct ConnectStep : public GuideOverlay::Step, private juce::ChangeListener
    {
        ConnectStep (AudioEngine& e, GuideState& st) : engine (e), state (st)
        {
            styleText (howTo);
            styleCaption (deviceCaption);
            styleCaption (guitarCaption);
            deviceInfo.setFont (Theme::font (13.0f));
            findButton.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
            findButton.onClick = [this] { status.setText (engine.autoSetup(), juce::dontSendNotification); refresh(); };
            device.onChange = [this]
            {
                const auto n = device.getText();
                if (n.isEmpty() || n == engine.getInputDeviceName()) return;
                if (AudioEngine::isHeadsetMicName (n))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Headset microphone",
                        "The headphones' microphone switches them into 'phone call' mode and everything sounds muffled. "
                        "Record with the Scarlett (or the laptop mic for quick ideas).");
                status.setText (engine.setInputDevice (n), juce::dontSendNotification);
                refresh();
            };
            status.setFont (Theme::font (13.0f));
            status.setColour (juce::Label::textColourId, Theme::textDim);

            const std::pair<const char*, SourceType> types[] = { { "Electric", SourceType::ElectricGuitarDI },
                                                                 { "Acoustic with pickup", SourceType::AcousticGuitarDI },
                                                                 { "Acoustic, no pickup (mic)", SourceType::AcousticGuitarMic } };
            for (auto& t : types)
            {
                auto* b = guitarTypes.add (new juce::TextButton (t.first));
                b->setClickingTogglesState (false);
                const auto src = t.second;
                b->onClick = [this, src] { setGuitarType (src); };
                addChildComponent (b);
            }
            for (auto* c : std::initializer_list<juce::Component*> { &howTo, &deviceCaption, &device, &deviceInfo, &findButton, &status, &guitarCaption })
                addAndMakeVisible (c);
            for (int t = 0; t < AudioEngine::maxTracks; ++t)
            {
                auto* l = trackLabels.add (new juce::Label());
                l->setFont (Theme::font (14.0f, true));
                auto* c = trackInputs.add (new juce::ComboBox());
                c->onChange = [this, t] { setTrackInput (t); };
                addChildComponent (l);
                addChildComponent (c);
            }
            engine.getDeviceManager().addChangeListener (this);
        }

        ~ConnectStep() override { engine.getDeviceManager().removeChangeListener (this); }

        juce::String title() const override    { return "Plug in your gear"; }
        juce::String subtitle() const override { return "Connect the cables, then tell SpasiX where everything is plugged in."; }
        void entered() override                { refresh(); }
        void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

        void setGuitarType (SourceType t)
        {
            auto s = engine.getSession();
            for (auto& tr : s.tracks) if (isGuitar (tr.source)) { tr.source = t; break; }
            engine.setSession (s);
            refresh();
        }

        void setTrackInput (int t)
        {
            auto s = engine.getSession();
            if (t >= (int) s.tracks.size()) return;
            const int ch = trackInputs[t]->getSelectedId() - 1;
            if (ch < 0) return;
            for (int o = 0; o < (int) s.tracks.size(); ++o)
                if (o != t && s.tracks[(size_t) o].inputChannel == ch)
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Input already used",
                        "Each input can only feed one track - use a different input for "
                        + juce::String (s.tracks[(size_t) t].name) + ".");
                    refresh();
                    return;
                }
            s.tracks[(size_t) t].inputChannel = ch;
            engine.setSession (s);
        }

        void refresh()
        {
            const auto& s = engine.getSession();
            juce::String txt;
            const bool guitar = sessionHasGuitar (s), vocal = sessionHasVocal (s);
            switch (s.mode)
            {
                case RecordingMode::SplitRig:
                    txt = "1.  Vocal mic -> Scarlett Input 1 (XLR cable). SM7B / SM58: keep 48V OFF.\n"
                          "2.  Guitar -> Scarlett Input 2 (jack cable) and press the INST button for that input.\n"
                          "3.  Scarlett USB cable -> laptop.\n"
                          "4.  Pick the Scarlett below (or press Find my Scarlett).";
                    break;
                case RecordingMode::VocalOnly:
                    txt = "1.  Vocal mic -> Scarlett Input 1 (XLR cable). Dynamic mics (SM7B / SM58): 48V OFF. Condenser: 48V ON.\n"
                          "2.  Scarlett USB cable -> laptop.\n"
                          "3.  Pick the Scarlett below.";
                    if (state.karaoke) txt << "\n4.  You'll load the backing track in the last step.";
                    break;
                case RecordingMode::GuitarOnly:
                    txt = "1.  Guitar with a pickup -> Scarlett Input 1 (jack cable), press INST.\n"
                          "    Acoustic without a pickup: mic 15-20 cm from where the neck meets the body.\n"
                          "2.  Scarlett USB cable -> laptop.\n"
                          "3.  Pick the Scarlett below and choose your guitar type.";
                    break;
                case RecordingMode::GuitarFirst:
                    txt = "STEP 1 - GUITAR:  studio mic -> Input 1, about 20 cm from the 12th fret, pointing where the neck meets the body.\n"
                          "                       Guitar pickup -> Input 2 (jack cable), press INST.  Both record at once: two dry guitar lines.\n"
                          "STEP 2 - VOCAL:  after the guitar, press 'Record your vocal' - you sing into the same mic over your guitar.\n"
                          "Pick the Scarlett below.";
                    break;
                case RecordingMode::OneMic:
                    txt = "1.  One mic -> Scarlett Input 1, about 25-30 cm away, aimed between your mouth and the guitar's neck joint.\n"
                          "2.  Condenser mics need 48V ON - this mode works best with one.\n"
                          "3.  Pick the Scarlett below.";
                    break;
                case RecordingMode::QuickSketch:
                    txt = "No cables needed. Pick your laptop microphone below, sit 30-50 cm away in a quiet room.";
                    break;
            }
            howTo.setText (txt, false);

            const auto ins = engine.getInputDeviceNames();
            device.clear (juce::dontSendNotification);
            for (int i = 0; i < ins.size(); ++i) device.addItem (ins[i], i + 1);
            device.setText (engine.getInputDeviceName(), juce::dontSendNotification);
            const auto name = engine.getInputDeviceName();
            deviceInfo.setText (name.isEmpty() ? "Nothing selected" : AudioEngine::describeInputDevice (name), juce::dontSendNotification);
            deviceInfo.setColour (juce::Label::textColourId, name.isEmpty() ? Theme::textDim : (AudioEngine::isHeadsetMicName (name) ? Theme::red : Theme::green));

            guitarCaption.setVisible (guitar);
            for (int i = 0; i < guitarTypes.size(); ++i)
            {
                guitarTypes[i]->setVisible (guitar);
                const SourceType t = i == 0 ? SourceType::ElectricGuitarDI : (i == 1 ? SourceType::AcousticGuitarDI : SourceType::AcousticGuitarMic);
                bool on = false;
                for (auto& tr : s.tracks) if (tr.source == t) on = true;
                guitarTypes[i]->setToggleState (on, juce::dontSendNotification);
            }
            juce::ignoreUnused (vocal);

            auto chans = engine.getInputChannelNames();
            for (int i = chans.size(); i < 2; ++i) chans.add ("Input " + juce::String (i + 1));
            for (int t = 0; t < trackLabels.size(); ++t)
            {
                const bool used = t < (int) s.tracks.size();
                trackLabels[t]->setVisible (used);
                trackInputs[t]->setVisible (used);
                if (! used) continue;
                trackLabels[t]->setText (juce::String (s.tracks[(size_t) t].name) + "  ->", juce::dontSendNotification);
                trackInputs[t]->clear (juce::dontSendNotification);
                for (int c = 0; c < chans.size(); ++c) trackInputs[t]->addItem (juce::String (c + 1) + ": " + chans[c], c + 1);
                trackInputs[t]->setSelectedId (s.tracks[(size_t) t].inputChannel + 1, juce::dontSendNotification);
            }
            resized();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            howTo.setBounds (r.removeFromTop (110));
            r.removeFromTop (8);
            deviceCaption.setBounds (r.removeFromTop (18));
            auto line = r.removeFromTop (36);
            device.setBounds (line.removeFromLeft (420).reduced (0, 2));
            line.removeFromLeft (10);
            findButton.setBounds (line.removeFromLeft (170));
            line.removeFromLeft (10);
            deviceInfo.setBounds (line);
            status.setBounds (r.removeFromTop (22));
            r.removeFromTop (6);
            for (int t = 0; t < trackLabels.size(); ++t)
            {
                if (! trackLabels[t]->isVisible()) continue;
                auto l = r.removeFromTop (32);
                trackLabels[t]->setBounds (l.removeFromLeft (170));
                trackInputs[t]->setBounds (l.removeFromLeft (320).reduced (0, 2));
                r.removeFromTop (4);
            }
            if (guitarCaption.isVisible())
            {
                r.removeFromTop (8);
                guitarCaption.setBounds (r.removeFromTop (18));
                auto b = r.removeFromTop (36);
                for (auto* g : guitarTypes) { g->setBounds (b.removeFromLeft (230)); b.removeFromLeft (8); }
            }
        }

        AudioEngine& engine;
        GuideState& state;
        juce::TextEditor howTo;
        juce::Label deviceCaption { {}, "RECORD FROM" }, deviceInfo, status, guitarCaption { {}, "WHAT KIND OF GUITAR?" };
        juce::ComboBox device;
        juce::TextButton findButton { "Find my Scarlett" };
        juce::OwnedArray<juce::TextButton> guitarTypes;
        juce::OwnedArray<juce::Label> trackLabels;
        juce::OwnedArray<juce::ComboBox> trackInputs;
    };

    // ------------------------------------------------------------------ 2b. the Scarlett itself
    struct ScarlettStep : public GuideOverlay::Step, private juce::Timer
    {
        explicit ScarlettStep (AudioEngine& e) : engine (e), panel (e)
        {
            for (auto m : { ScarlettPanel::Model::Solo, ScarlettPanel::Model::TwoI2, ScarlettPanel::Model::FourI4, ScarlettPanel::Model::EightI6 })
                model.addItem ("Scarlett " + ScarlettPanel::modelName (m), (int) m + 1);
            micType.addItem ("Dynamic mic (SM7B, SM58...)", 1);
            micType.addItem ("Condenser mic", 2);
            if (auto* p = Theme::settings())
            {
                panel.setModel ((ScarlettPanel::Model) p->getIntValue ("scarlettModel", (int) ScarlettPanel::Model::FourI4));
                panel.setMicType ((ScarlettPanel::MicType) p->getIntValue ("micType", 0));
            }
            model.setSelectedId ((int) panel.getModel() + 1, juce::dontSendNotification);
            micType.setSelectedId ((int) panel.getMicType() + 1, juce::dontSendNotification);
            model.onChange = [this]
            {
                panel.setModel ((ScarlettPanel::Model) (model.getSelectedId() - 1));
                if (auto* p = Theme::settings()) p->setValue ("scarlettModel", model.getSelectedId() - 1);
            };
            micType.onChange = [this]
            {
                panel.setMicType ((ScarlettPanel::MicType) (micType.getSelectedId() - 1));
                if (auto* p = Theme::settings()) p->setValue ("micType", micType.getSelectedId() - 1);
            };
            find.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
            find.onClick = [this] { status.setText (engine.autoSetup(), juce::dontSendNotification); refresh(); };
            status.setFont (Theme::font (13.5f, true));
            styleText (devices, 13.0f);
            for (auto* c : std::initializer_list<juce::Component*> { &panel, &model, &micType, &find, &status, &devices }) addAndMakeVisible (c);
            startTimerHz (2);
        }

        juce::String title() const override    { return "Set up your Scarlett"; }
        juce::String subtitle() const override { return "SpasiX finds the Scarlett and shows exactly which buttons to press and how far to turn the gain."; }
        void entered() override                { refresh(); }
        void timerCallback() override          { if (isShowing()) refresh(); }   // only while you're looking at it

        void refresh()
        {
            const bool using_ = engine.isUsingFocusrite();
            if (using_)
            {
                status.setText ("Scarlett connected - " + engine.getDeviceSummary(), juce::dontSendNotification);
                status.setColour (juce::Label::textColourId, Theme::green);
            }
            else if (engine.isFocusriteConnected())
            {
                status.setText ("A Scarlett is plugged in but not selected - press \"Find my Scarlett\".", juce::dontSendNotification);
                status.setColour (juce::Label::textColourId, Theme::amber);
            }
            else
            {
                status.setText ("No Scarlett found. Check the USB cable, wait 10 seconds after plugging in, then press \"Find my Scarlett\".", juce::dontSendNotification);
                status.setColour (juce::Label::textColourId, Theme::red);
            }
            devices.setVisible (! using_);
            if (! using_)
                devices.setText ("Devices SpasiX can see:\n   " + engine.getAllInputDevices().joinIntoString ("\n   ")
                                 + "\n\nIf the Scarlett isn't listed: install the Focusrite driver from focusrite.com/downloads, "
                                   "try another USB port / cable, and make sure no other app has it open in exclusive mode.", false);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto top = r.removeFromTop (34);
            model.setBounds (top.removeFromLeft (200).reduced (0, 2));
            top.removeFromLeft (10);
            micType.setBounds (top.removeFromLeft (240).reduced (0, 2));
            top.removeFromLeft (10);
            find.setBounds (top.removeFromLeft (170));
            r.removeFromTop (6);
            status.setBounds (r.removeFromTop (22));
            r.removeFromTop (4);
            if (devices.isVisible()) devices.setBounds (r.removeFromRight (r.getWidth() / 3));
            panel.setBounds (r);
        }

        AudioEngine& engine;
        ScarlettPanel panel;
        juce::ComboBox model, micType;
        juce::TextButton find { "Find my Scarlett" };
        juce::Label status;
        juce::TextEditor devices;
    };

    // ------------------------------------------------------------------ 3. headphones
    struct HeadphonesStep : public GuideOverlay::Step, private juce::Timer
    {
        explicit HeadphonesStep (AudioEngine& e) : engine (e)
        {
            styleText (explain);
            styleCaption (caption);
            output.onChange = [this]
            {
                const auto n = output.getText();
                if (n.isEmpty() || n == engine.getOutputDeviceName()) return;
                engine.setOutputDevice (n);
                if (AudioEngine::isBluetoothName (n) && engine.getMeasuredLatencyMs() < 0) LatencyTest::launch (engine);
                refresh();
            };
            test.onClick = [this] { LatencyTest::launch (engine); };
            hear.onClick = [this]
            {
                if (hear.getToggleState() && engine.isFeedbackRisk())
                {
                    hear.setToggleState (false, juce::dontSendNotification);
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "That would howl",
                        "Your laptop mic would hear its own sound from the laptop speakers (that's the echo you heard). "
                        "Plug in headphones first.");
                    return;
                }
                engine.setMonitoring (hear.getToggleState());
                refresh();
            };
            result.setFont (Theme::font (14.0f, true));
            for (auto* c : std::initializer_list<juce::Component*> { &explain, &caption, &output, &test, &result, &hear })
                addAndMakeVisible (c);
            startTimerHz (4);
        }

        juce::String title() const override    { return "Headphones"; }
        juce::String subtitle() const override { return "Choose what you listen on. SpasiX stays silent until you say so."; }
        void entered() override                { refresh(); }
        void timerCallback() override          { if (isShowing()) refreshResult(); }

        void refresh()
        {
            const auto outs = engine.getOutputDeviceNames();
            output.clear (juce::dontSendNotification);
            for (int i = 0; i < outs.size(); ++i)
                output.addItem (outs[i] + (AudioEngine::isBluetoothName (outs[i]) ? "   [Bluetooth]" : ""), i + 1);
            const int idx = outs.indexOf (engine.getOutputDeviceName());
            output.setSelectedId (idx + 1, juce::dontSendNotification);
            // ComboBox text includes the [Bluetooth] tag; map back on change
            output.onChange = [this, outs]
            {
                const int i = output.getSelectedId() - 1;
                if (i < 0 || i >= outs.size() || outs[i] == engine.getOutputDeviceName()) return;
                engine.setOutputDevice (outs[i]);
                if (AudioEngine::isBluetoothName (outs[i]) && engine.getMeasuredLatencyMs() < 0) LatencyTest::launch (engine);
                refresh();
            };

            const bool bt = engine.isBluetoothOutput();
            const bool handsFree = engine.getOutputDeviceName().containsIgnoreCase ("hands-free") || engine.getOutputDeviceName().containsIgnoreCase ("headset");
            explain.setText (juce::String (handsFree
                ? "WARNING: this is the \"Hands-Free\" (phone-call) side of your headphones - it sounds like a telephone and makes "
                  "your recordings dull. Pick the entry WITHOUT \"Hands-Free\" (often called Stereo / Headphones).\n\n" : "")
                + (bt
                ? "BLUETOOTH HEADPHONES\n"
                  "Bluetooth always arrives 150-300 ms late - physics, not settings. You can still hear yourself with effects: "
                  "your voice will just be slightly behind you, like a short echo.\n"
                  "Set the headphone delay once (test or type it in): SpasiX then lines every recording up with what you heard, "
                  "and remembers it every time you open the app.\n\n"
                  "Zero delay: wired headphones in the Scarlett's headphone socket."
                : "WIRED HEADPHONES (recommended)\n"
                  "Plug headphones into the Scarlett's headphone socket and choose the Scarlett here. "
                  "Then you can hear your voice and guitar with effects while you record.\n\n"
                  "Never listen on the laptop speakers while a mic is on - that's what causes echo and howling."),
                false);
            hear.setToggleState (engine.isMonitoring(), juce::dontSendNotification);
            hear.setButtonText (bt ? "Let me hear myself with effects (arrives slightly late on Bluetooth)" : "Let me hear myself with effects (headphones on!)");
            refreshResult();
        }

        void refreshResult()
        {
            const float ms = engine.getMeasuredLatencyMs();
            if (ms >= 0) { result.setText ("Headphone delay: " + juce::String (juce::roundToInt (ms)) + " ms - compensated automatically.", juce::dontSendNotification);
                          result.setColour (juce::Label::textColourId, Theme::green); }
            else if (engine.isBluetoothOutput()) { result.setText ("Set the headphone delay (button above) so your takes line up.", juce::dontSendNotification);
                                                   result.setColour (juce::Label::textColourId, Theme::amber); }
            else result.setText ({}, juce::dontSendNotification);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            caption.setBounds (r.removeFromTop (18));
            auto line = r.removeFromTop (36);
            output.setBounds (line.removeFromLeft (460).reduced (0, 2));
            line.removeFromLeft (10);
            test.setBounds (line.removeFromLeft (210));
            result.setBounds (r.removeFromTop (28));
            r.removeFromTop (8);
            explain.setBounds (r.removeFromTop (170));
            r.removeFromTop (8);
            hear.setBounds (r.removeFromTop (30));
        }

        AudioEngine& engine;
        juce::TextEditor explain;
        juce::Label caption { {}, "LISTEN ON" }, result;
        juce::ComboBox output;
        juce::TextButton test { "Set headphone delay..." };
        juce::ToggleButton hear;
    };

    // ------------------------------------------------------------------ 4. sound check
    struct SoundCheckStep : public GuideOverlay::Step, private juce::ChangeListener
    {
        explicit SoundCheckStep (AudioEngine& e) : engine (e)
        {
            styleText (results, 14.0f);
            run.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.2f));
            run.onClick = [this] { engine.startSoundCheck (6.0); results.setText ("Listening for 6 seconds... sing and play your LOUDEST part now!", false); };
            addAndMakeVisible (run);
            addAndMakeVisible (results);
            engine.addChangeListener (this);
        }
        ~SoundCheckStep() override { engine.removeChangeListener (this); }

        juce::String title() const override    { return "Sound check"; }
        juce::String subtitle() const override { return "Turn the Scarlett's GAIN knob until your loudest part sits in the green zone."; }

        void entered() override
        {
            meters.clear();
            names.clear();
            const auto& s = engine.getSession();
            for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
            {
                auto* l = names.add (new juce::Label ({}, juce::String (s.tracks[(size_t) t].name)));
                l->setFont (Theme::font (15.0f, true));
                addAndMakeVisible (l);
                addAndMakeVisible (meters.add (new LevelMeter ([this, t] { return engine.getInputPeak (t); }, false)));
            }
            resized();
        }

        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            if (! engine.hasSoundCheckResults() || engine.getState() != AudioEngine::State::Stopped) return;
            const auto res = engine.getSoundCheckResults();
            const auto& s = engine.getSession();
            juce::String txt;
            for (size_t t = 0; t < res.size(); ++t)
            {
                const auto& r = res[t];
                txt << (t < s.tracks.size() ? juce::String (s.tracks[t].name) : "Track") << ": ";
                if (r.peakDb < -60.0f)      txt << "no signal - check the cable, the input number and the gain knob.\n";
                else if (r.clipCount > 0)   txt << "TOO LOUD (clipping) - turn the gain knob down a little.\n";
                else if (r.peakDb > -3.0f)  txt << "a bit hot - turn the gain down slightly for safety.\n";
                else if (r.peakDb < -24.0f) txt << "too quiet - turn the gain knob up" << (r.source == SourceType::Vocal ? " (SM7B needs a lot!)." : ".") << "\n";
                else                        txt << "perfect (" << juce::String (r.peakDb, 1) << " dBFS peak).\n";
            }
            results.setText (txt, false);
        }

        void paint (juce::Graphics& g) override
        {
            // green target zone (-18 .. -6 dBFS) drawn behind the meters
            for (auto* m : meters)
            {
                auto b = m->getBounds().toFloat();
                auto toX = [&] (float db) { return b.getX() + b.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 63.0f); };
                g.setColour (Theme::green.withAlpha (0.18f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (toX (-18.0f), b.getY() - 6.0f, toX (-6.0f), b.getBottom() + 6.0f));
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (11.0f));
                g.drawText ("TARGET", juce::Rectangle<float>::leftTopRightBottom (toX (-18.0f), b.getBottom() + 6.0f, toX (-6.0f), b.getBottom() + 20.0f),
                            juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            for (int i = 0; i < meters.size(); ++i)
            {
                auto line = r.removeFromTop (44);
                names[i]->setBounds (line.removeFromLeft (150));
                meters[i]->setBounds (line.reduced (0, 12));
                r.removeFromTop (14);
            }
            r.removeFromTop (8);
            run.setBounds (r.removeFromTop (40).removeFromLeft (240));
            r.removeFromTop (10);
            results.setBounds (r);
        }

        AudioEngine& engine;
        juce::OwnedArray<LevelMeter> meters;
        juce::OwnedArray<juce::Label> names;
        juce::TextButton run { "Start 6-second sound check" };
        juce::TextEditor results;
    };

    // ------------------------------------------------------------------ 5. sound style
    struct StyleStep : public GuideOverlay::Step
    {
        StyleStep (AudioEngine& e, GuideState& st) : engine (e), state (st)
        {
            const std::pair<SoundStyle, juce::Colour> styles[] = { { SoundStyle::Pop, Theme::magenta }, { SoundStyle::Ballad, Theme::violet },
                                                                   { SoundStyle::Rock, Theme::red }, { SoundStyle::Acoustic, Theme::gold },
                                                                   { SoundStyle::LoFi, Theme::cyan } };
            {
                // your own sound first - already chosen, so Next just keeps it
                auto* c = cards.add (new ChoiceCard ("My VIP sound", "Your favourite presets, made from your recordings", Theme::Icon::Headphones, Theme::gold));
                c->onClick = [this] { applyVip(); };
                addAndMakeVisible (c);
            }
            for (auto& s : styles)
            {
                auto* c = cards.add (new ChoiceCard (toString (s.first), describe (s.first), Theme::Icon::Headphones, s.second));
                const auto style = s.first;
                c->onClick = [this, style] { apply (style); };
                addAndMakeVisible (c);
            }
            styleText (summary, 14.0f);
            addAndMakeVisible (summary);
        }

        juce::String title() const override    { return "Choose your sound"; }
        juce::String subtitle() const override { return "Already set to YOUR sound - just press Next to keep it, or pick a style. Your recordings stay clean either way; change it any time on the Mix tab."; }
        void entered() override                { if (state.styleChosen) apply (state.style); else applyVip(); }

        void applyVip()
        {
            for (int i = 0; i < cards.size(); ++i) cards[i]->setSelected (i == 0);
            const auto& s = engine.getSession();
            juce::String txt;
            for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
            {
                const auto src = s.tracks[(size_t) t].source;
                juce::String want = Theme::favouritePreset ((int) src);
                if (want.isEmpty()) want = spasix::isGuitar (src) ? "VIP Guitar - Warm Ballad" : src == SourceType::Vocal ? "VIP Vocal - Warm Ballad" : juce::String();
                const Preset* p = nullptr;
                for (auto& q : presetLibrary()) if (juce::String (q.name) == want) p = &q;
                if (p == nullptr) p = presetForStyle (src, SoundStyle::Acoustic);
                if (p == nullptr) continue;
                auto settings = toRack (p->settings);
                settings.chainName = p->name;
                settings.inputGainDb = engine.getTrackSettings (t).inputGainDb;
                engine.setTrackSettings (t, settings);
                txt << juce::String (s.tracks[(size_t) t].name) << "  ->  " << juce::String (p->name) << "\n    " << juce::String (p->description) << "\n";
            }
            summary.setText (txt, false);
        }

        void apply (SoundStyle style)
        {
            state.style = style;
            state.styleChosen = true;
            for (int i = 0; i < cards.size(); ++i) cards[i]->setSelected (i == (int) style + 1);
            const auto& s = engine.getSession();
            juce::String txt;
            for (int t = 0; t < (int) s.tracks.size() && t < AudioEngine::maxTracks; ++t)
                if (auto* p = presetForStyle (s.tracks[(size_t) t].source, style))
                {
                    auto settings = p->settings;
                    settings.inputGainDb = engine.getTrackSettings (t).inputGainDb;
                    engine.setTrackSettings (t, settings);
                    txt << juce::String (s.tracks[(size_t) t].name) << "  ->  " << juce::String (p->name) << "\n    " << juce::String (p->description) << "\n";
                }
            summary.setText (txt, false);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto row = r.removeFromTop (juce::jmin (220, r.getHeight() / 2));
            const int w = row.getWidth() / juce::jmax (1, cards.size());
            for (auto* c : cards) c->setBounds (row.removeFromLeft (w));
            r.removeFromTop (12);
            summary.setBounds (r);
        }

        AudioEngine& engine;
        GuideState& state;
        juce::OwnedArray<ChoiceCard> cards;
        juce::TextEditor summary;
    };

    // ------------------------------------------------------------------ 6. ready
    struct ReadyStep : public GuideOverlay::Step, private juce::ChangeListener
    {
        ReadyStep (AudioEngine& e, GuideState& st) : engine (e), state (st)
        {
            styleCaption (songCaption);
            styleCaption (backingCaption);
            songName.setFont (Theme::font (20.0f, true));
            songName.onTextChange = [this] { engine.setSongName (songName.getText()); };
            clickToggle.onClick = [this] { pushTempo(); };
            tempo.onChange = [this] (double) { pushTempo(); };
            load.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.2f));
            load.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("Choose a backing track", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                               "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a;*.wma");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
                {
                    const auto f = fc.getResult();
                    if (f == juce::File()) return;
                    const auto err = engine.loadBackingTrack (f);
                    if (err.isNotEmpty()) juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Backing track", err);
                    refresh();
                });
            };
            clear.onClick = [this] { engine.clearBackingTrack(); refresh(); };
            swap.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.3f));
            swap.onClick = [this]
            {
                auto s = engine.getSession();
                int v = -1, g = -1;
                for (int i = 0; i < (int) s.tracks.size(); ++i)
                {
                    const auto src = s.tracks[(size_t) i].source;
                    if (src == SourceType::Vocal && v < 0) v = i;
                    else if ((src == SourceType::AcousticGuitarDI || src == SourceType::AcousticGuitarMic || src == SourceType::ElectricGuitarDI) && g < 0) g = i;
                }
                if (v < 0 || g < 0) return;
                std::swap (s.tracks[(size_t) v].inputChannel, s.tracks[(size_t) g].inputChannel);
                if (auto* p = Theme::settings()) p->setValue ("vocalInput", s.tracks[(size_t) v].inputChannel == 1 ? 1 : 0);
                engine.setSession (s);
                refresh();
            };
            addChildComponent (swap);
            backingName.setFont (Theme::font (14.0f, true));
            styleText (summary, 14.0f);
            for (auto* c : std::initializer_list<juce::Component*> { &songCaption, &songName, &clickToggle, &tempo, &backingCaption, &load, &clear, &backingName, &summary })
                addAndMakeVisible (c);
            engine.addChangeListener (this);
        }
        ~ReadyStep() override { engine.removeChangeListener (this); }

        juce::String title() const override    { return "Ready to record"; }
        juce::String subtitle() const override { return "Name your song. Add a click or a backing track if you want one."; }
        void entered() override                { songName.setText (engine.getSongName(), false); refresh(); }
        void changeListenerCallback (juce::ChangeBroadcaster*) override { refreshBacking(); }

        void pushTempo()
        {
            auto s = engine.getSession();
            s.bpm = clickToggle.getToggleState() ? tempo.slider.getValue() : 0.0;
            engine.setSession (s);
            engine.setClick (clickToggle.getToggleState());
        }

        void refreshBacking()
        {
            backingName.setText (engine.hasBackingTrack() ? engine.getBackingName() : (state.karaoke ? "No backing track yet - load one!" : "None (optional)"),
                                 juce::dontSendNotification);
            backingName.setColour (juce::Label::textColourId, engine.hasBackingTrack() ? Theme::green : (state.karaoke ? Theme::amber : Theme::textDim));
            clear.setVisible (engine.hasBackingTrack());
        }

        void refresh()
        {
            refreshBacking();
            const auto& s = engine.getSession();
            juce::String txt;
            txt << "Mode: " << toString (s.mode) << "\nTracks:\n";
            for (auto& t : s.tracks) txt << "   " << juce::String (t.name) << "  (" << toString (t.source) << ", input " << (t.inputChannel + 1) << ")\n";
            int v = -1, g = -1;
            for (int i = 0; i < (int) s.tracks.size(); ++i)
            {
                const auto src = s.tracks[(size_t) i].source;
                if (src == SourceType::Vocal && v < 0) v = i;
                else if ((src == SourceType::AcousticGuitarDI || src == SourceType::AcousticGuitarMic || src == SourceType::ElectricGuitarDI) && g < 0) g = i;
            }
            swap.setVisible (v >= 0 && g >= 0);
            txt << "Listening on: " << engine.getOutputDeviceName() << (engine.isBluetoothOutput() ? "  (Bluetooth - delay compensated)" : "") << "\n";
            txt << "\nNothing records yet. 'Done - go to Record' only opens the Record tab;\n"
                   "recording starts when YOU press the red REC button (or the R key).\n"
                   "Every take is saved dry (the original is always kept) - presets and mastering come after.";
            summary.setText (txt, false);
            resized();
        }

        void resized() override
        {
            auto r = getLocalBounds();
            songCaption.setBounds (r.removeFromTop (18));
            songName.setBounds (r.removeFromTop (40).removeFromLeft (460));
            r.removeFromTop (10);
            auto tempoRow = r.removeFromTop (110);
            clickToggle.setBounds (tempoRow.removeFromLeft (220).withSizeKeepingCentre (220, 30));
            tempo.setBounds (tempoRow.removeFromLeft (120));
            r.removeFromTop (6);
            backingCaption.setBounds (r.removeFromTop (18));
            auto b = r.removeFromTop (36);
            load.setBounds (b.removeFromLeft (200));
            b.removeFromLeft (10);
            clear.setBounds (b.removeFromLeft (90));
            b.removeFromLeft (10);
            backingName.setBounds (b);
            r.removeFromTop (12);
            if (swap.isVisible()) swap.setBounds (r.removeFromBottom (36).removeFromLeft (420));
            summary.setBounds (r);
        }

        AudioEngine& engine;
        GuideState& state;
        juce::Label songCaption { {}, "SONG NAME" }, backingCaption { {}, "BACKING / KARAOKE TRACK" }, backingName;
        juce::TextEditor songName, summary;
        juce::ToggleButton clickToggle { "Play a click (metronome)" };
        Knob tempo { "Tempo", 40, 220, 90, " bpm", 1 };
        juce::TextButton load { "Load backing track..." }, clear { "Remove" }, swap { "Vocal and guitar inputs the wrong way round? SWAP" };
        std::unique_ptr<juce::FileChooser> chooser;
    };

    GuideState& sharedState()
    {
        static GuideState s;
        return s;
    }
}

// ======================================================================= overlay

GuideOverlay::GuideOverlay (AudioEngine& e, std::function<bool()> g, std::function<void (bool)> s)
    : engine (e), getShow (std::move (g)), setShow (std::move (s))
{
    auto& st = sharedState();
    steps.add (new WhatStep (engine, st));
    steps.add (new ConnectStep (engine, st));
    steps.add (new ScarlettStep (engine));
    steps.add (new HeadphonesStep (engine));
    steps.add (new SoundCheckStep (engine));
    steps.add (new StyleStep (engine, st));
    steps.add (new ReadyStep (engine, st));
    for (auto* step : steps) addChildComponent (step);

    next.setColour (juce::TextButton::buttonColourId, Theme::violet.darker (0.1f));
    back.onClick = [this] { showStep (current - 1); };
    next.onClick = [this]
    {
        if (current == steps.size() - 1) { setVisible (false); if (onClose) onClose (true); }
        else showStep (current + 1);
    };
    skip.onClick = [this] { setVisible (false); if (onClose) onClose (false); };
    showAtStart.onClick = [this] { if (setShow) setShow (showAtStart.getToggleState()); };
    for (auto* c : std::initializer_list<juce::Component*> { &back, &next, &skip, &showAtStart }) addAndMakeVisible (c);
    setWantsKeyboardFocus (true);
}

GuideOverlay::~GuideOverlay() = default;

void GuideOverlay::open()
{
    showAtStart.setToggleState (getShow ? getShow() : true, juce::dontSendNotification);
    setVisible (true);
    toFront (true);
    showStep (0);
}

void GuideOverlay::showStep (int i)
{
    current = juce::jlimit (0, steps.size() - 1, i);
    for (int k = 0; k < steps.size(); ++k) steps[k]->setVisible (k == current);
    steps[current]->entered();
    resized();
    repaint();
}

void GuideOverlay::paint (juce::Graphics& g)
{
    g.fillAll (Theme::bg0.withAlpha (0.86f));
    auto p = panel.toFloat();
    Theme::drawGlow (g, p, Theme::violet, 18.0f, 0.5f);
    Theme::drawPanel (g, p);

    auto r = panel.reduced (36, 24);
    // logo + step progress
    auto top = r.removeFromTop (40);
    g.drawImage (Theme::logo(), top.removeFromLeft (40).toFloat(), juce::RectanglePlacement::centred);
    top.removeFromLeft (12);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (13.0f, true));
    g.drawText ("STEP " + juce::String (current + 1) + " OF " + juce::String (steps.size()), top.removeFromLeft (120), juce::Justification::centredLeft);
    for (int i = 0; i < steps.size(); ++i)
    {
        auto d = juce::Rectangle<float> (i == current ? 34.0f : 12.0f, 8.0f)
                     .withPosition ((float) top.getX() + (float) i * 46.0f, (float) top.getCentreY() - 4.0f);
        g.setColour (i < current ? Theme::gold : (i == current ? Theme::violet : Theme::line));
        g.fillRoundedRectangle (d, 4.0f);
    }

    r.removeFromTop (14);
    g.setColour (Theme::text);
    g.setFont (Theme::display (28.0f));
    g.drawText (steps[current]->title(), r.removeFromTop (38), juce::Justification::centredLeft);
    g.setColour (Theme::textDim);
    g.setFont (Theme::font (15.0f));
    g.drawText (steps[current]->subtitle(), r.removeFromTop (24), juce::Justification::centredLeft);
}

void GuideOverlay::resized()
{
    panel = getLocalBounds().withSizeKeepingCentre (juce::jmin (1100, getWidth() - 60), juce::jmin (760, getHeight() - 60));
    auto r = panel.reduced (36, 24);
    r.removeFromTop (40 + 14 + 38 + 24 + 16);
    auto bottom = r.removeFromBottom (44);
    showAtStart.setBounds (bottom.removeFromLeft (320).withSizeKeepingCentre (320, 28));
    next.setBounds (bottom.removeFromRight (190));
    bottom.removeFromRight (10);
    back.setBounds (bottom.removeFromRight (120));
    bottom.removeFromRight (10);
    skip.setBounds (bottom.removeFromRight (130));
    r.removeFromBottom (14);
    for (auto* s : steps) s->setBounds (r);

    back.setEnabled (current > 0);
    next.setButtonText (current == steps.size() - 1 ? "Done - go to Record" : "Next");
    next.setEnabled (steps[current]->canContinue());
}
