#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "Styles.h"
#include "spasix/Tonal.h"
#include "spasix/Loudness.h"

/** SPASIX MASTER - the Ozone-style tools on the Master page:
    TONAL BALANCE  your song's sound from the deep lows to the air, against released songs of its style
    STEREO WIDTH   width per band: a tight mono bass, open highs
    REFERENCE      a released song you love, at the same loudness as yours, one click to switch */
namespace MasterTools
{
    inline spasix::TonalStyle styleForSong()
    {
        using T = spasix::TonalStyle;
        switch (Styles::current())
        {
            case 1: return T::SoulRnB;
            case 2: return T::Pop;
            case 7: return T::Pop;
            default: return T::Acoustic;
        }
    }

    // ===================================================================== tonal balance
    class TonalView : public juce::Component
    {
    public:
        explicit TonalView (AudioEngine& e) : engine (e)
        {
            for (int s = 0; s < spasix::numTonalStyles; ++s) style.addItem (spasix::toString ((spasix::TonalStyle) s), s + 1);
            style.setSelectedId ((int) styleForSong() + 1, juce::dontSendNotification);
            style.setTooltip ("Released songs of this style are the target (the shaded band).");
            style.onChange = [this] { update(); };
            analyse.setTooltip ("SpasiX listens to your whole song (all tracks, as mixed) and draws its sound.");
            analyse.onClick = [this] { run(); };
            match.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
            match.setTooltip ("Moves the master's low end, low-mids, presence and air - gently, at most 3 dB each - so your song sits like released songs of this style.");
            match.onClick = [this] { doMatch(); };
            advice.setFont (Theme::font (12.5f));
            advice.setColour (juce::Label::textColourId, Theme::text);
            advice.setJustificationType (juce::Justification::topLeft);
            for (auto* c : { (juce::Component*) &style, (juce::Component*) &analyse, (juce::Component*) &match, (juce::Component*) &advice }) addAndMakeVisible (c);
        }
        ~TonalView() override { alive->store (false); }

