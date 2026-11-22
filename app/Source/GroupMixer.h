#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** GROUPS & ONE ROOM - like a real console, made simple:
    every track plays through its group (all vocals together, all guitars together, the drums as one kit...),
    each group has one fader, mute, solo and "glue"; and ONE shared room makes the whole band sound
    like it played in the same space. "AI: organise my session" sets it all up from what you recorded. */
class GroupMixer : public juce::Component, private juce::Timer
{
public:
    explicit GroupMixer (AudioEngine& e) : engine (e)
    {
        organise.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
        organise.setTooltip ("SpasiX looks at every track you recorded (vocal, backing vocals, guitars, bass, drums, keys, horns...), "
                             "puts each in its group, gives each group the right amount of glue, and turns on one shared room "
                             "with the right amount for each kind of instrument. You can change anything after.");
        organise.onClick = [this]
        {
            const auto msg = engine.organiseSession (engine.getSelectedTake());
            refresh();
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Your session, organised", msg);
        };
        addAndMakeVisible (organise);

        roomOn.setTooltip ("One room for the whole band: every track sends a little into the same natural room, "
                           "so the parts sound like they were played together - not recorded one by one.");
        roomOn.onClick = [this] { auto r = engine.getRoomSettings(); r.on = roomOn.getToggleState(); engine.setRoomSettings (r); refresh(); };
        addAndMakeVisible (roomOn);
        setupSlider (roomLevel, -18.0, 6.0, 0.1, " dB", "How loud the shared room is.\nMore: a bigger, more 'live' band. Less: drier and closer.");
        roomLevel.onValueChange = [this] { auto r = engine.getRoomSettings(); r.levelDb = (float) roomLevel.getValue(); engine.setRoomSettings (r); };
        setupSlider (roomSize, 0.0, 100.0, 1.0, " %", "The size of the room.\nSmall: a tight studio room. Large: a hall.");
        roomSize.onValueChange = [this] { auto r = engine.getRoomSettings(); r.params.roomSize = 0.2f + 0.6f * (float) roomSize.getValue() / 100.0f; engine.setRoomSettings (r); };
        for (auto* l : { &roomLevelLabel, &roomSizeLabel }) { l->setFont (Theme::font (12.0f, true)); l->setColour (juce::Label::textColourId, Theme::textDim); addAndMakeVisible (l); }
        roomLevelLabel.setText ("ROOM LEVEL", juce::dontSendNotification);
        roomSizeLabel.setText ("ROOM SIZE", juce::dontSendNotification);
        info.setFont (Theme::font (12.5f));
        info.setColour (juce::Label::textColourId, Theme::textDim);
        addAndMakeVisible (info);
        startTimerHz (15);
    }

    static juce::Colour colourOf (int g)
    {
        static const juce::Colour c[] = { Theme::magenta, Theme::violet, Theme::gold, Theme::cyan, Theme::red, Theme::green, Theme::amber, Theme::textDim };
        return c[juce::jlimit (0, spasix::numGroups - 1, g)];
    }

    /** Rebuilds the cards for the groups this take uses. */
    void refresh()
    {
        const int sel = engine.getSelectedTake();
        std::array<juce::StringArray, spasix::numGroups> members;
        std::array<juce::Array<int>, spasix::numGroups> memberTracks;
        if (sel >= 0 && sel < engine.getTakes().size())
        {
            const auto& t = engine.getTakes().getReference (sel);
            for (int i = 0; i < juce::jmin ((int) t.trackFiles.size(), (int) AudioEngine::maxTracks); ++i)
            {
                const int g = engine.groupOfTrack (sel, i);
                members[(size_t) g].add (i < t.trackNames.size() ? t.trackNames[i] : "Track " + juce::String (i + 1));
                memberTracks[(size_t) g].add (i);
            }
        }
        cards.clear();
        for (int g = 0; g < spasix::numGroups; ++g)
            if (! members[(size_t) g].isEmpty())
            {
                auto* c = cards.add (new Card (*this, g, members[(size_t) g], memberTracks[(size_t) g]));
                addAndMakeVisible (c);
            }
        const auto r = engine.getRoomSettings();
        roomOn.setToggleState (r.on, juce::dontSendNotification);
        roomLevel.setValue (r.levelDb, juce::dontSendNotification);
        roomSize.setValue ((r.params.roomSize - 0.2f) / 0.6f * 100.0f, juce::dontSendNotification);
        roomLevel.setEnabled (r.on);
        roomSize.setEnabled (r.on);
        info.setText (cards.isEmpty() ? juce::String ("Open a take with recorded tracks - its groups show here.")
                                      : "Every track plays through its group. Drag a group fader to move that whole section; "
                                        "glue makes its parts sound like one. Press Play and compare with BEFORE / AFTER.",
                      juce::dontSendNotification);
        resized();
    }

