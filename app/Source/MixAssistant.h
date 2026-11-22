#pragma once

#include "AudioEngine.h"
#include "StudioTheme.h"
#include "spasix/Spectrum.h"
#include "spasix/Modules.h"

/** AI MIX ASSISTANT - listens to every track of the take, like an engineer, and suggests what to change -
    each suggestion with the reason, ticked by default, applied in one click (and everything stays undoable:
    every change is an ordinary EQ point, fader or pan you can see and move).
    It looks for:  parts fighting for the same frequencies,  rumble on parts that don't need lows,
    mud and harshness,  levels far from studio standards,  everything stacked in the centre,
    and a band that isn't grouped yet. Works for any instruments - not only voice and guitar. */
namespace MixAssistant
{
    using S = spasix::SourceType;

    enum class Kind { Rumble, Clash, Mud, Harsh, Level, Pan, Group, None };
    struct Suggestion
    {
        juce::String title, why;
        std::function<void (AudioEngine&)> apply;
        Kind kind = Kind::None;
    };

    inline bool isBass (S s)  { return s == S::Bass; }
    inline bool lowEndOwner (S s) { return s == S::Bass || s == S::Drums; }
    inline bool isLead (S s)  { return s == S::Vocal || s == S::OneMicCombined; }

    /** Studio-standard average loudness of a playing part (dB RMS of the active parts). */
    inline float levelTarget (S s)
    {
        switch (s)
        {
            case S::Vocal: case S::OneMicCombined: case S::PhoneOrLaptopMic: return -18.0f;
            case S::BackingVocal: return -24.0f;
            case S::Drums:        return -20.0f;
            case S::Bass:         return -21.5f;
            case S::Keys:         return -23.0f;
            case S::Horns:        return -22.0f;
            default:              return -21.0f;
        }
    }

