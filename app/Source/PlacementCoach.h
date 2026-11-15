#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"

/** Live mic coach on the Setup page.
    One mic for voice + guitar: listens while you sing and play, estimates how loud the voice is against the guitar
    (a voice is one clear pitch, a strummed guitar is many notes at once) and says where to move the mic.
    Vocals + guitar on two mics: a 5-second "bleed test" (guitar only) measures how much guitar leaks into the vocal mic.
    Every mode: input level - turn the gain up / down. */
class PlacementCoach : public juce::Component, private juce::Timer, private juce::ChangeListener
{
public:
    explicit PlacementCoach (AudioEngine& e) : engine (e)
    {
        bleedButton.setColour (juce::TextButton::buttonColourId, Theme::goldDeep.darker (0.3f));
        bleedButton.setTooltip ("Play the guitar for 5 seconds WITHOUT singing: SpasiX measures how much guitar the vocal mic hears.");
        bleedButton.onClick = [this]
        {
            testing = true;
            engine.startSoundCheck (5.0);
            bleedText = "Listening... play the guitar now, don't sing (5 seconds).";
            repaint();
        };
        resetButton.onClick = [this] { voiceDb = guitarDb = -100.0f; voiceN = guitarN = 0; repaint(); };
        addChildComponent (bleedButton);
        addChildComponent (resetButton);
        engine.addChangeListener (this);
        startTimerHz (6);
    }
    ~PlacementCoach() override { engine.removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        const auto mode = engine.getSession().mode;
        auto r = getLocalBounds().toFloat();
        g.setColour (Theme::bg1);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (Theme::cyan.withAlpha (0.6f));
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.2f);
        r = r.reduced (16, 10);
        g.setColour (Theme::cyan);
        g.setFont (Theme::font (13.0f, true));
        g.drawText (mode == spasix::RecordingMode::OneMic ? "MIC PLACEMENT COACH - live" : mode == spasix::RecordingMode::SplitRig ? "TWO MICS - BLEED CHECK" : "INPUT LEVEL - live",
                    r.removeFromTop (20), juce::Justification::centredLeft);
        r.removeFromTop (6);

        // level
        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        g.drawText (levelText, r.removeFromTop (22), juce::Justification::centredLeft, true);
        r.removeFromTop (6);