    void paint (juce::Graphics& g) override
    {
        if (cards.isEmpty())
        {
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (14.0f));
            g.drawText ("Record or open a take - SpasiX groups its tracks here.", getLocalBounds().withTrimmedTop (80), juce::Justification::centredTop);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds();
        auto top = r.removeFromTop (34);
        organise.setBounds (top.removeFromLeft (260).reduced (0, 2));
        top.removeFromLeft (16);
        roomOn.setBounds (top.removeFromLeft (220));
        top.removeFromLeft (8);
        roomLevelLabel.setBounds (top.removeFromLeft (84));
        roomLevel.setBounds (top.removeFromLeft (juce::jmin (230, top.getWidth() / 2)));
        top.removeFromLeft (12);
        roomSizeLabel.setBounds (top.removeFromLeft (80));
        roomSize.setBounds (top.removeFromLeft (juce::jmin (230, top.getWidth())));
        r.removeFromTop (4);
        info.setBounds (r.removeFromTop (22));
        r.removeFromTop (6);
        if (cards.isEmpty()) return;
        const int n = cards.size();
        const int w = juce::jmin (260, (r.getWidth() - 10 * (n - 1)) / n);
        for (auto* c : cards) { c->setBounds (r.removeFromLeft (w).withHeight (juce::jlimit (150, 186, r.getHeight()))); r.removeFromLeft (10); }
    }

private:
    void timerCallback() override { for (auto* c : cards) c->meter(); }