    inline float activeRmsDb (const juce::File& f)
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (f) };
        if (r == nullptr) return -100.0f;
        const int len = (int) juce::jmin (r->lengthInSamples, (juce::int64) (r->sampleRate * 240));
        juce::AudioBuffer<float> b (1, juce::jmax (1, len));
        r->read (&b, 0, len, 0, true, false);
        const int block = juce::jmax (1, (int) (r->sampleRate * 0.05));
        std::vector<double> p;
        for (int s = 0; s + block <= len; s += block)
        {
            double e = 0;
            for (int i = 0; i < block; ++i) e += (double) b.getSample (0, s + i) * b.getSample (0, s + i);
            p.push_back (e / block);
        }
        if (p.empty()) return -100.0f;
        const double peak = *std::max_element (p.begin(), p.end());
        double sum = 0; int n = 0;
        for (auto v : p) if (v > peak * 0.001) { sum += v; ++n; }
        return n > 0 && sum > 0 ? (float) (10.0 * std::log10 (sum / n)) : -100.0f;
    }

    /** Adds (or deepens) one EQ point on a track, in an EQ the assistant keeps for itself ("AI mix EQ"). */
    inline void addEqPoint (AudioEngine& e, int track, spasix::EqBand band)
    {
        auto s = e.getTrackSettings (track);
        if (s.inserts.empty()) s = spasix::toRack (s);
        auto it = std::find_if (s.inserts.begin(), s.inserts.end(), [] (const spasix::ModuleSettings& m) { return m.type == spasix::ModuleType::EQ && m.label == "AI mix EQ"; });
        if (it == s.inserts.end())
        {
            spasix::ModuleSettings m;
            m.type = spasix::ModuleType::EQ;
            m.label = "AI mix EQ";
            s.inserts.insert (s.inserts.begin(), m);   // first in the chain: the effects after it see the cleaned sound
            it = s.inserts.begin();
        }
        // same kind of point near the same frequency: replace it, don't stack
        int slot = -1;
        for (int b = 0; b < spasix::maxEqBands; ++b)
        {
            const auto& o = it->bands[(size_t) b];
            if (o.on && o.kind == band.kind && std::abs (std::log2 (o.freq / band.freq)) < 0.35f) { slot = b; break; }
        }
        if (slot < 0) for (int b = 0; b < spasix::maxEqBands; ++b) if (! it->bands[(size_t) b].on) { slot = b; break; }
        if (slot < 0) return;
        it->bands[(size_t) slot] = band;
        if (s.chainName.empty()) s.chainName = "Custom";
        e.setTrackSettings (track, s);
    }

    inline juce::String hz (float f) { return f >= 1000 ? juce::String (f / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz"; }

    /** Listens to the take and lists what an engineer would change. Background-thread safe (reads files). */
    inline std::vector<Suggestion> analyse (AudioEngine& e, int takeIndex)
    {
        std::vector<Suggestion> out;
        if (takeIndex < 0 || takeIndex >= e.getTakes().size()) return out;
        const auto t = e.getTakes()[takeIndex];
        const int n = juce::jmin ((int) t.trackFiles.size(), (int) AudioEngine::maxTracks);
        if (n == 0) return out;
        std::vector<S> kind ((size_t) n);
        std::vector<juce::String> name ((size_t) n);
        std::vector<spasix::Spectrum> spec ((size_t) n);
        std::vector<spasix::ChannelSettings> cs ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            kind[(size_t) i] = i < t.sources.size() ? (S) t.sources[i] : S::Generic;
            name[(size_t) i] = i < t.trackNames.size() ? t.trackNames[i] : "Track " + juce::String (i + 1);
            spec[(size_t) i] = e.trackSpectrum (takeIndex, i);
            cs[(size_t) i] = e.getTrackSettings (i);
        }
        auto peakOf = [] (const spasix::Spectrum& s) { return *std::max_element (s.db.begin(), s.db.end()); };
        auto bandAvg = [] (const spasix::Spectrum& s, float lo, float hi)
        {
            double p = 0; int c = 0;
            for (int k = 0; k < spasix::Spectrum::bands; ++k) { const float f = spasix::Spectrum::freqOf (k); if (f >= lo && f < hi) { p += std::pow (10.0, s.db[(size_t) k] / 10.0); ++c; } }
            return (float) (10.0 * std::log10 (p / juce::jmax (1, c) + 1e-14));
        };
        auto hasLowCut = [] (const spasix::ChannelSettings& s, float below)
        {
            if (s.inserts.empty()) return s.hpfOn && s.hpfHz >= below * 0.8f;
            for (auto& m : s.inserts) if (m.type == spasix::ModuleType::EQ && ! m.bypass) for (auto& b : m.bands) if (b.on && b.kind == spasix::EqBand::LowCut && b.freq >= below * 0.8f) return true;
            return s.hpfOn && s.hpfHz >= below * 0.8f;
        };
        auto priority = [&] (int i, float f)
        {
            const auto s = kind[(size_t) i];
            if (f < 250.0f) return s == S::Bass ? 0 : s == S::Drums ? 1 : isLead (s) ? 3 : 4;
            if (f < 6000.0f) return isLead (s) ? 0 : s == S::BackingVocal ? 2 : s == S::Drums ? 3 : 4;
            return isLead (s) ? 0 : s == S::Drums ? 1 : 3;
        };

        // 1. rumble: lows on parts that don't need them (they muddy the bass and kick)
        for (int i = 0; i < n; ++i)
        {
            if (lowEndOwner (kind[(size_t) i]) || cs[(size_t) i].mute) continue;
            const float lows = bandAvg (spec[(size_t) i], 25, 90), pk = peakOf (spec[(size_t) i]);
            const float cut = isLead (kind[(size_t) i]) || kind[(size_t) i] == S::BackingVocal ? 90.0f : 80.0f;
            if (lows > pk - 22.0f && ! hasLowCut (cs[(size_t) i], cut))
                out.push_back ({ "Low cut at " + hz (cut) + " on " + name[(size_t) i],
                                 name[(size_t) i] + " has rumble / boom below " + hz (cut) + " (" + juce::String (juce::roundToInt (lows - pk)) + " dB under its peak). "
                                 "Nobody hears it as music - it just makes the bass and kick less clear.",
                                 [i, cut] (AudioEngine& eng) { addEqPoint (eng, i, { true, spasix::EqBand::LowCut, cut, 0.0f, 0.707f, 2 }); }, Kind::Rumble });
        }

        // 2. parts fighting for the same frequencies: the less important one makes room
        for (int i = 0; i < n; ++i)
            for (int j = i + 1; j < n; ++j)
            {
                if (cs[(size_t) i].mute || cs[(size_t) j].mute) continue;
                const auto clashes = spasix::findClashes (spec[(size_t) i], spec[(size_t) j], 60.0f, 6000.0f);
                for (size_t c = 0; c < clashes.size() && c < 2; ++c)
                {
                    const auto& cl = clashes[c];
                    if (cl.severity < 0.45f) continue;
                    const int pi = priority (i, cl.hz), pj = priority (j, cl.hz);
                    if (pi == pj) continue;
                    const int loser = pi > pj ? i : j, winner = pi > pj ? j : i;
                    const float depth = -(2.0f + 2.5f * cl.severity);
                    const float q = juce::jlimit (0.7f, 3.0f, 1.4f / cl.widthOct);
                    out.push_back ({ name[(size_t) loser] + ": " + juce::String (depth, 1) + " dB at " + hz (cl.hz),
                                     name[(size_t) loser] + " and " + name[(size_t) winner] + " fight around " + hz (cl.hz) + ". "
                                     + (cl.hz < 250 ? name[(size_t) winner] + " owns the low end there" : name[(size_t) winner] + " leads there")
                                     + " - a small dip on " + name[(size_t) loser] + " lets both be heard.",
                                     [loser, cl, depth, q] (AudioEngine& eng) { addEqPoint (eng, loser, { true, spasix::EqBand::Peak, cl.hz, depth, q, 1 }); }, Kind::Clash });
                }
            }

        // 3. mud and harshness on a part
        for (int i = 0; i < n; ++i)
        {
            if (cs[(size_t) i].mute) continue;
            const auto& s = spec[(size_t) i];
            const float body = bandAvg (s, 500, 2000);
            const float mud = bandAvg (s, 200, 450), harsh = bandAvg (s, 2500, 5000);
            if (! lowEndOwner (kind[(size_t) i]) && mud > body + 7.0f)
                out.push_back ({ name[(size_t) i] + ": -3 dB at 300 Hz (mud)",
                                 name[(size_t) i] + " is heavy around 200-450 Hz (" + juce::String (juce::roundToInt (mud - body)) + " dB over its middle): a boxy, muddy colour that builds up fast with several parts.",
                                 [i] (AudioEngine& eng) { addEqPoint (eng, i, { true, spasix::EqBand::Peak, 300.0f, -3.0f, 1.0f, 1 }); }, Kind::Mud });
            if (harsh > body + 4.0f && kind[(size_t) i] != S::Drums)
                out.push_back ({ name[(size_t) i] + ": -2.5 dB at 3.5 kHz (harsh)",
                                 name[(size_t) i] + " is sharp around 2.5-5 kHz - the range ears are most sensitive to. A small dip makes it easier to listen to, loud.",
                                 [i] (AudioEngine& eng) { addEqPoint (eng, i, { true, spasix::EqBand::Peak, 3500.0f, -2.5f, 1.2f, 1 }); }, Kind::Harsh });
        }

        // 4. levels: each part near the studio standard for its kind (only when clearly off)
        for (int i = 0; i < n; ++i)
        {
            if (cs[(size_t) i].mute) continue;
            const float rms = activeRmsDb (t.trackFiles[i]);
            if (rms < -90.0f) continue;
            const float now = rms + cs[(size_t) i].faderDb;
            const float want = juce::jlimit (-24.0f, 12.0f, levelTarget (kind[(size_t) i]) - rms);
            if (std::abs (now - levelTarget (kind[(size_t) i])) > 4.0f)
                out.push_back ({ name[(size_t) i] + ": volume " + (want >= 0 ? "+" : "") + juce::String (want, 1) + " dB",
                                 name[(size_t) i] + " plays at " + juce::String (now, 1) + " dB on average; parts like it sit around " + juce::String (levelTarget (kind[(size_t) i]), 1)
                                 + " dB in a finished mix" + (isLead (kind[(size_t) i]) ? " - the voice on top." : "."),
                                 [i, want] (AudioEngine& eng) { auto s = eng.getTrackSettings (i); s.faderDb = want; eng.setTrackSettings (i, s); }, Kind::Level });
        }

        // 5. everything in the centre: spread the parts (the voice, bass and kick stay in the middle)
        {
            std::vector<int> movable;
            for (int i = 0; i < n; ++i)
                if (! isLead (kind[(size_t) i]) && ! lowEndOwner (kind[(size_t) i]) && std::abs (cs[(size_t) i].pan) < 0.05f && ! cs[(size_t) i].mute) movable.push_back (i);
            if (movable.size() >= 2)
            {
                juce::StringArray names;
                for (int i : movable) names.add (name[(size_t) i]);
                out.push_back ({ "Spread " + names.joinIntoString (", ") + " left and right",
                                 "They all sit in the centre, on top of the voice. Placed left and right they get their own space and the voice stays clear in the middle.",
                                 [movable] (AudioEngine& eng)
                                 {
                                     for (size_t k = 0; k < movable.size(); ++k)
                                     {
                                         auto s = eng.getTrackSettings (movable[k]);
                                         const float amount = 0.35f + 0.15f * (float) (k / 2);
                                         s.pan = (k % 2 == 0 ? -1.0f : 1.0f) * juce::jmin (0.7f, amount);
                                         eng.setTrackSettings (movable[k], s);
                                     }
                                 }, Kind::Pan });
            }
        }

        // 6. a band that isn't grouped yet
        if (n >= 3 && ! e.getRoomSettings().on)
        {
            bool any = false;
            for (int g = 0; g < spasix::numGroups; ++g) any |= e.getGroupSettings (g).glue > 0.0f;
            if (! any)
                out.push_back ({ "Group the band and give it one room",
                                 "Vocals, guitars, drums... each in its group with a little glue, and one shared room - so the parts sound like one band playing together.",
                                 [takeIndex] (AudioEngine& eng) { eng.organiseSession (takeIndex); }, Kind::Group });
        }
        if (out.empty())
            out.push_back ({ "Nothing to fix - your mix is in good shape", "No fights between parts, no rumble, levels and placement are fine. Trust your ears now.", {} });
        return out;
    }

    /** The window: every suggestion with its reason and a tick, then 'Apply the ticked ones'. */
    class Panel : public juce::Component
    {
    public:
        Panel (AudioEngine& e, std::vector<Suggestion> s, std::function<void (const juce::String&)> doneFn)
            : engine (e), items (std::move (s)), done (std::move (doneFn))
        {
            for (auto& it : items)
            {
                auto* t = ticks.add (new juce::ToggleButton (it.title));
                t->setToggleState (it.apply != nullptr, juce::dontSendNotification);
                t->setEnabled (it.apply != nullptr);
                list.addAndMakeVisible (t);
                auto* l = reasons.add (new juce::Label ({}, it.why));
                l->setFont (Theme::font (12.5f));
                l->setColour (juce::Label::textColourId, Theme::textDim);
                l->setJustificationType (juce::Justification::topLeft);
                l->setMinimumHorizontalScale (1.0f);
                list.addAndMakeVisible (l);
            }
            view.setViewedComponent (&list, false);
            view.setScrollBarsShown (true, false);
            addAndMakeVisible (view);
            apply.setColour (juce::TextButton::buttonColourId, Theme::gold.darker (0.35f));
            apply.onClick = [this]
            {
                int k = 0; juce::StringArray did;
                for (size_t i = 0; i < items.size(); ++i)
                    if (items[i].apply && ticks[(int) i]->getToggleState()) { items[i].apply (engine); did.add (items[i].title); ++k; }
                if (done) done (k == 0 ? juce::String ("Nothing applied.") : "Applied " + juce::String (k) + (k == 1 ? " change" : " changes") + ": " + did.joinIntoString ("; ")
                                                                            + ".  Press Play and compare with BEFORE / AFTER - every change is an EQ point, fader or pan you can move.");
            };
            close.onClick = [this] { if (done) done ({}); };
            addAndMakeVisible (apply);
            addAndMakeVisible (close);
            title.setFont (Theme::font (17.0f, true));
            title.setColour (juce::Label::textColourId, Theme::text);
            title.setText ("AI mix assistant - " + juce::String ((int) items.size()) + (items.size() == 1 ? " suggestion" : " suggestions") + " for this take", juce::dontSendNotification);
            addAndMakeVisible (title);
            setSize (880, 620);
        }

        void paint (juce::Graphics& g) override { g.fillAll (Theme::bg1); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (18, 14);
            title.setBounds (r.removeFromTop (28));
            r.removeFromTop (8);
            auto b = r.removeFromBottom (40);
            close.setBounds (b.removeFromRight (120));
            b.removeFromRight (10);
            apply.setBounds (b.removeFromRight (280));
            r.removeFromBottom (10);
            view.setBounds (r);
            const int w = r.getWidth() - view.getScrollBarThickness() - 4;
            int y = 0;
            for (int i = 0; i < ticks.size(); ++i)
            {
                ticks[i]->setBounds (0, y, w, 26);
                reasons[i]->setBounds (28, y + 26, w - 30, 36);
                y += 70;
            }
            list.setSize (w, juce::jmax (y, r.getHeight()));
        }

    private:
        AudioEngine& engine;
        std::vector<Suggestion> items;
        std::function<void (const juce::String&)> done;
        juce::Component list;
        juce::Viewport view;
        juce::OwnedArray<juce::ToggleButton> ticks;
        juce::OwnedArray<juce::Label> reasons;
        juce::TextButton apply { "Apply the ticked ones" }, close { "Close" };
        juce::Label title;
    };
}