        if (mode == spasix::RecordingMode::OneMic)
        {
            // the balance meter: guitar louder <- -> voice louder, green = just right
            auto meter = r.removeFromTop (26);
            auto labels = r.removeFromTop (16);
            const float lo = -12.0f, hi = 18.0f;
            auto xFor = [&] (float db) { return meter.getX() + (juce::jlimit (lo, hi, db) - lo) / (hi - lo) * meter.getWidth(); };
            g.setColour (Theme::panelHi);
            g.fillRoundedRectangle (meter, 6.0f);
            g.setColour (Theme::green.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (xFor (3.0f), meter.getY(), xFor (9.0f) - xFor (3.0f), meter.getHeight()));
            if (voiceN > 4 && guitarN > 4)
            {
                const float b = voiceDb - guitarDb;
                const float x = xFor (b);
                g.setColour (b >= 3.0f && b <= 9.0f ? Theme::green : Theme::amber);
                g.fillRoundedRectangle (juce::Rectangle<float> (x - 4, meter.getY() - 3, 8, meter.getHeight() + 6), 3.0f);
            }
            g.setColour (Theme::textDim);
            g.setFont (Theme::font (11.0f, true));
            g.drawText ("GUITAR LOUDER", labels, juce::Justification::centredLeft);
            g.drawText ("JUST RIGHT", labels.withX (xFor (3.0f)).withWidth (xFor (9.0f) - xFor (3.0f)), juce::Justification::centred);
            g.drawText ("VOICE LOUDER", labels, juce::Justification::centredRight);
            r.removeFromTop (8);
            g.setColour (adviceColour);
            g.setFont (Theme::font (16.0f, true));
            g.drawFittedText (advice, r.toNearestInt(), juce::Justification::topLeft, 4);
        }
        else if (mode == spasix::RecordingMode::SplitRig)
        {
            g.setColour (bleedColour);
            g.setFont (Theme::font (14.5f, true));
            g.drawFittedText (bleedText, r.withTrimmedBottom (40).toNearestInt(), juce::Justification::topLeft, 6);
        }
        else
        {
            g.setColour (adviceColour);
            g.setFont (Theme::font (15.0f, true));
            g.drawFittedText (advice, r.toNearestInt(), juce::Justification::topLeft, 3);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (16, 10).removeFromBottom (32);
        bleedButton.setBounds (b.removeFromLeft (260));
        resetButton.setBounds (getLocalBounds().reduced (16, 10).removeFromBottom (32).removeFromRight (120));
    }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        const auto mode = engine.getSession().mode;
        bleedButton.setVisible (mode == spasix::RecordingMode::SplitRig);
        resetButton.setVisible (mode == spasix::RecordingMode::OneMic);
        if (testing && engine.hasSoundCheckResults() && engine.getState() == AudioEngine::State::Stopped)
        {
            testing = false;
            const auto res = engine.getSoundCheckResults();
            const auto& s = engine.getSession();
            int v = -1, gtr = -1;
            for (int i = 0; i < (int) s.tracks.size(); ++i)
            {
                if (s.tracks[(size_t) i].source == spasix::SourceType::Vocal && v < 0) v = i;
                else if (s.tracks[(size_t) i].source != spasix::SourceType::Vocal && gtr < 0) gtr = i;
            }
            if (v < 0 || gtr < 0 || v >= (int) res.size() || gtr >= (int) res.size()) return;
            const float leak = res[(size_t) v].loudnessLufs - res[(size_t) gtr].loudnessLufs;
            if (res[(size_t) gtr].peakDb < -50.0f)
            {
                bleedText = "I didn't hear the guitar on its input - check the cable and the INST button, then test again.";
                bleedColour = Theme::amber;
            }
            else if (leak < -24.0f)
            {
                bleedText = "Great: the vocal mic hears almost no guitar (" + juce::String (juce::roundToInt (leak)) + " dB). Vocal and guitar stay separate - record!";
                bleedColour = Theme::green;
            }
            else if (leak < -14.0f)
            {
                bleedText = "OK (" + juce::String (juce::roundToInt (leak)) + " dB). Better: turn the BACK of the vocal mic towards the guitar, and sing a little closer (5-10 cm) with the vocal gain a bit lower.";
                bleedColour = Theme::amber;
            }
            else
            {
                bleedText = "Too much guitar in the vocal mic (" + juce::String (juce::roundToInt (leak)) + " dB). Point the back of the mic at the guitar, move the mic "
                            "20-30 cm further from the guitar body, sing closer (5-10 cm) and lower the vocal GAIN a little. Then test again.";
                bleedColour = Theme::red;
            }
            repaint();
        }
    }

    void timerCallback() override
    {
        if (! isShowing()) return;
        changeListenerCallback (nullptr);
        const auto& s = engine.getSession();
        if (s.tracks.empty()) return;
        const double fs = engine.getSampleRate();
        const int n = (int) (fs * 0.4);
        engine.copyRecentInput (0, buf, n);

        // level
        float pk = 0; double e = 0;
        for (auto v : buf) { pk = juce::jmax (pk, std::abs (v)); e += (double) v * v; }
        const float rmsDb = (float) (10.0 * std::log10 (e / juce::jmax (1, n) + 1e-12));
        const float pkDb = juce::Decibels::gainToDecibels (pk, -100.0f);
        peakHold = juce::jmax (pkDb, peakHold - 1.5f);
        if (peakHold < -55.0f)       { levelText = "No sound yet - sing / play, and check the cable and GAIN."; }
        else if (peakHold > -1.0f)   { levelText = "TOO LOUD - turn the GAIN down a little (peak " + juce::String (peakHold, 1) + " dB)"; }
        else if (peakHold < -20.0f)  { levelText = "Too quiet - turn the GAIN up (peak " + juce::String (peakHold, 1) + " dB)"; }
        else                         { levelText = "Level good (peak " + juce::String (peakHold, 1) + " dB)"; }

        if (s.mode == spasix::RecordingMode::OneMic && rmsDb > -50.0f)
        {
            // how "one clear pitch" is it? voice = high periodicity, strummed guitar = low
            const int dec = juce::jmax (1, (int) (fs / 12000.0));
            std::vector<float> y;
            float lp = 0, hpPrev = 0, hpOut = 0;
            for (int i = 0; i < n; ++i)
            {
                const float x = buf[(size_t) i];
                hpOut = 0.97f * (hpOut + x - hpPrev); hpPrev = x;   // ~250 Hz high-pass
                lp += 0.35f * (hpOut - lp);                          // ~3 kHz low-pass
                if (i % dec == 0) y.push_back (lp);
            }
            const double yfs = fs / dec;
            const int minLag = (int) (yfs / 500.0), maxLag = (int) (yfs / 80.0);
            double r0 = 0;
            for (auto v : y) r0 += (double) v * v;
            double best = 0;
            for (int lag = minLag; lag <= maxLag && lag < (int) y.size() / 2; ++lag)
            {
                double acc = 0;
                for (size_t i = 0; i + (size_t) lag < y.size(); ++i) acc += (double) y[i] * y[i + (size_t) lag];
                best = juce::jmax (best, acc / (r0 + 1e-12));
            }
            if (best > 0.55)      { voiceDb = voiceN == 0 ? rmsDb : voiceDb * 0.85f + rmsDb * 0.15f; ++voiceN; }
            else if (best < 0.35) { guitarDb = guitarN == 0 ? rmsDb : guitarDb * 0.85f + rmsDb * 0.15f; ++guitarN; }

            if (voiceN <= 4 || guitarN <= 4)
            {
                advice = "Sing and play together for a few seconds (verse + strumming)...";
                adviceColour = Theme::textDim;
            }
            else
            {
                const float b = voiceDb - guitarDb;
                if (b < 1.0f)       { advice = "Guitar is louder than your voice: aim the mic higher, towards your mouth (or move it 5 cm closer to you)."; adviceColour = Theme::amber; }
                else if (b < 3.0f)  { advice = "Almost: tilt the mic a little up towards your mouth."; adviceColour = Theme::amber; }
                else if (b <= 9.0f) { advice = "Perfect placement - your voice sits just in front of the guitar. Record!"; adviceColour = Theme::green; }
                else if (b <= 12.0f){ advice = "Almost: tilt the mic a little down towards the guitar."; adviceColour = Theme::amber; }
                else                { advice = "Voice is much louder than the guitar: aim the mic lower, towards where the neck meets the body."; adviceColour = Theme::amber; }
            }
        }
        else if (s.mode != spasix::RecordingMode::OneMic && s.mode != spasix::RecordingMode::SplitRig)
        {
            advice = peakHold > -1.0f ? "Back off a little or lower the GAIN." : peakHold < -20.0f ? "Sing 5-15 cm from the mic and turn the GAIN up." : "Good - you're ready to record.";
            adviceColour = peakHold >= -20.0f && peakHold <= -1.0f ? Theme::green : Theme::amber;
        }
        repaint();
    }

    AudioEngine& engine;
    std::vector<float> buf;
    float peakHold = -100.0f, voiceDb = -100.0f, guitarDb = -100.0f;
    int voiceN = 0, guitarN = 0;
    bool testing = false;
    juce::String levelText, advice, bleedText { "Play the guitar only (don't sing) and press the button: SpasiX measures how much guitar your vocal mic hears." };
    juce::Colour adviceColour { Theme::textDim }, bleedColour { Theme::text };
    juce::TextButton bleedButton { "Bleed test (play guitar only, 5 s)" }, resetButton { "Start over" };
};