    static void setupSliderStyle (juce::Slider& s)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 20);
        s.setColour (juce::Slider::trackColourId, Theme::violet);
        s.setColour (juce::Slider::thumbColourId, Theme::gold);
        s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }
    void setupSlider (juce::Slider& s, double lo, double hi, double step, const juce::String& suffix, const juce::String& tip)
    {
        setupSliderStyle (s);
        s.setRange (lo, hi, step);
        s.setTextValueSuffix (suffix);
        s.setTooltip (tip);
        addAndMakeVisible (s);
    }

    struct Card : public juce::Component
    {
        Card (GroupMixer& o, int grp, const juce::StringArray& names, const juce::Array<int>& tracks)
            : owner (o), g (grp), memberNames (names), memberTracks (tracks)
        {
            const auto gs = owner.engine.getGroupSettings (g);
            setupSliderStyle (fader);
            fader.setRange (-24.0, 6.0, 0.1);
            fader.setTextValueSuffix (" dB");
            fader.setDoubleClickReturnValue (true, 0.0);
            fader.setValue (gs.faderDb, juce::dontSendNotification);
            fader.setTooltip ("The whole " + juce::String (spasix::groupName ((spasix::Group) g)) + " section, louder or softer - every track in it keeps its own balance. Double-click: 0 dB.");
            fader.onValueChange = [this] { auto s = owner.engine.getGroupSettings (g); s.faderDb = (float) fader.getValue(); owner.engine.setGroupSettings (g, s); };
            setupSliderStyle (glue);
            glue.setRange (0.0, 100.0, 1.0);
            glue.setTextValueSuffix (" %");
            glue.setValue (gs.glue * 100.0, juce::dontSendNotification);
            glue.setTooltip ("Glue: a gentle compressor on the whole group, so its parts breathe together and sound like one section.\n"
                             "More: tighter, more 'produced' (great on drums and backing vocals). Less: more natural and dynamic.");
            glue.onValueChange = [this] { auto s = owner.engine.getGroupSettings (g); s.glue = (float) glue.getValue() / 100.0f; owner.engine.setGroupSettings (g, s); };
            for (auto* b : { &mute, &solo })
            {
                b->setClickingTogglesState (true);
                addAndMakeVisible (b);
            }
            mute.setToggleState (gs.mute, juce::dontSendNotification);
            solo.setToggleState (gs.solo, juce::dontSendNotification);
            mute.setColour (juce::TextButton::buttonOnColourId, Theme::red.darker (0.2f));
            solo.setColour (juce::TextButton::buttonOnColourId, Theme::amber.darker (0.2f));
            mute.setTooltip ("Silence the whole group.");
            solo.setTooltip ("Hear only this group (and any other soloed group).");
            mute.onClick = [this] { auto s = owner.engine.getGroupSettings (g); s.mute = mute.getToggleState(); owner.engine.setGroupSettings (g, s); };
            solo.onClick = [this] { auto s = owner.engine.getGroupSettings (g); s.solo = solo.getToggleState(); owner.engine.setGroupSettings (g, s); };
            move.setTooltip ("Put a track of this group into another group (e.g. a guitar you want with the keys).");
            move.onClick = [this] { moveMenu(); };
            addAndMakeVisible (fader);
            addAndMakeVisible (glue);
            addAndMakeVisible (move);
        }

        void moveMenu()
        {
            juce::PopupMenu m;
            for (int k = 0; k < memberTracks.size(); ++k)
            {
                juce::PopupMenu sub;
                for (int dest = 0; dest < spasix::numGroups; ++dest)
                    if (dest != g) sub.addItem (1000 * (k + 1) + dest, juce::String ("Into ") + spasix::groupName ((spasix::Group) dest));
                sub.addSeparator();
                sub.addItem (1000 * (k + 1) + 999, "Back to its own kind (automatic)");
                m.addSubMenu (memberNames[k], sub);
            }
            juce::Component::SafePointer<GroupMixer> safe (&owner);
            const auto tracks = memberTracks;
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&move), [safe, tracks] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                const int k = r / 1000 - 1, dest = r % 1000;
                if (k < 0 || k >= tracks.size()) return;
                safe->engine.setTrackGroup (tracks[k], dest == 999 ? -1 : dest);
                safe->refresh();
            });
        }

        void meter()
        {
            const float pk = owner.engine.getGroupPeak (g), gr = owner.engine.getGroupGainReduction (g);
            if (std::abs (pk - shownPeak) > 0.003f || std::abs (gr - shownGr) > 0.05f) { shownPeak = pk; shownGr = gr; repaint (meterArea); }
        }

        void paint (juce::Graphics& gr) override
        {
            const auto col = colourOf (g);
            auto b = getLocalBounds().toFloat();
            gr.setColour (Theme::panelHi.withAlpha (0.9f));
            gr.fillRoundedRectangle (b, 10.0f);
            gr.setColour (col.withAlpha (0.6f));
            gr.drawRoundedRectangle (b.reduced (0.5f), 10.0f, 1.2f);
            gr.setColour (col);
            gr.fillRoundedRectangle (b.reduced (12, 0).withY (8).withHeight (4), 2.0f);
            gr.setColour (Theme::text);
            gr.setFont (Theme::font (16.0f, true));
            gr.drawText (spasix::groupName ((spasix::Group) g), 14, 16, getWidth() - 28, 22, juce::Justification::centredLeft, true);
            gr.setColour (Theme::textDim);
            gr.setFont (Theme::font (12.0f));
            gr.drawText (memberNames.joinIntoString (", "), 14, 38, getWidth() - 28, 16, juce::Justification::centredLeft, true);
            gr.setFont (Theme::font (11.0f, true));
            gr.drawText ("VOLUME", 14, fader.getY(), 60, fader.getHeight(), juce::Justification::centredLeft);
            gr.drawText ("GLUE", 14, glue.getY(), 60, glue.getHeight(), juce::Justification::centredLeft);
            // level + glue meters
            auto m = meterArea.toFloat();
            gr.setColour (Theme::bg1);
            gr.fillRoundedRectangle (m, 3.0f);
            const float lv = juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (shownPeak, -60.0f) + 60.0f) / 60.0f);
            gr.setColour (col.withAlpha (0.85f));
            gr.fillRoundedRectangle (m.removeFromTop (m.getHeight() / 2 - 1).withWidth (m.getWidth() * lv), 3.0f);
            m.removeFromTop (2);
            const float grw = juce::jlimit (0.0f, 1.0f, shownGr / 10.0f);
            gr.setColour (Theme::gold);
            gr.fillRoundedRectangle (m.withWidth (m.getWidth() * grw), 3.0f);
            gr.setColour (Theme::textDim);
            gr.setFont (Theme::font (10.5f));
            gr.drawText (shownGr > 0.1f ? "glue holding " + juce::String (shownGr, 1) + " dB" : juce::String ("level"), meterArea.translated (0, 11).withHeight (13), juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12, 0);
            fader.setBounds (r.getX() + 58, 60, r.getWidth() - 58, 24);
            glue.setBounds (r.getX() + 58, 90, r.getWidth() - 58, 24);
            meterArea = { r.getX(), 122, r.getWidth(), 9 };
            auto row = juce::Rectangle<int> (r.getX(), juce::jmin (148, getHeight() - 36), r.getWidth(), 28);
            mute.setBounds (row.removeFromLeft (44)); row.removeFromLeft (6);
            solo.setBounds (row.removeFromLeft (44)); row.removeFromLeft (6);
            move.setBounds (row);
        }

        GroupMixer& owner;
        const int g;
        juce::StringArray memberNames;
        juce::Array<int> memberTracks;
        juce::Slider fader, glue;
        juce::TextButton mute { "M" }, solo { "S" }, move { "Move a track..." };
        juce::Rectangle<int> meterArea;
        float shownPeak = 0.0f, shownGr = 0.0f;
    };

    AudioEngine& engine;
    juce::OwnedArray<Card> cards;
    juce::TextButton organise { "AI: organise my session" };
    juce::ToggleButton roomOn { "One room for the whole band" };
    juce::Slider roomLevel, roomSize;
    juce::Label roomLevelLabel, roomSizeLabel, info;
};