        void visibilityChanged() override { autoRun(); }
        /** Listens to the song by itself the first time (and when another take is opened). */
        void autoRun()
        {
            if (! isShowing() || running) return;
            const int take = engine.getSelectedTake();
            const int number = take >= 0 && take < engine.getTakes().size() ? engine.getTakes()[take].number : -1;
            if (number >= 0 && (! has || number != lastTake)) run();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = graph.toFloat();
            g.setColour (Theme::bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (r, 8.0f);
            const auto st = (spasix::TonalStyle) (style.getSelectedId() - 1);
            auto xOf = [&] (float hz) { return r.getX() + r.getWidth() * std::log (hz / 25.0f) / std::log (16000.0f / 25.0f); };
            auto yOf = [&] (float db) { return r.getCentreY() - db / 24.0f * r.getHeight() * 0.5f; };
            g.setFont (Theme::font (10.5f));
            for (float hz : { 50.f, 100.f, 250.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f })
            {
                g.setColour (Theme::line.withAlpha (0.45f));
                g.drawVerticalLine ((int) xOf (hz), r.getY(), r.getBottom());
                g.setColour (Theme::textDim);
                g.drawText (hz >= 1000 ? juce::String (juce::roundToInt (hz / 1000)) + "k" : juce::String ((int) hz), (int) xOf (hz) + 3, (int) r.getBottom() - 14, 34, 12, juce::Justification::left);
            }
            // the target: released songs of this style, +/- 3 dB
            juce::Path zone;
            for (int x = (int) r.getX(); x <= (int) r.getRight(); x += 3)
            {
                const float hz = 25.0f * std::pow (16000.0f / 25.0f, (x - r.getX()) / r.getWidth());
                const float y = yOf (spasix::tonalTargetDb (st, hz) + 3.0f);
                if (x == (int) r.getX()) zone.startNewSubPath ((float) x, y); else zone.lineTo ((float) x, y);
            }
            for (int x = (int) r.getRight(); x >= (int) r.getX(); x -= 3)
            {
                const float hz = 25.0f * std::pow (16000.0f / 25.0f, (x - r.getX()) / r.getWidth());
                zone.lineTo ((float) x, yOf (spasix::tonalTargetDb (st, hz) - 3.0f));
            }
            zone.closeSubPath();
            g.setColour (Theme::green.withAlpha (0.16f));
            g.fillPath (zone);
            g.setColour (Theme::green.withAlpha (0.5f));
            g.strokePath (zone, juce::PathStrokeType (1.0f));

            if (has)
            {
                // your song, with the master's tone on it
                const auto m = engine.getMasterSettings();
                juce::Path p;
                for (int k = 0; k < spasix::Spectrum::bands; ++k)
                {
                    const float hz = spasix::Spectrum::freqOf (k);
                    if (hz < 25 || hz > 16000) continue;
                    const float y = juce::jlimit (r.getY(), r.getBottom(), yOf (report.smoothed.db[(size_t) k] + spasix::masterToneDb (m, 48000.0, hz)));
                    if (p.isEmpty()) p.startNewSubPath (xOf (hz), y); else p.lineTo (xOf (hz), y);
                }
                g.setColour (Theme::gold);
                g.strokePath (p, juce::PathStrokeType (2.2f));
                // the five regions: in the zone (green) or off (amber / red)
                for (int k = 0; k < spasix::TonalReport::regions; ++k)
                {
                    const float d = deviation (k);
                    const float x0 = xOf (spasix::TonalReport::regionLowHz (k)), x1 = xOf (spasix::TonalReport::regionHighHz (k));
                    const auto c = std::abs (d) < 1.5f ? Theme::green : std::abs (d) < 3.5f ? Theme::amber : Theme::red;
                    g.setColour (c.withAlpha (0.9f));
                    g.setFont (Theme::font (11.0f, true));
                    g.drawText ((d >= 0 ? "+" : "") + juce::String (d, 1) + " dB", juce::Rectangle<float> (x0, r.getY() + 4, x1 - x0, 14), juce::Justification::centred);
                }
            }
            else
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (13.0f));
                g.drawText (running ? "Listening to your whole song..." : "Open a take, then press 'Listen to my song'.", r, juce::Justification::centred);
            }
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.0f));
            g.drawText ("green band = released " + juce::String (spasix::toString (st)) + " songs      gold = your song (with the master)", graph.withHeight (14).translated (8, graph.getHeight() + 2), juce::Justification::left);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto top = r.removeFromTop (30);
            style.setBounds (top.removeFromLeft (190).reduced (0, 2));
            top.removeFromLeft (8);
            analyse.setBounds (top.removeFromLeft (170).reduced (0, 2));
            top.removeFromLeft (8);
            match.setBounds (top.removeFromLeft (260).reduced (0, 2));
            r.removeFromTop (6);
            advice.setBounds (r.removeFromBottom (juce::jmin (70, r.getHeight() / 3)));
            r.removeFromBottom (18);
            graph = r;
        }

    private:
        /** A region's distance from the target with the master's tone included. */
        float deviation (int k) const
        {
            const auto m = engine.getMasterSettings();
            const float lo = spasix::TonalReport::regionLowHz (k), hi = spasix::TonalReport::regionHighHz (k);
            return report.deviationDb[(size_t) k] + spasix::masterToneDb (m, 48000.0, std::sqrt (lo * hi));
        }

        void update()
        {
            if (! has) { repaint(); return; }
            report = spasix::analyseTonal (mixSpectrum, (spasix::TonalStyle) (style.getSelectedId() - 1));
            juce::StringArray lines;
            for (auto& a : report.advice) lines.add (a);
            advice.setText (lines.isEmpty() ? juce::String ("Your song sits like released songs of this style.") : "- " + lines.joinIntoString ("\n- "), juce::dontSendNotification);
            repaint();
        }

        void run()
        {
            const int take = engine.getSelectedTake();
            if (take < 0 || running) return;
            running = true;
            lastTake = engine.getTakes()[take].number;
            repaint();
            auto flag = alive;
            juce::Component::SafePointer<TonalView> safe (this);
            auto* eng = &engine;
            juce::Thread::launch ([safe, flag, eng, take]
            {
                const auto mix = eng->renderMix (take, nullptr);
                std::vector<float> mono ((size_t) mix.getNumSamples());
                for (int i = 0; i < mix.getNumSamples(); ++i) mono[(size_t) i] = 0.5f * (mix.getSample (0, i) + mix.getSample (mix.getNumChannels() > 1 ? 1 : 0, i));
                const auto sp = spasix::averageSpectrum (mono.data(), (int) mono.size(), eng->getSampleRate());
                juce::MessageManager::callAsync ([safe, flag, sp]
                {
                    if (safe == nullptr || ! flag->load()) return;
                    safe->mixSpectrum = sp;
                    safe->has = true;
                    safe->running = false;
                    safe->update();
                });
            });
        }

        void doMatch()
        {
            if (! has) { run(); return; }
            std::vector<std::string> what;
            const auto m = spasix::matchTonal (engine.getMasterSettings(), report, what);
            engine.setMasterSettings (m);
            engine.setMasterPreview (true);
            juce::StringArray lines;
            for (auto& w : what) lines.add (w);
            advice.setText ("Matched to released " + juce::String (spasix::toString ((spasix::TonalStyle) (style.getSelectedId() - 1))) + " songs: "
                            + lines.joinIntoString (", ") + ".  Press Play and switch 'Hear the mastering' to compare.", juce::dontSendNotification);
            if (onChanged) onChanged();
            repaint();
        }

    public:
        std::function<void()> onChanged;   // the master page refreshes its knobs

    private:
        AudioEngine& engine;
        juce::ComboBox style;
        juce::TextButton analyse { "Listen to my song" }, match { "AI: match released songs" };
        juce::Label advice;
        juce::Rectangle<int> graph;
        spasix::Spectrum mixSpectrum;
        spasix::TonalReport report;
        bool has = false, running = false;
        int lastTake = -1;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };

    // ===================================================================== stereo width per band
    class WidthView : public juce::Component, private juce::Timer
    {
    public:
        explicit WidthView (AudioEngine& e) : engine (e)
        {
            const char* names[] = { "LOWS  (bass, kick - below 200 Hz)", "MIDS  (voice, guitars)", "HIGHS  (air, cymbals - above 4 kHz)" };
            for (int k = 0; k < 3; ++k)
            {
                auto& s = band[(size_t) k];
                s.setSliderStyle (juce::Slider::LinearHorizontal);
                s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
                s.setRange (0.0, 200.0, 1.0);
                s.setTextValueSuffix (" %");
                s.setDoubleClickReturnValue (true, 100.0);
                s.setColour (juce::Slider::trackColourId, Theme::violet);
                s.setColour (juce::Slider::thumbColourId, Theme::gold);
                s.onValueChange = [this, k] { auto m = engine.getMasterSettings(); m.bandWidth[(size_t) k] = (float) band[(size_t) k].getValue() / 100.0f; engine.setMasterSettings (m); repaint(); };
                label[(size_t) k].setText (names[k], juce::dontSendNotification);
                label[(size_t) k].setFont (Theme::font (12.0f, true));
                label[(size_t) k].setColour (juce::Label::textColourId, Theme::textDim);
                addAndMakeVisible (s);
                addAndMakeVisible (label[(size_t) k]);
            }
            band[0].setTooltip ("How wide the bass and kick are. Lower (60-80 %) = a tight, solid centre: the low end hits on every speaker, phones and clubs.");
            band[1].setTooltip ("How wide the middle is - the voice stays in the centre anyway; this spreads the guitars and keys.");
            band[2].setTooltip ("How wide the top is. A little more (110-130 %) opens the song: cymbals, breath, the reverb's shine.");
            ai.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
            ai.setTooltip ("The pro starting point: a tight mono-ish low end, the mids as they are, a slightly wider top.");
            ai.onClick = [this]
            {
                auto m = engine.getMasterSettings();
                m.bandWidth = { 0.7f, 1.0f, 1.2f };
                engine.setMasterSettings (m);
                engine.setMasterPreview (true);
                sync();
            };
            addAndMakeVisible (ai);
            info.setFont (Theme::font (12.5f));
            info.setColour (juce::Label::textColourId, Theme::textDim);
            info.setText ("Width per band: keep the bass and kick in the centre (strong on every speaker), let the highs breathe. "
                          "Double-click a slider: back to 100 %.", juce::dontSendNotification);
            addAndMakeVisible (info);
            startTimerHz (10);
        }
        void visibilityChanged() override { if (isVisible()) sync(); }
        void sync()
        {
            const auto m = engine.getMasterSettings();
            for (int k = 0; k < 3; ++k) band[(size_t) k].setValue (m.bandWidth[(size_t) k] * 100.0, juce::dontSendNotification);
            repaint();
        }
        void paint (juce::Graphics& g) override
        {
            // the maximizer at work: glue and limiter, live
            auto m = meters.toFloat();
            g.setColour (Theme::bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (m, 8.0f);
            auto row = [&] (juce::Rectangle<float> r, const juce::String& name, float db, juce::Colour c)
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (11.5f, true));
                g.drawText (name, r.removeFromLeft (150), juce::Justification::centredLeft);
                auto bar = r.removeFromLeft (r.getWidth() - 70).reduced (0, 5);
                g.setColour (Theme::bg1);
                g.fillRoundedRectangle (bar, 3.0f);
                g.setColour (c);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, db / 8.0f)), 3.0f);
                g.setColour (Theme::text);
                g.drawText (juce::String (db, 1) + " dB", r, juce::Justification::centredRight);
            };
            auto mr = m.reduced (12, 6);
            row (mr.removeFromTop (mr.getHeight() / 2), "MASTER GLUE", glueDb, Theme::violet);
            row (mr, "LIMITER (loudness)", limDb, limDb > 4.0f ? Theme::red : Theme::gold);
        }
        void resized() override
        {
            auto r = getLocalBounds();
            auto top = r.removeFromTop (30);
            ai.setBounds (top.removeFromLeft (300).reduced (0, 2));
            r.removeFromTop (6);
            for (int k = 0; k < 3; ++k)
            {
                auto line = r.removeFromTop (30);
                label[(size_t) k].setBounds (line.removeFromLeft (260));
                band[(size_t) k].setBounds (line);
                r.removeFromTop (4);
            }
            r.removeFromTop (4);
            meters = r.removeFromTop (56);
            r.removeFromTop (6);
            info.setBounds (r);
        }
    private:
        void timerCallback() override
        {
            const bool on = engine.getState() == AudioEngine::State::Playing && engine.isMasterPreview();
            const float gd = on ? engine.getMasterGlueDb() : 0.0f, ld = on ? engine.getMasterLimiterDb() : 0.0f;
            if (std::abs (gd - glueDb) > 0.05f || std::abs (ld - limDb) > 0.05f) { glueDb = gd; limDb = ld; repaint (meters); }
        }
        AudioEngine& engine;
        std::array<juce::Slider, 3> band;
        std::array<juce::Label, 3> label;
        juce::TextButton ai { "AI: tight bass, open top" };
        juce::Label info;
        juce::Rectangle<int> meters;
        float glueDb = 0, limDb = 0;
    };

    // ===================================================================== reference song
    class ReferenceBar : public juce::Component, private juce::ChangeListener
    {
    public:
        explicit ReferenceBar (AudioEngine& e) : engine (e)
        {
            load.setTooltip ("Pick a released song you love (MP3, WAV...). SpasiX plays it at the same loudness as your master, "
                             "from the same moment - switch back and forth and hear what is different.");
            load.onClick = [this] { choose(); };
            mine.setClickingTogglesState (true);
            ref.setClickingTogglesState (true);
            mine.setRadioGroupId (771);
            ref.setRadioGroupId (771);
            mine.setToggleState (true, juce::dontSendNotification);
            mine.setColour (juce::TextButton::buttonOnColourId, Theme::violet);
            ref.setColour (juce::TextButton::buttonOnColourId, Theme::gold.darker (0.2f));
            mine.onClick = [this] { if (mine.getToggleState()) hearMine(); };
            ref.onClick = [this] { if (ref.getToggleState()) hearReference(); };
            name.setFont (Theme::font (12.5f));
            name.setColour (juce::Label::textColourId, Theme::textDim);
            name.setText ("No reference song - compare your master with a released song you love.", juce::dontSendNotification);
            for (auto* c : { (juce::Component*) &load, (juce::Component*) &mine, (juce::Component*) &ref, (juce::Component*) &name }) addAndMakeVisible (c);
            ref.setEnabled (false);
            engine.addChangeListener (this);
        }
        ~ReferenceBar() override { engine.removeChangeListener (this); alive->store (false); }

        void resized() override
        {
            auto r = getLocalBounds();
            load.setBounds (r.removeFromLeft (170).reduced (0, 2));
            r.removeFromLeft (8);
            mine.setBounds (r.removeFromLeft (110).reduced (0, 2));
            r.removeFromLeft (4);
            ref.setBounds (r.removeFromLeft (120).reduced (0, 2));
            r.removeFromLeft (10);
            name.setBounds (r);
        }

    private:
        void changeListenerCallback (juce::ChangeBroadcaster*) override
        {
            // the reference stopped by itself (end of the file): back to your song
            if (ref.getToggleState() && ! engine.isPreviewPlaying() && engine.getState() != AudioEngine::State::Playing && ! switching)
                mine.setToggleState (true, juce::dontSendNotification);
        }

        void choose()
        {
            chooser = std::make_unique<juce::FileChooser> ("A released song to compare with", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a;*.ogg");
            juce::Component::SafePointer<ReferenceBar> safe (this);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
            {
                if (safe != nullptr && fc.getResult().existsAsFile()) safe->loadFile (fc.getResult());
            });
        }

    public:
        void loadFile (const juce::File& f)
        {
            name.setText ("Loading " + f.getFileName() + "...", juce::dontSendNotification);
            auto flag = alive;
            juce::Component::SafePointer<ReferenceBar> safe (this);
            auto* eng = &engine;
            juce::Thread::launch ([safe, flag, eng, f]
            {
                // its loudness, measured the same way as your master
                juce::AudioFormatManager fm; fm.registerBasicFormats();
                float lufs = -14.0f;
                if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (f) })
                {
                    juce::AudioBuffer<float> b (2, (int) juce::jmin (r->lengthInSamples, (juce::int64) (r->sampleRate * 600)));
                    r->read (&b, 0, b.getNumSamples(), 0, true, true);
                    const float* ch[2] = { b.getReadPointer (0), b.getReadPointer (r->numChannels > 1 ? 1 : 0) };
                    lufs = spasix::measureLoudness (ch, 2, b.getNumSamples(), r->sampleRate).integratedLufs;
                }
                juce::MessageManager::callAsync ([safe, flag, f, lufs]
                {
                    if (safe == nullptr || ! flag->load()) return;
                    safe->file = f;
                    safe->refLufs = lufs;
                    safe->loaded = false;
                    safe->ref.setEnabled (true);
                    safe->name.setText ("Reference: " + f.getFileNameWithoutExtension() + "  (" + juce::String (lufs, 1) + " LUFS - played at your master's loudness)", juce::dontSendNotification);
                });
            });
        }

    private:
        float masterLufs() const
        {
            const auto m = engine.getMasterSettings();
            return m.target == spasix::MasterTarget::Custom ? m.customLufs : spasix::targetLufs (m.target);
        }

        void hearReference()
        {
            if (! file.existsAsFile()) { mine.setToggleState (true, juce::dontSendNotification); return; }
            const double at = engine.getPositionSec();
            const bool wasPlaying = engine.getState() == AudioEngine::State::Playing;
            switching = true;
            engine.setPreviewGainDb (juce::jlimit (-24.0f, 12.0f, masterLufs() - refLufs));
            auto go = [this, at, wasPlaying]
            {
                engine.seekPreview (at);
                if (wasPlaying || true) engine.playPreview (true);
                switching = false;
            };
            if (! loaded)
            {
                auto flag = alive;
                juce::Component::SafePointer<ReferenceBar> safe (this);
                auto* eng = &engine;
                const auto f = file;
                juce::Thread::launch ([safe, flag, eng, f, go]
                {
                    const auto err = eng->previewFile (f);
                    juce::MessageManager::callAsync ([safe, flag, err, go]
                    {
                        if (safe == nullptr || ! flag->load()) return;
                        if (err.isNotEmpty()) { safe->name.setText (err, juce::dontSendNotification); safe->switching = false; return; }
                        safe->loaded = true;
                        go();
                    });
                });
            }
            else go();
        }

        void hearMine()
        {
            const double at = engine.getPreviewPosSec();
            const bool wasRef = engine.isPreviewPlaying();
            engine.playPreview (false);
            engine.setPreviewGainDb (0.0f);
            loaded = false;   // the Pool may play other files with the same player
            if (wasRef)
            {
                engine.setPositionSec (at);
                engine.startPlayback();
            }
        }

        AudioEngine& engine;
        juce::TextButton load { "Reference song..." }, mine { "MY SONG" }, ref { "REFERENCE" };
        juce::Label name;
        juce::File file;
        float refLufs = -14.0f;
        bool loaded = false, switching = false;
        std::unique_ptr<juce::FileChooser> chooser;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };
}
