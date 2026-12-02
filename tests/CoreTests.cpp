#include "spasix/Groups.h"
#include "spasix/Spectrum.h"
#include "spasix/Tonal.h"
#include "spasix/Modules.h"
#include <algorithm>
#include <limits>
// Core engine tests - no framework needed, run with ctest or directly.

#include "spasix/Analysis.h"
#include "spasix/BleedCanceller.h"
#include "spasix/BleedRemoval.h"
#include "spasix/ChannelStrip.h"
#include "spasix/Loudness.h"
#include "spasix/Mastering.h"
#include "spasix/Arranger.h"
#include "spasix/Music.h"
#include "spasix/PresetImport.h"
#include "spasix/SongPolish.h"
#include "spasix/Biquad.h"
#include "spasix/Repair.h"
#include "spasix/Sync.h"
#include "spasix/Recipe.h"
#include "spasix/ToneMatch.h"
#include "spasix/Instruments.h"
#include "spasix/Detect.h"
#include "spasix/PitchCorrect.h"
#include "spasix/Dynamics.h"
#include <cstring>

#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace spasix;

static int failures = 0, checks = 0;

#define CHECK(cond) do { ++checks; if (! (cond)) { ++failures; std::printf ("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, tol) do { ++checks; const double va = (a), vb = (b); if (std::abs (va - vb) > (tol)) { ++failures; \
    std::printf ("  FAIL %s:%d  %s = %.4f, expected %.4f +- %.4f\n", __FILE__, __LINE__, #a, va, vb, (double) (tol)); } } while (0)

static const double fs = 48000.0;

static std::vector<float> sine (double hz, double seconds, float amp)
{
    std::vector<float> v ((size_t) (seconds * fs));
    for (size_t i = 0; i < v.size(); ++i) v[i] = amp * (float) std::sin (2.0 * kPi * hz * (double) i / fs);
    return v;
}

static float rmsDb (const std::vector<float>& v, size_t from = 0)
{
    double e = 0;
    for (size_t i = from; i < v.size(); ++i) e += (double) v[i] * v[i];
    return powerToDb (e / (double) std::max<size_t> (1, v.size() - from));
}

/** A crude "sung" melody: harmonic tones with a vibrato-free envelope and short gaps. */
static std::vector<float> singNotes (const std::vector<double>& midiNotes, double noteSec, double gapSec, float amp, std::vector<double> detuneCents = {})
{
    std::vector<float> out;
    std::mt19937 rng (7);
    std::normal_distribution<float> noise (0.0f, 0.0004f);
    for (size_t k = 0; k < midiNotes.size(); ++k)
    {
        const double cents = k < detuneCents.size() ? detuneCents[k] : 0.0;
        const double hz = 440.0 * std::pow (2.0, (midiNotes[k] - 69.0 + cents / 100.0) / 12.0);
        const int len = (int) (noteSec * fs);
        double ph = 0;
        for (int i = 0; i < len; ++i)
        {
            const double env = std::min (1.0, std::min (i / (0.03 * fs), (len - i) / (0.05 * fs)));
            ph += 2.0 * kPi * hz / fs;
            const double s = std::sin (ph) + 0.5 * std::sin (2 * ph) + 0.25 * std::sin (3 * ph) + 0.12 * std::sin (4 * ph);
            out.push_back ((float) (amp * env * s / 1.9) + noise (rng));
        }
        for (int i = 0; i < (int) (gapSec * fs); ++i) out.push_back (noise (rng));
    }
    return out;
}

static bool hasIssue (const TakeReport& r, IssueType t)
{
    for (auto& i : r.issues) if (i.type == t && i.severity != Severity::Info) return true;
    return false;
}

static void test (const char* name, const std::function<void()>& fn)
{
    const int before = failures;
    fn();
    std::printf ("%s %s\n", failures == before ? "[ ok ]" : "[FAIL]", name);
}

int main()
{
    test ("changing effects while playing: no click, no gap (the old sound fades out under the new one)", []
    {
        ChannelSettings a; a.hpfOn = false; a.compOn = false;
        ModuleSettings eq; eq.type = ModuleType::EQ; eq.bands[0] = { true, EqBand::Peak, 1000.0f, 6.0f, 1.0f, 1 };
        a.inserts = { eq };
        ChannelSettings b = a;
        ModuleSettings rv; rv.type = ModuleType::Reverb; rv.mix = 0.3f;
        ModuleSettings cp; cp.type = ModuleType::Compressor; cp.comp = { -30.0f, 6.0f, 6.0f, 5.0f, 100.0f, 6.0f };
        b.inserts = { cp, rv };   // a whole different preset
        ChannelStrip st; st.prepare (fs, 512); st.setSettings (a);
        std::vector<float> in (512), L (512), R (512);
        long long t = 0; float worst = 0, prev = 0; bool first = true;
        for (int blk = 0; blk < 40; ++blk)
        {
            if (blk == 20)
            {
                auto p = st.prepareChains (b);      // built outside the audio lock
                CHECK (p.newChain);
                st.applySettings (b, std::move (p)); // the swap
            }
            for (int i = 0; i < 512; ++i, ++t) in[(size_t) i] = 0.3f * (float) std::sin (2 * 3.14159265 * 220 * (double) t / fs);
            std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            st.process (in.data(), L.data(), R.data(), 512);
            for (int i = 0; i < 512; ++i)
            {
                if (! first && blk >= 18 && blk <= 24) worst = std::max (worst, std::abs (L[(size_t) i] - prev));
                prev = L[(size_t) i]; first = false;
            }
        }
        // a 220 Hz tone at this level moves at most ~0.02 per sample: anything far bigger would be a click
        std::printf ("    biggest sample step around the switch: %.4f\n", worst);
        CHECK (worst < 0.06f);
        // the same effects with new knob values: no rebuild at all (the reverb tail keeps ringing)
        ChannelSettings c = b; c.inserts[1].mix = 0.4f;
        CHECK (! st.prepareChains (c).newChain);
    });

    test ("automation on a track: volume glides without clicks, -40 = silent, pan and room move", []
    {
        ChannelSettings cs; cs.hpfOn = false; cs.compOn = false;
        ChannelStrip st; st.prepare (fs, 512); st.setSettings (cs);
        std::vector<float> in (512), L (512), R (512);
        long long t = 0;
        auto block = [&] (float db, float pan, float room)
        {
            for (int i = 0; i < 512; ++i, ++t) in[(size_t) i] = 0.5f * (float) std::sin (2 * 3.14159265 * 200 * (double) t / fs);
            std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            st.setAutomation (db, pan, room);
            st.process (in.data(), L.data(), R.data(), 512);
        };
        const float nan = std::numeric_limits<float>::quiet_NaN();
        for (int k = 0; k < 8; ++k) block (0.0f, nan, nan);
        float before = 0; for (float v : L) before = std::max (before, std::abs (v));
        // a sudden -20 dB: the change glides over the block - the biggest step between samples stays tiny
        block (-20.0f, nan, nan);
        float jump = 0; for (int i = 1; i < 512; ++i) jump = std::max (jump, std::abs (L[(size_t) i] - L[(size_t) i - 1]));
        block (-20.0f, nan, nan);
        float after = 0; for (float v : L) after = std::max (after, std::abs (v));
        std::printf ("    peak %.3f -> %.3f (%.1f dB), biggest sample step %.4f\n", before, after, 20 * std::log10 (after / before), jump);
        CHECK (std::abs (20 * std::log10 (after / before) + 20.0) < 0.3);
        CHECK (jump < 0.05f);
        block (-40.0f, nan, nan); block (-40.0f, nan, nan);
        float silent = 0; for (float v : L) silent = std::max (silent, std::abs (v));
        CHECK (silent < 1.0e-6f);
        // pan hard left: the right side goes quiet
        block (0.0f, -1.0f, nan); block (0.0f, -1.0f, nan);
        float r = 0, l = 0; for (int i = 0; i < 512; ++i) { r = std::max (r, std::abs (R[(size_t) i])); l = std::max (l, std::abs (L[(size_t) i])); }
        CHECK (r < 1.0e-4f && l > 0.5f);
        // room automation sends into the room bus even when the track's own send is 0
        std::vector<float> bus (512, 0.0f);
        st.setRoomBus (bus.data());
        block (0.0f, nan, 0.5f); std::fill (bus.begin(), bus.end(), 0.0f); block (0.0f, nan, 0.5f);
        float sent = 0; for (float v : bus) sent = std::max (sent, std::abs (v));
        CHECK (sent > 0.1f);
        st.clearAutomation();
    });

    test ("master: band width keeps a mono bass and opens the highs; flat when neutral", []
    {
        auto sideOut = [] (MasterSettings m, double hz)
        {
            MasteringChain c; c.prepare (fs, 1024); m.glue = 0; m.warmth = 0; m.ceilingDb = 0; c.setSettings (m);
            std::vector<float> l (1024), r (1024); double es = 0; long long t = 0;
            for (int blk = 0; blk < 60; ++blk)
            {
                for (int i = 0; i < 1024; ++i, ++t) { const float v = 0.1f * (float) std::sin (2 * 3.14159265 * hz * (double) t / fs); l[(size_t) i] = v; r[(size_t) i] = -v; }   // pure side
                c.process (l.data(), r.data(), 1024);
                if (blk > 30) for (int i = 0; i < 1024; ++i) es += 0.25 * (double) (l[(size_t) i] - r[(size_t) i]) * (l[(size_t) i] - r[(size_t) i]);
            }
            return 10.0 * std::log10 (es / (31 * 1024 * 0.005));
        };
        MasterSettings neutral; neutral.width = 1.0f;
        MasterSettings tight = neutral; tight.bandWidth = { 0.2f, 1.0f, 1.4f };
        const double lo0 = sideOut (neutral, 80), lo1 = sideOut (tight, 80), md0 = sideOut (neutral, 1000), md1 = sideOut (tight, 1000), hi0 = sideOut (neutral, 9000), hi1 = sideOut (tight, 9000);
        std::printf ("    side at 80 Hz %.1f -> %.1f dB, 1 kHz %.1f -> %.1f dB, 9 kHz %.1f -> %.1f dB\n", lo0, lo1, md0, md1, hi0, hi1);
        CHECK (lo1 < lo0 - 10.0);
        CHECK (std::abs (md1 - md0) < 0.6);
        CHECK (hi1 > hi0 + 2.0);
    });

    test ("tonal balance: a dark mix reads dark and the match brightens it", []
    {
        // pink-ish noise with the top rolled off
        std::vector<float> x ((size_t) fs * 6);
        uint32_t seed = 1; double b0 = 0, b1 = 0, b2 = 0, lp = 0;
        for (auto& v : x)
        {
            seed = seed * 1664525u + 1013904223u;
            const double w = ((double) (seed >> 8) / 16777216.0) * 2.0 - 1.0;
            b0 = 0.99765 * b0 + w * 0.0990460; b1 = 0.96300 * b1 + w * 0.2965164; b2 = 0.57000 * b2 + w * 1.0526913;
            const double pink = (b0 + b1 + b2 + w * 0.1848) * 0.05;
            lp += 0.06 * (pink - lp);   // dull: ~460 Hz roll-off
            v = (float) lp;
        }
        const auto sp = averageSpectrum (x.data(), (int) x.size(), fs);
        const auto rep = analyseTonal (sp, TonalStyle::Pop);
        std::printf ("    deviations: lows %+.1f, low-mids %+.1f, mids %+.1f, presence %+.1f, air %+.1f dB\n",
                     rep.deviationDb[0], rep.deviationDb[1], rep.deviationDb[2], rep.deviationDb[3], rep.deviationDb[4]);
        CHECK (rep.deviationDb[4] < -3.0f);
        std::vector<std::string> what;
        const auto m = matchTonal (MasterSettings(), rep, what);
        for (auto& w : what) std::printf ("    %s\n", w.c_str());
        CHECK (m.brightness > 0.3f);
    });

    auto sineThrough = [] (ModuleSettings m, double hz, double amp = 0.25)
    {
        FxModule mod (m);
        mod.prepare (fs, 1024);
        std::vector<float> l (1024), r (1024);
        double ein = 0, eout = 0; long long t = 0;
        for (int blk = 0; blk < 60; ++blk)
        {
            for (int i = 0; i < 1024; ++i, ++t) l[(size_t) i] = r[(size_t) i] = (float) (amp * std::sin (2.0 * 3.14159265 * hz * (double) t / fs));
            std::vector<float> in = l;
            mod.process (l.data(), r.data(), 1024, 0);
            if (blk >= 30) for (int i = 0; i < 1024; ++i) { ein += (double) in[(size_t) i] * in[(size_t) i]; eout += (double) l[(size_t) i] * l[(size_t) i]; }
        }
        return 10.0 * std::log10 (eout / ein);
    };

    test ("Pro EQ: the drawn curve is exactly what you hear (8 bands, notch, 48 dB cut)", [&]
    {
        ModuleSettings m; m.type = ModuleType::EQ;
        m.bands[0] = { true, EqBand::LowCut, 120.0f, 0.0f, 0.707f, 4 };
        m.bands[1] = { true, EqBand::Peak, 350.0f, -4.0f, 1.2f, 1 };
        m.bands[2] = { true, EqBand::Notch, 1000.0f, 0.0f, 2.0f, 1 };
        m.bands[3] = { true, EqBand::Peak, 3000.0f, 3.0f, 0.9f, 1 };
        m.bands[7] = { true, EqBand::HighShelf, 10000.0f, 2.5f, 0.7f, 1 };
        for (double hz : { 60.0, 350.0, 1000.0, 3000.0, 12000.0 })
        {
            const double drawn = eqResponseDb (m.bands, fs, hz), heard = sineThrough (m, hz);
            std::printf ("    %6.0f Hz: curve %+6.1f dB, heard %+6.1f dB\n", hz, drawn, heard);
            CHECK (std::abs (drawn - heard) < 0.6 || (drawn < -40 && heard < -40));
        }
        CHECK (eqResponseDb (m.bands, fs, 60.0) < -40.0);    // 48 dB/oct: an octave below 120 Hz is gone
        CHECK (eqResponseDb (m.bands, fs, 1000.0) < -25.0);  // the notch takes one ringing note out
    });

    test ("multiband: flat when it isn't working, holds only the band that gets loud", [&]
    {
        ModuleSettings m; m.type = ModuleType::Multiband;
        for (auto& c : m.mb) { c.thresholdDb = 0.0f; c.ratio = 1.0f; }
        for (double hz : { 80.0, 200.0, 1000.0, 3000.0, 8000.0 })
        {
            const double g = sineThrough (m, hz);
            std::printf ("    split, not compressing, %5.0f Hz: %+.2f dB\n", hz, g);
            CHECK (std::abs (g) < 0.3);
        }
        m.mb[0] = { -30.0f, 4.0f, 2.0f, 5.0f, 80.0f, 0.0f };   // only the low band compresses
        const double low = sineThrough (m, 70.0, 0.5), high = sineThrough (m, 6000.0, 0.5);
        std::printf ("    low band loud: %+.1f dB, highs untouched: %+.1f dB\n", low, high);
        CHECK (low < -6.0);
        CHECK (std::abs (high) < 0.5);
    });

    test ("de-esser 'listen' plays only the s sounds", [&]
    {
        ModuleSettings m; m.type = ModuleType::DeEsser; m.listen = true;
        const double s = sineThrough (m, 8000.0), body = sineThrough (m, 300.0);
        std::printf ("    listen: 8 kHz %+.1f dB, 300 Hz %+.1f dB\n", s, body);
        CHECK (s > -3.0);
        CHECK (body < -30.0);
    });

    test ("spectrum: finds where a part lives, and where two parts fight", []
    {
        std::vector<float> bass ((size_t) fs * 4), kick ((size_t) fs * 4), voice ((size_t) fs * 4);
        for (size_t i = 0; i < bass.size(); ++i)
        {
            const double t = (double) i / fs;
            bass[i] = 0.4f * (float) std::sin (2 * 3.14159265 * 80 * t);
            kick[i] = 0.4f * (float) std::sin (2 * 3.14159265 * 85 * t) + 0.1f * (float) std::sin (2 * 3.14159265 * 3500 * t);
            voice[i] = 0.3f * (float) std::sin (2 * 3.14159265 * 330 * t) + 0.15f * (float) std::sin (2 * 3.14159265 * 2500 * t);
        }
        const auto sb = averageSpectrum (bass.data(), (int) bass.size(), fs), sk = averageSpectrum (kick.data(), (int) kick.size(), fs), sv = averageSpectrum (voice.data(), (int) voice.size(), fs);
        int peak = 0; for (int k = 1; k < Spectrum::bands; ++k) if (sb.db[(size_t) k] > sb.db[(size_t) peak]) peak = k;
        std::printf ("    bass peak at %.0f Hz (%.1f dB)\n", Spectrum::freqOf (peak), sb.db[(size_t) peak]);
        CHECK (Spectrum::freqOf (peak) > 70 && Spectrum::freqOf (peak) < 92);
        CHECK (std::abs (sb.db[(size_t) peak] - 20 * std::log10 (0.4)) < 3.0);
        const auto c = findClashes (sb, sk);
        CHECK (! c.empty() && c[0].hz > 60 && c[0].hz < 110);   // bass and kick fight around 80 Hz
        std::printf ("    bass vs kick: %d clash(es), first at %.0f Hz\n", (int) c.size(), c.empty() ? 0.0 : c[0].hz);
        CHECK (findClashes (sb, sv).empty());                    // bass and voice don't
    });

    test ("groups: every kind of track lands in its own group bus", []
    {
        CHECK (groupOf (SourceType::Vocal) == Group::Vocals);
        CHECK (groupOf (SourceType::BackingVocal) == Group::BackingVocals);
        CHECK (groupOf (SourceType::AcousticGuitarMic) == Group::Guitars);
        CHECK (groupOf (SourceType::ElectricGuitarDI) == Group::Guitars);
        CHECK (groupOf (SourceType::Bass) == Group::Bass);
        CHECK (groupOf (SourceType::Drums) == Group::Drums);
        CHECK (groupOf (SourceType::Keys) == Group::Keys);
        CHECK (groupOf (SourceType::Horns) == Group::Horns);
        CHECK (groupOf (SourceType::Generic) == Group::Other);
        CHECK (organisedRoomSend (SourceType::Bass) == 0.0f);      // the low end stays dry
        CHECK (organisedRoomSend (SourceType::BackingVocal) > organisedRoomSend (SourceType::Vocal));
    });

    test ("group bus: fader, mute and glue", []
    {
        GroupBus bus;
        bus.prepare (fs);
        std::vector<float> l (4800, 0.5f), r (4800, 0.5f);
        GroupSettings g; g.faderDb = -6.0f;
        bus.set (g);
        bus.process (l.data(), r.data(), (int) l.size());
        CHECK (std::abs (l[100] - 0.5f * std::pow (10.0f, -6.0f / 20.0f)) < 1.0e-4f);   // no glue: exactly the fader
        std::fill (l.begin(), l.end(), 0.5f); std::fill (r.begin(), r.end(), 0.5f);
        g.faderDb = 0; g.mute = true; bus.set (g);
        bus.process (l.data(), r.data(), (int) l.size());
        CHECK (l[100] == 0.0f && r[4000] == 0.0f);
        // glue: a loud section is held down a little (and made up), never squashed
        GroupBus glue; glue.prepare (fs);
        GroupSettings gg; gg.glue = 1.0f; glue.set (gg);
        std::vector<float> a ((size_t) fs), b2;
        for (size_t i = 0; i < a.size(); ++i) a[i] = 0.9f * (float) std::sin (2.0 * 3.14159265 * 200.0 * (double) i / fs);
        b2 = a;
        glue.process (a.data(), b2.data(), (int) a.size());
        std::printf ("    glue 100%%: %.1f dB of hold on a loud section\n", glue.getGainReductionDb());
        CHECK (glue.getGainReductionDb() > 3.0f && glue.getGainReductionDb() < 11.0f);
    });

    test ("shared room: tracks send into ONE reverb, silent when off", []
    {
        SharedRoom room;
        room.prepare (fs, 1024);
        RoomSettings rs; rs.on = true; room.set (rs);
        ChannelSettings cs; cs.hpfOn = false; cs.compOn = false; cs.roomSend = 0.5f;
        ChannelStrip strip; strip.prepare (fs, 1024); strip.setSettings (cs);
        strip.setRoomBus (room.sendBuffer());
        double tail = 0;
        std::vector<float> in (1024, 0.0f), L (1024), R (1024);
        for (int blk = 0; blk < 60; ++blk)
        {
            std::fill (in.begin(), in.end(), 0.0f);
            if (blk == 0) in[10] = 1.0f;                       // one click
            std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            room.clearSend (1024);
            strip.process (in.data(), L.data(), R.data(), 1024);
            room.process (L.data(), R.data(), 1024);
            if (blk > 4) for (int i = 0; i < 1024; ++i) tail += (double) L[(size_t) i] * L[(size_t) i];
        }
        CHECK (tail > 1.0e-6);                                   // the room rings after the click
        rs.on = false; room.set (rs); room.reset();
        std::fill (L.begin(), L.end(), 0.0f);
        room.clearSend (1024);
        room.sendBuffer()[5] = 1.0f;
        room.process (L.data(), R.data(), 1024);
        double off = 0; for (float v : L) off += std::abs (v);
        CHECK (off == 0.0);
    });

    test ("dynamic EQ dips only when its band gets loud", []
    {
        DynamicEq d;
        d.prepare (fs);
        d.configure (1300.0f, 1.3f, -30.0f, 6.0f);
        auto run = [&] (float amp)
        {
            std::vector<float> l ((size_t) fs), r;
            for (size_t i = 0; i < l.size(); ++i) l[i] = amp * (float) std::sin (2.0 * 3.14159265 * 1300.0 * (double) i / fs);
            r = l;
            d.reset();
            d.processStereo (l.data(), r.data(), (int) l.size());
            double ei = 0, eo = 0;
            for (size_t i = l.size() / 2; i < l.size(); ++i) { const double x = amp * std::sin (2.0 * 3.14159265 * 1300.0 * (double) i / fs); ei += x * x; eo += (double) l[i] * l[i]; }
            return 10.0 * std::log10 (eo / ei);
        };
        const double quiet = run (0.005f), loud = run (0.5f);
        std::printf ("    quiet note %.1f dB, loud note %.1f dB\n", quiet, loud);
        CHECK (std::abs (quiet) < 0.5);
        CHECK (loud < -4.0 && loud > -6.5);
    });

    test ("tone fit lands a dark and a bright take on the same finished sound", []
    {
        // a "voice": harmonics of 220 Hz, one take dull (top rolled off), one bright
        auto take = [&] (double tilt)
        {
            std::vector<float> x ((size_t) (fs * 12.0));
            for (size_t i = 0; i < x.size(); ++i)
            {
                const double t = (double) i / fs;
                const double env = std::fmod (t, 2.0) < 1.6 ? 1.0 : 0.0;
                double v = 0;
                for (int h = 1; h < 40; ++h) v += std::pow ((double) h, tilt) * std::sin (2.0 * 3.14159265 * 220.0 * h * t + h);
                x[i] = (float) (0.02 * env * v);
            }
            return x;
        };
        double spread = 0;
        float pres[2] = { 0, 0 }, raw[2] = { 0, 0 };
        int k = 0;
        for (double tilt : { -1.8, -0.9 })
        {
            auto x = take (tilt);
            ChannelSettings s;
            for (auto& p : presetLibrary()) if (p.name == "VIP Vocal - Natural Depth") s = p.settings;
            CHECK (! s.inserts.empty());
            const auto before = measureTone (x.data(), (int) x.size(), fs);
            const auto note = fitToneToRecording (s, x, fs, SourceType::Vocal);
            // render and measure
            ChannelStrip st; st.prepare (fs, 512); s.reverbSend = 0; st.setSettings (s);
            std::vector<float> L (512), R (512), out (x.size());
            for (size_t i = 0; i < x.size(); i += 512)
            {
                const int m = (int) std::min<size_t> (512, x.size() - i);
                std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
                st.process (x.data() + i, L.data(), R.data(), m);
                for (int j = 0; j < m; ++j) out[i + (size_t) j] = 0.5f * (L[(size_t) j] + R[(size_t) j]);
            }
            const auto after = measureTone (out.data(), (int) out.size(), fs);
            std::printf ("    tilt %.1f: presence %.1f -> %.1f dB (%s)\n", tilt, before.presence, after.presence, note.c_str());
            raw[k] = before.presence;
            pres[k++] = after.presence;
            spread = std::abs (pres[0] - pres[1]);
            CHECK (after.valid);
        }
        // voices never get more than +3 dB of top, so a very dull take can't fully catch up - but the gap halves
        CHECK (spread < 0.6 * std::abs (raw[0] - raw[1]));
    });

    test ("built-in instruments play, stay clean and stop when released", []
    {
        for (auto p : allInstrumentPatches)
        {
            InstrumentSynth syn;
            syn.prepare (fs);
            syn.setPatch (p);
            const bool drums = p == InstrumentPatch::DrumKit;
            const std::vector<int> notes = drums ? std::vector<int> { Drum::Kick, Drum::Snare, Drum::ClosedHat, Drum::Crash }
                                                 : std::vector<int> { 48, 60, 64, 67 };
            for (int nt : notes) syn.noteOn (nt, 0.8f);
            const int n = (int) (fs * 1.0);
            std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
            syn.render (l.data(), r.data(), n);
            float pk = 0; bool finite = true; double e = 0;
            for (int i = 0; i < n; ++i) { pk = std::max ({ pk, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) }); finite &= std::isfinite (l[(size_t) i]) && std::isfinite (r[(size_t) i]); e += (double) l[(size_t) i] * l[(size_t) i]; }
            for (int nt : notes) syn.noteOff (nt);
            std::vector<float> tl ((size_t) (fs * 4.0), 0.0f), tr ((size_t) (fs * 4.0), 0.0f);
            syn.render (tl.data(), tr.data(), (int) tl.size());
            float tail = 0; for (size_t i = tl.size() - 4800; i < tl.size(); ++i) tail = std::max (tail, std::abs (tl[i]));
            std::printf ("    %-15s peak %.2f  rms %.3f  after release %.5f\n", toString (p), pk, std::sqrt (e / n), tail);
            CHECK (finite);
            CHECK (pk > 0.05f && pk < 1.2f);
            CHECK (tail < 0.002f);
        }
    });

    test ("instrument detection names what's plugged in", []
    {
        auto play = [] (InstrumentPatch p)
        {
            InstrumentSynth s; s.prepare (fs); s.setPatch (p);
            std::vector<float> l ((size_t) (fs * 8), 0.0f), r ((size_t) (fs * 8), 0.0f);
            for (int k = 0; k < 16; ++k)
            {
                const int start = k * (int) (fs / 2);
                if (p == InstrumentPatch::DrumKit) { s.noteOn (k % 2 ? Drum::Snare : Drum::Kick, 0.9f); s.noteOn (Drum::ClosedHat, 0.6f); }
                else if (p == InstrumentPatch::FingerBass) s.noteOn (36 + (k % 4) * 2, 0.8f);
                else for (int nn : { 48, 52, 55, 60 }) s.noteOn (nn + (k % 2) * 5, 0.7f);
                s.render (l.data() + start, r.data() + start, (int) (fs / 2));
                for (int nn = 24; nn < 100; ++nn) s.noteOff (nn);
            }
            return guessInstrument (l.data(), (int) l.size(), fs);
        };
        CHECK (play (InstrumentPatch::DrumKit).source == SourceType::Drums);
        CHECK (play (InstrumentPatch::FingerBass).source == SourceType::Bass);
        CHECK (play (InstrumentPatch::GrandPiano).source == SourceType::Keys);
        // a sung melody: one pitch at a time, held, with vibrato
        std::vector<float> v ((size_t) (fs * 6));
        double ph = 0;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const double t = (double) i / fs;
            const double f = 220.0 * std::pow (2.0, (double) ((int) (t / 0.75) % 5) * 2.0 / 12.0) * (1.0 + 0.01 * std::sin (2 * 3.14159 * 5.5 * t));
            ph += 2 * 3.14159 * f / fs;
            v[i] = (float) (0.3 * (std::sin (ph) + 0.5 * std::sin (2 * ph) + 0.25 * std::sin (3 * ph)) * (std::fmod (t, 3.0) < 2.7 ? 1.0 : 0.0));
        }
        const auto voice = guessInstrument (v.data(), (int) v.size(), fs);
        std::printf ("    voice: %s - %s\n", toString (voice.source), voice.why.c_str());
        CHECK (voice.source == SourceType::Vocal);
        std::vector<float> silence ((size_t) fs * 3, 0.0f);
        CHECK (! guessInstrument (silence.data(), (int) silence.size(), fs).active);
    });

    test ("gentle pitch correction pulls a flat held note in, leaves a slide alone", []
    {
        auto sing = [&] (std::function<double (double)> midiAt, double secs)
        {
            std::vector<float> x ((size_t) (fs * secs));
            double ph = 0;
            for (size_t i = 0; i < x.size(); ++i)
            {
                const double t = (double) i / fs, f = 440.0 * std::pow (2.0, (midiAt (t) - 69.0) / 12.0);
                ph += 2 * 3.14159265 * f / fs;
                x[i] = (float) (0.25 * (std::sin (ph) + 0.5 * std::sin (2 * ph) + 0.3 * std::sin (3 * ph)));
            }
            return x;
        };
        auto measure = [&] (const std::vector<float>& x, double from, double to)
        {
            const auto p = trackPitch (x.data(), (int) x.size(), fs, 80.0f, 900.0f);
            std::vector<float> m;
            for (auto& f : p) if (f.timeSec > from && f.timeSec < to && f.hz > 0) m.push_back (69.0f + 12.0f * std::log2 (f.hz / 440.0f));
            std::sort (m.begin(), m.end());
            return m.empty() ? 0.0f : m[m.size() / 2];
        };
        auto run = [&] (std::vector<float> x, float amount)
        {
            PitchCorrector pc; pc.prepare (fs); pc.setParams (-1, 0, 0.5f, amount);
            auto r = x;
            for (size_t i = 0; i < x.size(); i += 512) { const int m = (int) std::min<size_t> (512, x.size() - i); pc.processStereo (x.data() + i, r.data() + i, m); }
            return x;
        };
        // a G#4 held 35 cents flat
        const auto flat = sing ([] (double) { return 68.0 - 0.35; }, 3.0);
        const float before = measure (flat, 1.0, 2.8), after = measure (run (flat, 0.9), 1.0, 2.8);
        std::printf ("    held note: %+.0f cents -> %+.0f cents\n", (before - 68.0f) * 100.0f, (after - 68.0f) * 100.0f);
        CHECK (std::abs (after - 68.0f) * 100.0f < 15.0f);
        // a quick run downwards (soul run) keeps its shape
        const auto slide = sing ([] (double t) { return 72.0 - 7.0 * std::min (1.0, t / 0.8); }, 1.2);
        const auto out = run (slide, 0.9);
        const float a1 = measure (slide, 0.2, 0.6), a2 = measure (out, 0.2, 0.6);
        std::printf ("    run: middle of the run %.2f -> %.2f\n", a1, a2);
        CHECK (std::abs (a1 - a2) < 0.25f);
    });

    test ("modern effects stay clean (phaser, flanger, widener, drive, gate, limiter, tuning)", []
    {
        for (auto type : { ModuleType::Phaser, ModuleType::Flanger, ModuleType::Widener, ModuleType::Drive, ModuleType::Gate, ModuleType::Limiter, ModuleType::PitchCorrect })
        {
            ModuleSettings m; m.type = type; m.rateHz = 0.4f; m.depthMs = 2.0f; m.baseDelayMs = 2.0f; m.feedback = 0.5f; m.drive = 0.5f; m.freqHz = 7000.0f;
            m.width = 1.8f; m.ceilingDb = -1.0f; m.mix = 0.8f;
            FxChain chain;
            chain.set ({ m }, fs, 512);
            std::vector<float> l ((size_t) fs * 2), r;
            for (size_t i = 0; i < l.size(); ++i) l[i] = 0.5f * (float) std::sin (2 * 3.14159265 * 220.0 * (double) i / fs) * (i % 24000 < 18000 ? 1.0f : 0.0f);
            r = l;
            for (size_t i = 0; i < l.size(); i += 512) chain.process (l.data() + i, r.data() + i, (int) std::min<size_t> (512, l.size() - i), 90.0);
            float pk = 0; bool finite = true;
            for (size_t i = 0; i < l.size(); ++i) { pk = std::max ({ pk, std::abs (l[i]), std::abs (r[i]) }); finite &= std::isfinite (l[i]) && std::isfinite (r[i]); }
            std::printf ("    %-18s peak %.2f\n", toString (type), pk);
            CHECK (finite);
            CHECK (pk > 0.05f && pk < 1.6f);
            if (type == ModuleType::Limiter) CHECK (pk < 0.93f);
        }
    });

    test ("repair never 'fills' a real quiet moment: a guitar note stopped by hand, the next 20 ms later (it cracked)", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        std::vector<float> x ((size_t) (fs * 6), 0.0f);
        for (auto& v : x) v = 0.0003f * uni (rng);   // the room: about -70 dBFS
        // fingerpicked notes, each one damped abruptly; 20 ms of near-quiet before the next
        for (double t = 0.3; t < 5.5; t += 0.42)
        {
            const int a = (int) (t * fs), len = (int) (fs * 0.4);
            for (int i = 0; i < len && a + i < (int) x.size(); ++i)
                x[(size_t) (a + i)] += 0.25f * (float) std::exp (-i / (fs * 0.3)) * (float) std::sin (2 * M_PI * 196.0 * i / fs);
        }
        const auto orig = x;
        const auto rep = repairTrack (x, fs, 0.0f);   // strength 0: no noise reduction, only the repairs
        float worst = 0;
        for (size_t i = 1; i < x.size(); ++i) worst = std::max (worst, std::abs ((x[i] - x[i - 1]) - (orig[i] - orig[i - 1])));
        std::printf ("    gaps 'fixed' %d, biggest new step %.4f\n", rep.gapsFixed, worst);
        CHECK (rep.gapsFixed == 0);
        CHECK (worst < 0.01f);
    });

    test ("Claude's recipe: mic + pickup line-up, song leveler, mic rest threshold", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (3);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        const int n = (int) (fs * 30);
        // a guitar on the pickup, the same guitar 5.7 ms later on the mic (with room and a different tone)
        std::vector<float> pk ((size_t) n), mic ((size_t) n);
        float lp = 0;
        for (int i = 0; i < n; ++i) { lp += 0.2f * (uni (rng) - lp); pk[(size_t) i] = 0.3f * lp * (float) (0.6 + 0.4 * std::sin (i / fs * 7.0)); }
        for (int i = 0; i < n; ++i) mic[(size_t) i] = (i >= 275 ? 0.7f * pk[(size_t) (i - 275)] : 0.0f) + 0.01f * uni (rng);
        const int lag = micPickupLag (mic, pk, fs);
        std::printf ("    mic later by %d samples (%.2f ms)\n", lag, lag * 1000.0 / fs);
        CHECK (std::abs (lag - 275) <= 2);
        // a song with a quiet verse (10 s) and a loud chorus: the leveler lifts the verse, lowers the chorus
        std::vector<float> song ((size_t) n);
        for (int i = 0; i < n; ++i) song[(size_t) i] = (i < (int) (fs * 15) ? 0.05f : 0.3f) * uni (rng);
        const auto curve = songLevelerCurve (song, fs);
        float verse = 0, chorus = 0;
        for (auto& [t, g] : curve) { if (t > 3 && t < 10) verse = std::max (verse, g); if (t > 20 && t < 27) chorus = std::min (chorus, g); }
        std::printf ("    leveler: verse %+.1f dB, chorus %+.1f dB\n", verse, chorus);
        CHECK (verse > 2.0f && chorus < 0.0f && verse <= 6.0f);
        // the vocal mic: guitar bleed all the time, singing half the time - the threshold sits between them
        std::vector<float> voc ((size_t) n);
        for (int i = 0; i < n; ++i) voc[(size_t) i] = 0.3f * pk[(size_t) i] * 0.15f + (((i / (int) fs) % 2) == 0 ? 0.2f * (float) std::sin (2 * M_PI * 220.0 * i / fs) : 0.0f);
        const float thr = micRestThresholdDb (voc, pk, fs);
        std::printf ("    mic rest opens above %.1f dB\n", thr);
        CHECK (thr > -55.0f && thr < -25.0f);   // between the bleed (about -60) and the singing (-17)
    });

    test ("tempo finder: the tempo you play at, and how steady it is", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (11);
        std::normal_distribution<double> jitter (0.0, 0.008);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        auto strums = [&] (double bpm, double jitterScale, double seconds)
        {
            std::vector<float> x ((size_t) (fs * seconds), 0.0f);
            for (double tt = 0.5; tt < seconds - 1; tt += 60.0 / bpm)
            {
                const int a = (int) ((tt + jitter (rng) * jitterScale) * fs);
                for (int i = 0; i < (int) (fs * 0.4) && a + i < (int) x.size(); ++i)
                    if (a + i >= 0) x[(size_t) (a + i)] += 0.3f * (float) std::exp (-i / (fs * 0.12)) * uni (rng);
            }
            for (auto& v : x) v += 0.001f * uni (rng);
            return x;
        };
        const auto steady = strums (82.0, 1.0, 30.0);
        const auto r = analyseTempo (steady.data(), (int) steady.size(), fs);
        std::printf ("    steady player: %.1f bpm, misses %.0f ms, feel %d\n", r.bpm, r.typicalMissMs, (int) r.feel);
        CHECK (std::abs (r.bpm - 82.0) < 1.5);
        CHECK (r.feel == TempoReport::Feel::Steady);
        const auto loose = strums (82.0, 9.0, 30.0);   // +-70 ms
        const auto r2 = analyseTempo (loose.data(), (int) loose.size(), fs);
        std::printf ("    loose player: %.1f bpm, misses %.0f ms, feel %d\n", r2.bpm, r2.typicalMissMs, (int) r2.feel);
        CHECK (r2.feel != TempoReport::Feel::Steady);
    });

    test ("the song starts at the first note, not at a knock before it; ends after the last ring, not at the noises after", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        std::vector<float> x ((size_t) (fs * 26), 0.0f);
        for (auto& v : x) v = 0.0005f * uni (rng);   // the room
        auto knock = [&] (double t) { for (int i = 0; i < (int) (fs * 0.08); ++i) x[(size_t) (t * fs) + (size_t) i] += 0.2f * (float) std::exp (-i / (fs * 0.01)) * uni (rng); };
        knock (0.6); knock (1.4);            // the chair, the strap
        for (double t = 3.0; t < 19.5; t += 0.7)   // the song: strums from 3 s to 19.5 s, the last one rings out
            for (int i = 0; i < (int) (fs * (t > 18.8 ? 3.0 : 0.7)); ++i)
                x[(size_t) (t * fs) + (size_t) i] += 0.25f * (float) std::exp (-i / (fs * (t > 18.8 ? 0.5 : 0.3))) * (float) std::sin (2 * M_PI * 196.0 * i / fs);
        knock (23.5); knock (24.8);          // putting the guitar down
        const auto b = musicBounds (x, fs);
        std::printf ("    music from %.2f s to %.2f s\n", b.first, b.second);
        CHECK (std::abs (b.first - 3.0) < 0.15);
        CHECK (b.second > 19.5 && b.second < 23.0);
    });

    test ("a dropout on EVERY input at once is filled; a note stopped on one instrument is not", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (9);
        std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
        const int n = (int) (fs * 4);
        std::vector<float> mic ((size_t) n), pk ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            mic[(size_t) i] = 0.12f * (float) std::sin (2 * M_PI * 220.0 * i / fs) + 0.0005f * uni (rng);
            pk[(size_t) i]  = 0.20f * (float) std::sin (2 * M_PI * 110.0 * i / fs) + 0.0005f * uni (rng);
        }
        // the computer drops 9 ms on both (not exact zeros: decoded audio leaves a whisper)
        for (int i = (int) (fs * 1.5); i < (int) (fs * 1.509); ++i) { mic[(size_t) i] = 0.0002f * uni (rng); pk[(size_t) i] = 0.0002f * uni (rng); }
        // the guitarist stops the strings for 12 ms: the pickup goes quiet, the mic still hears the room and the voice
        for (int i = (int) (fs * 2.5); i < (int) (fs * 2.512); ++i) pk[(size_t) i] = 0.0002f * uni (rng);
        const auto pkBefore = pk;
        const auto shared = sharedDropouts ({ findDropoutCandidates (mic, fs), findDropoutCandidates (pk, fs) }, fs);
        std::printf ("    candidates: mic %zu, pickup %zu, shared %zu\n", findDropoutCandidates (mic, fs).size(), findDropoutCandidates (pk, fs).size(), shared.size());
        CHECK (shared.size() == 1);
        repairTrack (mic, fs, 0.0f, &shared);
        repairTrack (pk, fs, 0.0f, &shared);
        auto level = [&] (const std::vector<float>& x, double a, double b) { double e = 0; for (int i = (int) (a * fs); i < (int) (b * fs); ++i) e += (double) x[(size_t) i] * x[(size_t) i]; return 10 * std::log10 (e / ((b - a) * fs) + 1e-12); };
        std::printf ("    dropout now: mic %.0f dB, pickup %.0f dB; the stopped note: %.0f dB (as played)\n", level (mic, 1.502, 1.507), level (pk, 1.502, 1.507), level (pk, 2.502, 2.51));
        CHECK (level (mic, 1.502, 1.507) > -30.0);
        CHECK (level (pk, 1.502, 1.507) > -30.0);
        CHECK (level (pk, 2.502, 2.51) < -60.0);   // the music stays as you played it
    });

    test ("repair removes hiss, a click and a dropout but keeps the music", []
    {
        // a phrase: tone bursts with pauses, steady hiss underneath
        std::mt19937 rng (7);
        std::normal_distribution<float> nd (0.0f, 0.01f);
        const int n = (int) (fs * 6.0);
        std::vector<float> clean ((size_t) n, 0.0f), x ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / fs;
            const bool on = std::fmod (t, 1.5) < 1.0;
            clean[(size_t) i] = on ? 0.3f * (float) std::sin (2.0 * 3.14159265 * 220.0 * t) : 0.0f;
            x[(size_t) i] = clean[(size_t) i] + nd (rng);
        }
        x[(size_t) (fs * 0.5)] += 0.9f;                                                  // a click
        for (int i = (int) (fs * 3.2); i < (int) (fs * 3.2) + (int) (fs * 0.01); ++i) x[(size_t) i] = 0.0f;   // a 10 ms dropout
        auto noiseIn = [&] (const std::vector<float>& v) { double e = 0; int c = 0; for (int i = (int) (fs * 1.1); i < (int) (fs * 1.4); ++i) { e += (double) v[(size_t) i] * v[(size_t) i]; ++c; } return 10.0 * std::log10 (e / c + 1e-20); };
        const double before = noiseIn (x);
        const auto rep = repairTrack (x, fs, 0.5f);
        const double after = noiseIn (x);
        std::printf ("    clicks %d, gaps %d, noise -%.1f dB (measured %.1f -> %.1f dB)\n", rep.clicksFixed, rep.gapsFixed, rep.noiseReducedDb, before, after);
        CHECK (rep.clicksFixed >= 1);
        {
            // the computer dropping 8 ms buffers: holes of exact zeros in the middle of a tone
            std::vector<float> y ((size_t) fs * 2);
            for (size_t i = 0; i < y.size(); ++i) y[i] = 0.3f * (float) std::sin (2.0 * 3.14159265 * 220.0 * (double) i / fs);
            const auto truth = y;
            for (int h = 0; h < 10; ++h) for (int k = 0; k < 384; ++k) y[(size_t) (fs * 0.1 * (h + 1)) + (size_t) k] = 0.0f;
            const auto holes = repairTrack (y, fs, 0.5f);
            float minAbsRms = 1.0f;
            for (int h = 0; h < 10; ++h)
            {
                double e = 0; for (int k = 0; k < 384; ++k) { const float v = y[(size_t) (fs * 0.1 * (h + 1)) + (size_t) k]; e += (double) v * v; }
                minAbsRms = std::min (minAbsRms, (float) std::sqrt (e / 384));
            }
            std::printf ("    digital holes: %d of 10 filled, quietest filled hole rms %.2f (tone 0.21)\n", holes.holesFixed, minAbsRms);
            CHECK (holes.holesFixed == 10);
            CHECK (minAbsRms > 0.1f);
            // the note is continued at its own pitch: the rebuilt piece is close to what was lost (not a smear)
            double err = 0, ref = 0;
            for (int h = 0; h < 10; ++h) for (int k = 0; k < 384; ++k)
            { const size_t j = (size_t) (fs * 0.1 * (h + 1)) + (size_t) k; err += (double) (y[j] - truth[j]) * (y[j] - truth[j]); ref += (double) truth[j] * truth[j]; }
            std::printf ("    rebuilt holes are %.1f dB away from the lost audio\n", 10.0 * std::log10 (err / ref + 1e-20));
            CHECK (10.0 * std::log10 (err / ref + 1e-20) < -20.0);
            // the tiny 6-sample gaps some drivers leave (heard as ticks) are caught too
            auto z = truth;
            for (int h = 0; h < 5; ++h) for (int k = 0; k < 6; ++k) z[(size_t) (fs * 0.3 * (h + 1)) + (size_t) k] = 0.0f;
            CHECK (repairTrack (z, fs, 0.5f).holesFixed == 5);
        }
        {
            // clipping: a voice-like tone sung too hot, flat-topped at full scale - the peaks are rebuilt close to the truth
            std::vector<float> truth ((size_t) fs), clip;
            for (size_t i = 0; i < truth.size(); ++i)
                truth[i] = (float) (1.15 * std::sin (2 * M_PI * 220 * (double) i / fs) + 0.25 * std::sin (2 * M_PI * 660 * (double) i / fs));
            clip = truth; for (auto& v : clip) v = std::clamp (v, -1.0f, 1.0f);
            auto fixedClip = clip;
            const auto rc = repairTrack (fixedClip, fs, 0.0f);
            double eBefore = 0, eAfter = 0;
            for (size_t i = 0; i < truth.size(); ++i) { eBefore += std::pow (clip[i] - truth[i], 2); eAfter += std::pow (fixedClip[i] - truth[i], 2); }
            std::printf ("    clipping: %d peaks rebuilt, error %.1f dB smaller\n", rc.clipsFixed, 10.0 * std::log10 (eBefore / (eAfter + 1e-20)));
            CHECK (rc.clipsFixed > 100);
            CHECK (10.0 * std::log10 (eBefore / (eAfter + 1e-20)) > 6.0);
            // a track that never clipped is left alone
            std::vector<float> quiet (truth); for (auto& v : quiet) v *= 0.5f;
            CHECK (repairTrack (quiet, fs, 0.0f).clipsFixed == 0);
        }
        CHECK (rep.gapsFixed + rep.holesFixed >= 1);   // a run of zeros is now caught as a digital hole
        CHECK (after < before - 6.0);
        // the music itself stays (level within 1.5 dB in the middle of a tone)
        double ec = 0, ex = 0;
        for (int i = (int) (fs * 0.2); i < (int) (fs * 0.4); ++i) { ec += (double) clean[(size_t) i] * clean[(size_t) i]; ex += (double) x[(size_t) i] * x[(size_t) i]; }
        CHECK (std::abs (10.0 * std::log10 (ex / ec)) < 1.5);
        // the dropout is filled
        double eg = 0; for (int i = (int) (fs * 3.2); i < (int) (fs * 3.2) + (int) (fs * 0.01); ++i) eg += (double) x[(size_t) i] * x[(size_t) i];
        CHECK (10.0 * std::log10 (eg / (fs * 0.01) + 1e-20) > -20.0);
    });

    test ("biquad low-pass attenuates above cutoff", []
    {
        Biquad lp; lp.setCoeffs (BiquadCoeffs::lowPass (fs, 1000, 0.707));
        auto hi = sine (10000, 0.5, 0.5f);   lp.process (hi.data(), (int) hi.size());
        Biquad lp2; lp2.setCoeffs (BiquadCoeffs::lowPass (fs, 1000, 0.707));
        auto lo = sine (100, 0.5, 0.5f);     lp2.process (lo.data(), (int) lo.size());
        CHECK (rmsDb (hi, 4800) < rmsDb (lo, 4800) - 35.0f);
    });

    test ("signature unplugged preset: insert chain, cuts the box tone, stays clean", []
    {
        const Preset* sig = nullptr;
        for (auto* p : presetsFor (SourceType::OneMicCombined)) if (p->name == "Signature Unplugged Soul") sig = p;
        CHECK (sig != nullptr);
        if (sig == nullptr) return;
        CHECK (sig->settings.inserts.size() >= 5);
        auto run = [&] (double hz)
        {
            ChannelStrip st; st.prepare (fs, 512);
            auto s = sig->settings; s.reverbSend = 0; s.delaySend = 0; s.exciter = 0; s.doubler = 0;
            s.inserts.erase (std::remove_if (s.inserts.begin(), s.inserts.end(), [] (const ModuleSettings& m) { return m.type == ModuleType::Compressor || m.type == ModuleType::Saturation; }), s.inserts.end());
            st.setSettings (s);
            auto in = sine (hz, 1.0, 0.05f);
            std::vector<float> l (in.size(), 0.0f), r (in.size(), 0.0f);
            for (size_t i = 0; i < in.size(); i += 512)
                st.process (in.data() + i, l.data() + i, r.data() + i, (int) std::min<size_t> (512, in.size() - i));
            for (float v : l) if (! std::isfinite (v)) return -999.0f;
            return rmsDb (l, 4800) - rmsDb (in, 4800);
        };
        const float box = run (315), clarity = run (5200);
        CHECK (box < -3.0f);
        CHECK (clarity > box + 5.0f);
    });

    test ("every preset renders clean, natural family has depth without shimmer", []
    {
        auto v = singNotes ({ 57, 60, 64, 62, 60 }, 0.5, 0.15, 0.25f);
        int natural = 0;
        for (const auto& p : presetLibrary())
        {
            ChannelStrip st; st.prepare (fs, 512); st.setSettings (p.settings);
            std::vector<float> l (v.size(), 0.0f), r (v.size(), 0.0f);
            for (size_t i = 0; i < v.size(); i += 512)
                st.process (v.data() + i, l.data() + i, r.data() + i, (int) std::min<size_t> (512, v.size() - i));
            bool fin = true; float pk = 0;
            for (size_t i = 0; i < l.size(); ++i) { fin &= std::isfinite (l[i]) && std::isfinite (r[i]); pk = std::max (pk, std::abs (l[i])); }
            CHECK (fin);
            CHECK (pk > 0.01f && pk < 4.0f);
            for (const char* n : { "Natural Depth", "Velvet Hall", "Soul Warmth", "Silk & Air", "Studio Lead Deep", "Signature Soul Deep", "Signature Unplugged Deep", "Warm Room Natural" })
                if (p.name == n)
                {
                    ++natural;
                    CHECK (p.settings.doubler == 0.0f && p.settings.exciter <= 0.05f);
                    CHECK (p.settings.reverbSend >= 0.28f && p.settings.reverb.preDelayMs >= 45.0f);
                }
        }
        CHECK (natural == 8);
    });

    test ("centre extraction keeps the voice, drops panned instruments", []
    {
        auto voice = singNotes ({ 60, 64, 67, 65 }, 0.5, 0.1, 0.3f);
        const size_t n = voice.size();
        std::vector<float> gtrL (n), gtrR (n, 0.0f);
        for (size_t i = 0; i < n; ++i) gtrL[i] = 0.3f * (float) std::sin (2 * kPi * 196.0 * i / fs) + 0.2f * (float) std::sin (2 * kPi * 523.0 * i / fs);
        std::vector<float> l (n), r (n);
        for (size_t i = 0; i < n; ++i) { l[i] = voice[i] + gtrL[i]; r[i] = voice[i] + gtrR[i]; }
        const auto c = extractCentre (l.data(), r.data(), (int) n, fs);
        auto corr = [&] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double ab = 0, aa = 0, bb = 0;
            for (size_t i = n / 10; i < n * 9 / 10; ++i) { ab += (double) a[i] * b[i]; aa += (double) a[i] * a[i]; bb += (double) b[i] * b[i]; }
            return ab / std::sqrt (aa * bb + 1e-20);
        };
        const double cv = corr (c, voice), cg = corr (c, gtrL);
        std::printf ("    correlation with voice %.2f, with guitar %.2f\n", cv, cg);
        CHECK (cv > 0.8);
        CHECK (std::abs (cg) < 0.3);
    });

    test ("song polish: original is untouched, presets and AI suggestion build a chain", []
    {
        SongPolish orig;
        CHECK (orig.isOriginal() && buildSongChain (orig).empty());
        CHECK (songPolishPresets().size() >= 6 && songPolishPresets()[0].settings.isOriginal());
        for (auto& p : songPolishPresets())
        {
            const auto chain = buildSongChain (p.settings);
            CHECK (p.settings.isOriginal() == chain.empty());
            FxChain fx; fx.set (chain, fs, 512);
            auto l = singNotes ({ 57, 60, 64 }, 0.4, 0.1, 0.3f); auto r = l;
            for (size_t i = 0; i < l.size(); i += 512) fx.process (l.data() + i, r.data() + i, (int) std::min<size_t> (512, l.size() - i), 100.0);
            bool fin = true; float pk = 0;
            for (size_t i = 0; i < l.size(); ++i) { fin &= std::isfinite (l[i]) && std::isfinite (r[i]); pk = std::max (pk, std::abs (l[i])); }
            CHECK (fin && pk > 0.01f && pk < 2.0f);
        }
        // a dull, dry recording gets brightness and space
        auto dull = singNotes ({ 57, 60, 64, 62, 60, 57 }, 0.4, 0.2, 0.3f);
        Biquad lp; lp.setCoeffs (BiquadCoeffs::lowPass (fs, 2500, 0.7)); lp.process (dull.data(), (int) dull.size());
        std::vector<std::string> why;
        const auto s = suggestSongPolish (dull.data(), dull.data(), (int) dull.size(), fs, why);
        CHECK (s.brightness > 0.1f);
        CHECK (s.reverb > 0.1f);
        CHECK (! why.empty());
    });

    test ("Vocals + Guitar puts the vocal on the input you chose", []
    {
        const auto a = SessionSetup::defaultsFor (RecordingMode::SplitRig);
        CHECK (a.tracks[0].inputChannel == 0 && a.tracks[1].inputChannel == 1);
        CHECK (! a.bleedCancel);
        const auto b = SessionSetup::defaultsFor (RecordingMode::SplitRig, SourceType::AcousticGuitarDI, 1);
        CHECK (b.tracks[0].source == SourceType::Vocal && b.tracks[0].inputChannel == 1 && b.tracks[1].inputChannel == 0);
        CHECK (SessionSetup::defaultsFor (RecordingMode::VocalOnly, SourceType::AcousticGuitarDI, 1).tracks[0].inputChannel == 1);
    });

    test ("a preset shown as an effects chain sounds the same; ten 'Your sound' presets exist", []
    {
        auto v = singNotes ({ 57, 60, 64, 62, 60 }, 0.5, 0.15, 0.3f);
        int mineCount = 0;
        for (const auto& p : presetLibrary())
        {
            if (p.family == "Your sound") ++mineCount;
            auto run = [&] (const ChannelSettings& s)
            {
                ChannelStrip st; st.prepare (fs, 512);
                st.setSettings (s);
                std::vector<float> l (v.size(), 0.0f), r (v.size(), 0.0f);
                for (size_t i = 0; i < v.size(); i += 512) st.process (v.data() + i, l.data() + i, r.data() + i, (int) std::min<size_t> (512, v.size() - i));
                return l;
            };
            const auto a1 = run (p.settings), b1 = run (toRack (p.settings));
            double e = 0, d = 0;
            for (size_t i = 0; i < a1.size(); ++i) { e += (double) a1[i] * a1[i]; d += (double) (a1[i] - b1[i]) * (a1[i] - b1[i]); }
            const double diffDb = 10.0 * std::log10 (d / (e + 1e-20) + 1e-20);
            if (diffDb > -30.0) std::printf ("    %s differs by %.1f dB\n", p.name.c_str(), diffDb);
            CHECK (diffDb < -30.0);
        }
        CHECK (mineCount >= 10);
    });

    test ("compressor static curve", []
    {
        CompressorParams p { -20.0f, 4.0f, 0.0f, 1.0f, 100.0f, 0.0f };
        CHECK_NEAR (Compressor::reductionFor (-8.0f, p), 9.0, 0.01);
        CHECK_NEAR (Compressor::reductionFor (-30.0f, p), 0.0, 0.01);
    });

    test ("limiter never exceeds the ceiling", []
    {
        Limiter lim; lim.prepare (fs, 2, 5.0f); lim.setCeilingDb (-1.0f);
        std::mt19937 rng (1); std::uniform_real_distribution<float> d (-3.0f, 3.0f);
        std::vector<float> l (96000), r (96000);
        for (size_t i = 0; i < l.size(); ++i) { l[i] = d (rng); r[i] = d (rng) * 0.5f; }
        lim.process (l.data(), r.data(), (int) l.size());
        float pk = 0; for (size_t i = 0; i < l.size(); ++i) pk = std::max ({ pk, std::abs (l[i]), std::abs (r[i]) });
        CHECK (pk <= dbToGain (-1.0f) + 1e-6f);
    });

    test ("BS.1770 loudness of a -20 dBFS 1 kHz sine is -23 LUFS", []
    {
        auto s = sine (997, 5.0, dbToGain (-20.0f));
        const float* ch[1] = { s.data() };
        const auto r = measureLoudness (ch, 1, (int) s.size(), fs);
        CHECK_NEAR (r.integratedLufs, -23.01, 0.2);
        CHECK_NEAR (r.samplePeakDb, -20.0, 0.05);
    });

    test ("true-peak estimate sees inter-sample peaks", []
    {
        auto s = sine (997, 1.0, 0.5f);
        std::vector<float> q ((size_t) fs);   // fs/4 sine sampled at 45 degrees: samples at 0.707, true peak 1.0
        for (size_t i = 0; i < q.size(); ++i) q[i] = (float) std::sin (2.0 * kPi * 0.25 * (double) i + kPi / 4.0);
        const float* a[1] = { s.data() };
        const float* b[1] = { q.data() };
        CHECK_NEAR (measureLoudness (a, 1, (int) s.size(), fs).truePeakDb, -6.02, 0.1);
        CHECK_NEAR (measureLoudness (b, 1, (int) q.size(), fs).truePeakDb, 0.0, 0.3);
    });

    test ("YIN tracks a 220 Hz tone", []
    {
        auto s = singNotes ({ 57 }, 1.0, 0.0, 0.3f);
        const auto frames = trackPitch (s.data(), (int) s.size(), fs);
        int voiced = 0; double sum = 0;
        for (auto& f : frames) if (f.hz > 0 && f.timeSec > 0.1 && f.timeSec < 0.8) { ++voiced; sum += f.hz; }
        CHECK (voiced > 50);
        CHECK_NEAR (sum / std::max (1, voiced), 220.0, 1.0);
    });

    test ("analysis: in-tune clean take is a keeper", []
    {
        auto s = singNotes ({ 60, 62, 64, 65, 67, 65, 64, 62, 60, 64 }, 0.6, 0.25, 0.25f);
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::Vocal);
        CHECK (! hasIssue (r, IssueType::Clipping));
        CHECK (! hasIssue (r, IssueType::PitchFlat));
        CHECK (! hasIssue (r, IssueType::PitchSharp));
        CHECK (r.verdict != Verdict::Redo);
        CHECK (r.pitchAccuracyCents < 10.0f);
    });

    test ("analysis: flat note is found at the right time", []
    {
        auto s = singNotes ({ 60, 62, 64, 65, 67, 65, 64, 62, 60, 64 }, 0.6, 0.25, 0.25f, { 0, 0, 0, 0, 0, 0, -45, 0, 0, 0 });
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::Vocal);
        bool found = false;
        for (auto& i : r.issues)
            if (i.type == IssueType::PitchFlat && i.severity != Severity::Info && i.startSec > 5.0 && i.startSec < 6.0) found = true;
        CHECK (found);
        CHECK (r.verdict == Verdict::PunchIn);
        CHECK (! r.retakeRanges.empty());
    });

    test ("analysis: clipping means record again", []
    {
        auto s = singNotes ({ 60, 62, 64, 65, 67, 65 }, 0.6, 0.2, 2.5f);
        for (auto& v : s) v = std::clamp (v, -1.0f, 1.0f);
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::Vocal);
        CHECK (hasIssue (r, IssueType::Clipping));
        CHECK (r.verdict == Verdict::Redo);
    });

    test ("analysis: quiet take gets gain advice", []
    {
        auto s = singNotes ({ 60, 62, 64, 65 }, 0.6, 0.2, dbToGain (-40.0f));
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::Vocal);
        CHECK (hasIssue (r, IssueType::TooQuiet));
        const auto sug = suggestChain (r, defaultSettingsFor (SourceType::Vocal));
        CHECK (sug.settings.inputGainDb > 6.0f);
    });

    test ("analysis: rushing guitar detected against the click", []
    {
        // strums every 8th note at 100 bpm, the second half 45 ms early
        const double bpm = 100, eighth = 60.0 / bpm / 2.0;
        std::vector<float> s ((size_t) (16 * eighth * 8 * fs), 0.0f);
        std::mt19937 rng (3); std::normal_distribution<float> nd (0.0f, 0.3f);
        for (int k = 0; k < 16 * 8; ++k)
        {
            double t = k * eighth + (k >= 64 ? -0.045 : 0.0);
            if (t < 0) continue;
            const size_t st = (size_t) (t * fs);
            for (size_t i = 0; i < (size_t) (0.12 * fs) && st + i < s.size(); ++i)
                s[st + i] += nd (rng) * (float) std::exp (-(double) i / (0.02 * fs));
        }
        AnalysisOptions o; o.bpm = bpm;
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::AcousticGuitarMic, o);
        bool rushLate = false, rushEarly = false;
        for (auto& i : r.issues)
            if (i.type == IssueType::Rushing) { if (i.startSec > 18.0) rushLate = true; else rushEarly = true; }
        CHECK (rushLate);
        CHECK (! rushEarly);
    });

    test ("every preset processes cleanly", []
    {
        auto in = singNotes ({ 60, 64, 67 }, 0.5, 0.1, 0.5f);
        for (const auto& p : presetLibrary())
        {
            ChannelStrip strip; strip.prepare (fs, 512); strip.setSettings (p.settings);
            std::vector<float> l (in.size(), 0.0f), r (in.size(), 0.0f);
            for (size_t pos = 0; pos < in.size(); pos += 512)
            {
                const int n = (int) std::min<size_t> (512, in.size() - pos);
                strip.process (in.data() + pos, l.data() + pos, r.data() + pos, n);
            }
            bool finite = true; float pk = 0;
            for (size_t i = 0; i < l.size(); ++i) { finite &= std::isfinite (l[i]) && std::isfinite (r[i]); pk = std::max (pk, std::abs (l[i])); }
            if (! finite || pk < 1e-4f || pk > 8.0f) std::printf ("    preset '%s' peak %.3f finite %d\n", p.name.c_str(), pk, (int) finite);
            CHECK (finite);
            CHECK (pk > 1e-4f && pk < 8.0f);
        }
    });

    test ("bleed canceller removes guitar from the vocal mic", []
    {
        std::mt19937 rng (5); std::normal_distribution<float> nd (0.0f, 0.2f);
        const int n = (int) (6 * fs);
        std::vector<float> ref ((size_t) n), mic ((size_t) n);
        for (auto& v : ref) v = nd (rng);
        // acoustic path: 2 ms delay, some filtering and a reflection
        Biquad room; room.setCoeffs (BiquadCoeffs::lowPass (fs, 4000, 0.7));
        for (int i = 0; i < n; ++i)
        {
            const float d1 = i >= 96 ? ref[(size_t) i - 96] : 0.0f;
            const float d2 = i >= 250 ? ref[(size_t) i - 250] : 0.0f;
            mic[(size_t) i] = room.process (0.3f * d1 + 0.12f * d2);
        }
        const auto before = mic;
        BleedCanceller bc; bc.prepare (fs);
        for (int pos = 0; pos < n; pos += 256) bc.process (mic.data() + pos, ref.data() + pos, std::min (256, n - pos));
        const size_t tail = (size_t) (4 * fs);
        const float reduction = rmsDb (before, tail) - rmsDb (mic, tail);
        std::printf ("    bleed reduced by %.1f dB\n", reduction);
        CHECK (reduction > 15.0f);
    });

    test ("mastering hits the Spotify target under the ceiling", []
    {
        // a quiet "mix": chords + noise bursts
        const int n = (int) (20 * fs);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        std::mt19937 rng (9); std::normal_distribution<float> nd (0.0f, 1.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = i / fs;
            const double env = 0.6 + 0.4 * std::sin (2 * kPi * 0.5 * t);
            const double beat = std::exp (-std::fmod (t, 0.5) * 20.0);
            const double tone = 0.05 * (std::sin (2 * kPi * 110 * t) + std::sin (2 * kPi * 220 * 1.26 * t) + std::sin (2 * kPi * 330 * t));
            l[(size_t) i] = (float) (env * tone + 0.08 * beat * nd (rng));
            r[(size_t) i] = (float) (env * tone * 0.9 + 0.08 * beat * nd (rng));
        }
        MasterSettings ms; ms.target = MasterTarget::Spotify;
        const auto res = masterOffline (l, r, fs, ms);
        std::printf ("    %.1f LUFS -> %.1f LUFS, true peak %.2f dBTP, %d passes\n", res.lufsBefore, res.lufsAfter, res.truePeakAfter, res.passes);
        CHECK_NEAR (res.lufsAfter, -14.0, 0.5);
        float pk = 0; for (int i = 0; i < n; ++i) pk = std::max ({ pk, std::abs (l[(size_t) i]), std::abs (r[(size_t) i]) });
        CHECK (pk <= dbToGain (-1.0f) + 1e-5f);
        CHECK (res.truePeakAfter <= -0.95f);
    });

    test ("AI chain tunes the de-esser to measured sibilance", []
    {
        auto s = singNotes ({ 60, 62, 64, 65, 67, 65 }, 0.6, 0.2, 0.25f);
        // add "s" bursts centred near 7.5 kHz
        std::mt19937 rng (11); std::normal_distribution<float> nd (0.0f, 1.0f);
        Biquad bp; bp.setCoeffs (BiquadCoeffs::bandPass (fs, 7500, 2.0));
        for (int k = 0; k < 6; ++k)
        {
            const size_t st = (size_t) ((k * 0.8 + 0.45) * fs);
            for (size_t i = 0; i < (size_t) (0.12 * fs) && st + i < s.size(); ++i)
                s[st + i] += 0.6f * bp.process (nd (rng));
        }
        const auto r = analyzeTake (s.data(), (int) s.size(), fs, SourceType::Vocal);
        const auto sug = suggestChain (r, defaultSettingsFor (SourceType::Vocal));
        std::printf ("    sibilance %.0f Hz amount %.2f\n", r.sibilanceHz, r.sibilanceAmount);
        CHECK (sug.settings.deEssOn);
        CHECK_NEAR (sug.settings.deEss.frequencyHz, 7500.0, 1100.0);
    });

    test ("every source + style has a preset, modes have tracks", []
    {
        for (int src = 0; src <= (int) SourceType::Generic; ++src)
            for (int st = 0; st <= (int) SoundStyle::LoFi; ++st)
                CHECK (presetForStyle ((SourceType) src, (SoundStyle) st) != nullptr);
        for (int m = 0; m <= (int) RecordingMode::GuitarOnly; ++m)
            CHECK (! SessionSetup::defaultsFor ((RecordingMode) m).tracks.empty());
        CHECK (presetForStyle (SourceType::Vocal, SoundStyle::Rock)->name == "Rock Grit");
    });

    test ("every insert module processes cleanly", []
    {
        for (int t = 0; t <= (int) ModuleType::Filter; ++t)
        {
            ModuleSettings m; m.type = (ModuleType) t; m.mix = 0.5f; m.delayBeats = 0.5f;
            m.bands[0] = { true, EqBand::LowCut, 120, 0, 0.7f };
            FxChain chain; chain.set ({ m }, fs, 512);
            auto in = sine (440, 1.0, 0.3f);
            std::vector<float> l (in), r (in);
            for (size_t p = 0; p + 512 <= l.size(); p += 512) chain.process (l.data() + p, r.data() + p, 512, 100.0);
            bool finite = true; float pk = 0;
            for (size_t i = 0; i < l.size(); ++i) { finite &= std::isfinite (l[i]) && std::isfinite (r[i]); pk = std::max (pk, std::abs (l[i])); }
            CHECK (finite);
            CHECK (pk > 0.01f && pk < 4.0f);
        }
        ModuleSettings eqm; eqm.type = ModuleType::EQ; eqm.bands[0] = { true, EqBand::LowCut, 1000, 0, 0.7f };
        FxChain c; c.set ({ eqm }, fs, 512);
        auto lo = sine (100, 0.5, 0.5f); auto lo2 = lo;
        for (size_t p = 0; p < lo.size(); p += 512) c.process (lo.data() + p, lo2.data() + p, (int) std::min<size_t> (512, lo.size() - p), 0);
        CHECK (rmsDb (lo, 4800) < -30.0f);
    });

    test ("Cubase track preset import", []
    {
        // build a StudioEQ + Compressor state block the way Cubase stores it
        auto block = [] (std::vector<std::pair<std::string, double>> params)
        {
            std::string hex = "00000000";
            char buf[3];
            for (size_t k = 0; k < params.size(); ++k)
            {
                unsigned char rec[140] = {};
                std::memcpy (rec, params[k].first.c_str(), params[k].first.size());
                const int idx = (int) k; std::memcpy (rec + 128, &idx, 4);
                std::memcpy (rec + 132, &params[k].second, 8);
                for (unsigned char b : rec) { std::snprintf (buf, sizeof (buf), "%02X", b); hex += buf; }
            }
            return hex;
        };
        std::string xml = "<?xml version=\"1.0\"?><trackpreset><member name=\"InsertFolder\">"
            "<string name=\"Plugin Name\" value=\"StudioEQ\" wide=\"true\"/><bin name=\"audioComponent\">"
            + block ({ { "on1l", 1 }, { "freqlfl", 90 }, { "gainlfl", 0 }, { "qlfl", 1 }, { "lftype", 3 }, { "on3l", 1 }, { "freqp2l", 4000 }, { "gainp2l", 4 }, { "qp2l", 1 } })
            + "</bin><string name=\"Plugin Name\" value=\"Compressor\" wide=\"true\"/><bin name=\"audioComponent\">"
            + block ({ { "threshold", -22 }, { "ratio", 4 }, { "attack", 5 }, { "release", 200 }, { "makeUp", 6 } })
            + "</bin><string name=\"Plugin Name\" value=\"SuperSecretPlugin\" wide=\"true\"/></member></trackpreset>";
        const auto c = importCubaseTrackPreset (xml, "Test Vocal");
        CHECK (c.error.empty());
        CHECK (c.modules.size() == 2);
        CHECK (c.skipped.size() == 1);
        if (c.modules.size() == 2)
        {
            CHECK (c.modules[0].type == ModuleType::EQ);
            CHECK (c.modules[0].bands[0].kind == EqBand::LowCut);
            CHECK_NEAR (c.modules[0].bands[0].freq, 90.0, 0.01);
            CHECK_NEAR (c.modules[0].bands[2].gainDb, 4.0, 0.01);
            CHECK (c.modules[1].type == ModuleType::Compressor);
            CHECK_NEAR (c.modules[1].comp.thresholdDb, -22.0, 0.01);
            CHECK_NEAR (c.modules[1].comp.ratio, 4.0, 0.01);
        }
        CHECK (! importCubaseTrackPreset ("hello", "x").error.empty());
    });

    test ("song analysis finds tempo, key and chords", []
    {
        // 100 bpm, C - G - Am - F, strummed triads + kick on every beat
        const double bpm = 100, beatSec = 60.0 / bpm;
        const int bars = 16;
        const int n = (int) (bars * 4 * beatSec * fs);
        std::vector<float> x ((size_t) n, 0.0f);
        const int prog[4][3] = { { 60, 64, 67 }, { 55, 59, 62 }, { 57, 60, 64 }, { 53, 57, 60 } };
        for (int b = 0; b < bars; ++b)
            for (int q = 0; q < 4; ++q)
            {
                const size_t st = (size_t) ((b * 4 + q) * beatSec * fs);
                for (size_t i = 0; i < (size_t) (beatSec * fs) && st + i < x.size(); ++i)
                {
                    const double t = (double) i / fs;
                    float v = 0;
                    for (int k = 0; k < 3; ++k) v += 0.1f * (float) std::sin (2 * kPi * 440.0 * std::pow (2.0, (prog[b % 4][k] - 69) / 12.0) * t);
                    v *= (float) std::exp (-t * 3.0);
                    v += (float) (0.5 * std::sin (2 * kPi * 60 * t) * std::exp (-t * 30.0));
                    x[st + i] += v;
                }
            }
        const float* tr[1] = { x.data() };
        const auto s = analyseSong ({ tr[0] }, n, fs);
        std::printf ("    %.1f bpm, %s, chords:", s.bpm, s.keyName().c_str());
        for (size_t i = 0; i < std::min<size_t> (8, s.chords.size()); ++i) std::printf (" %s", s.chords[i].name().c_str());
        std::printf ("\n");
        const double ratio = s.bpm / bpm;
        CHECK (std::abs (ratio - 1.0) < 0.03 || std::abs (ratio - 2.0) < 0.06 || std::abs (ratio - 0.5) < 0.02);
        CHECK ((s.keyRoot == 0 && ! s.keyMinor) || (s.keyRoot == 9 && s.keyMinor));   // C major or its relative A minor
        int correct = 0;
        const char* expect[4] = { "C", "G", "Am", "F" };
        for (size_t i = 0; i < s.chords.size() && i < 8; ++i) if (s.chords[i].name() == expect[i % 4]) ++correct;
        CHECK (correct >= 6);
    });

    // A generated live performance: strummed chords that drift in tempo, quiet intro, verses, louder repeated chorus, bridge.
    struct GenSong { std::vector<float> audio; std::vector<double> beats; std::vector<SectionType> barType; };
    auto makeSong = [] (double bpm, double driftPct, bool triplet, int keyShift, unsigned seed)
    {
        GenSong g;
        std::mt19937 rng (seed);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        const int verse[4][3] = { { 60, 64, 67 }, { 57, 60, 64 }, { 53, 57, 60 }, { 55, 59, 62 } };   // C Am F G
        const int chorus[4][3] = { { 53, 57, 60 }, { 55, 59, 62 }, { 60, 64, 67 }, { 52, 55, 59 } };  // F G C Em
        const int bridge[4][3] = { { 57, 60, 64 }, { 52, 55, 59 }, { 53, 57, 60 }, { 53, 57, 60 } };  // Am Em F F
        struct Part { SectionType t; int bars; float level; const int (*prog)[3]; };
        const std::vector<Part> form { { SectionType::Intro, 4, 0.35f, verse }, { SectionType::Verse, 8, 0.6f, verse }, { SectionType::Chorus, 8, 1.0f, chorus },
                                       { SectionType::Verse, 8, 0.6f, verse }, { SectionType::Chorus, 8, 1.0f, chorus }, { SectionType::Bridge, 4, 0.7f, bridge },
                                       { SectionType::Chorus, 8, 1.0f, chorus } };
        // beat times with a slow tempo drift, like a live player
        double t = 0.3;
        int totalBars = 0;
        for (auto& p : form) totalBars += p.bars;
        for (int b = 0; b <= totalBars * 4; ++b)
        {
            g.beats.push_back (t);
            const double local = bpm * (1.0 + driftPct / 100.0 * std::sin (2.0 * kPi * b / 48.0));
            t += 60.0 / local;
        }
        g.audio.assign ((size_t) ((t + 1.0) * fs), 0.0f);
        int bar = 0;
        for (auto& p : form)
            for (int k = 0; k < p.bars; ++k, ++bar)
            {
                g.barType.push_back (p.t);
                const auto& ch = p.prog[k % 4];
                for (int q = 0; q < 4; ++q)
                {
                    const double b0 = g.beats[(size_t) (bar * 4 + q)], b1 = g.beats[(size_t) (bar * 4 + q + 1)];
                    const int subs = triplet ? 3 : 2;
                    for (int sub = 0; sub < subs; ++sub)
                    {
                        const double st = b0 + (b1 - b0) * sub / subs;
                        const float acc = (sub == 0 ? 1.0f : 0.45f) * (q == 0 ? 1.15f : 1.0f) * p.level;
                        const size_t s0 = (size_t) (st * fs);
                        for (size_t i = 0; i < (size_t) (0.6 * fs) && s0 + i < g.audio.size(); ++i)
                        {
                            const double tt = (double) i / fs;
                            float v = 0;
                            for (int n = 0; n < 3; ++n)
                            {
                                const double hz = 440.0 * std::pow (2.0, (ch[n] + keyShift - 69) / 12.0);
                                const double strum = n * 0.012;
                                if (tt < strum) continue;
                                for (int h = 1; h <= 4; ++h) v += (float) (0.06 / h * std::sin (2.0 * kPi * hz * h * (tt - strum)));
                            }
                            v *= (float) std::exp (-tt * 6.0);
                            if (i < (size_t) (0.004 * fs)) v += 0.15f * u (rng) * acc;   // pick noise
                            g.audio[s0 + i] += v * acc;
                        }
                    }
                }
            }
        return g;
    };

    test ("song analysis follows live tempo, finds the beat, feel and chorus (any song)", [&]
    {
        struct Case { double bpm, drift; bool triplet; int key; };
        for (const Case c : { Case { 72, 3, false, 0 }, Case { 96, 2, false, 5 }, Case { 120, 2, false, -3 }, Case { 64, 3, true, 2 } })
        {
            const auto g = makeSong (c.bpm, c.drift, c.triplet, c.key, 7);
            const auto s = analyseSong ({ g.audio.data() }, (int) g.audio.size(), fs);
            // beats: every true beat has a tracked beat close to it
            int hit = 0;
            for (double tb : g.beats)
            {
                double best = 1e9;
                for (double b : s.beats) best = std::min (best, std::abs (b - tb));
                if (best < 0.06) ++hit;
            }
            const double ratio = s.bpm / c.bpm;
            int chorusRight = 0, bars = 0;
            for (int b = 0; b < (int) g.barType.size(); ++b)
            {
                const double mid = 0.5 * (g.beats[(size_t) b * 4] + g.beats[(size_t) b * 4 + 4]);
                const auto* sc = s.sectionAt (s.barAt (mid));
                const bool isChorus = sc != nullptr && sc->type == SectionType::Chorus;
                chorusRight += isChorus == (g.barType[(size_t) b] == SectionType::Chorus) ? 1 : 0;
                ++bars;
            }
            std::printf ("    %.0f bpm%s -> %.1f bpm, feel %s, beats %d/%zu, chorus bars right %d/%d, %zu sections\n", c.bpm, c.triplet ? " 12/8" : "",
                         s.bpm, s.tripletFeel ? "12/8" : "straight", hit, g.beats.size(), chorusRight, bars, s.sections.size());
            CHECK (std::abs (ratio - 1.0) < 0.06);
            CHECK (hit > (int) g.beats.size() * 85 / 100);
            CHECK (s.tripletFeel == c.triplet);
            CHECK (chorusRight > bars * 75 / 100);
        }
    });

    test ("PSOLA shifts pitch, keeps length", []
    {
        auto v = singNotes ({ 57 }, 1.5, 0.0, 0.3f);
        std::vector<float> semis (200, 4.0f);
        const auto y = shiftVoice (v.data(), (int) v.size(), fs, semis, 0.01);
        CHECK (y.size() == v.size());
        const auto frames = trackPitch (y.data(), (int) y.size(), fs);
        int voiced = 0; double sum = 0;
        for (auto& f : frames) if (f.hz > 0 && f.timeSec > 0.2 && f.timeSec < 1.2) { ++voiced; sum += f.hz; }
        const double expect = 220.0 * std::pow (2.0, 4.0 / 12.0);
        CHECK (voiced > 50);
        CHECK_NEAR (sum / std::max (1, voiced), expect, 6.0);
    });

    test ("backing vocal plan follows sections and style; stems render clean", []
    {
        auto v = singNotes ({ 60, 62, 64, 65, 67, 65, 64, 62, 60, 64, 67, 72 }, 0.6, 0.25, 0.3f);
        SongAnalysis s; s.bpm = 100; s.keyRoot = 0; s.keyMinor = false; s.durationSec = v.size() / fs;
        for (double t = 0; t < s.durationSec + 2.0; t += 0.6) s.beats.push_back (t);
        for (int b = 0; b < 4; ++b) { Chord c; c.root = b == 1 ? 7 : (b == 3 ? 5 : 0); s.chords.push_back (c); s.barEnergy.push_back (b >= 2 ? 1.0f : 0.3f); }
        s.sections = { { SectionType::Verse, 0, 2, 1 }, { SectionType::Chorus, 2, 2, 1 } };

        for (int style = 0; style <= (int) ProductionStyle::Modern; ++style)
        {
            const auto plan = suggestBackingVocals (s, (ProductionStyle) style);
            CHECK (plan.sections.size() == 2 && plan.reasons.size() == 2);
            CHECK (plan.sections[1].any());                         // every style sings on the chorus
            CHECK (plan.sections[1].harmonyHigh || plan.sections[1].harmonyLow);
        }
        // pop: nothing in verse 1, doubles + harmony on the chorus - and silence where the plan says so
        const auto plan = suggestBackingVocals (s, ProductionStyle::Pop);
        CHECK (! plan.sections[0].any());
        const auto bv = makeBackingVocals (v.data(), (int) v.size(), fs, s, plan);
        CHECK (bv.size() >= 3);
        const int chorusStart = (int) (s.barStart (2) * fs) + (int) (0.2 * fs), verseEnd = (int) (s.barStart (2) * fs) - (int) (0.2 * fs);
        for (auto& st : bv)
        {
            bool fin = true; double eVerse = 0, eChorus = 0;
            for (size_t i = 0; i < st.audio.size(); ++i)
            {
                fin &= std::isfinite (st.audio[i]);
                if ((int) i < verseEnd) eVerse += (double) st.audio[i] * st.audio[i];
                else if ((int) i > chorusStart) eChorus += (double) st.audio[i] * st.audio[i];
            }
            CHECK (fin);
            CHECK (eChorus > 0.5);
            CHECK (eVerse < eChorus * 0.01);
        }
        // harmony above stays above the lead, in a chord tone
        BackingVocalPlan all; all.sections = { SectionVocals { false, true, false, false, false }, SectionVocals { false, true, false, false, false } };
        const auto h = makeBackingVocals (v.data(), (int) v.size(), fs, s, all);
        const auto fl = trackPitch (v.data(), (int) v.size(), fs), fh = trackPitch (h[0].audio.data(), (int) h[0].audio.size(), fs);
        int above = 0, cnt = 0;
        for (size_t i = 0; i < std::min (fl.size(), fh.size()); ++i)
            if (fl[i].hz > 0 && fh[i].hz > 0 && fl[i].confidence > 0.8f && fh[i].confidence > 0.8f) { ++cnt; above += fh[i].hz > fl[i].hz * 1.12f ? 1 : 0; }
        CHECK (cnt > 50 && above > cnt * 8 / 10);

        // echoes answer after lines, not on top of them
        BackingVocalPlan ech; ech.sections = { SectionVocals { false, false, false, false, true }, SectionVocals { false, false, false, false, true } };
        auto lines = singNotes ({ 60, 64, 67, 65, 62, 60 }, 0.7, 0.6, 0.3f);   // sung lines with breaths between them
        const auto e = makeBackingVocals (lines.data(), (int) lines.size(), fs, s, ech);
        double ee = 0; for (float x : e[0].audio) ee += (double) x * x;
        CHECK (e.size() == 1 && e[0].name == "Echoes" && ee > 0.01);

        for (int style = 0; style <= (int) ProductionStyle::Modern; ++style)
        {
            ArrangeOptions ao; ao.style = (ProductionStyle) style;
            const auto stems = arrangeSong (s, fs, (int) v.size(), ao);
            CHECK (stems.size() == 4);
            CHECK (stems[0].name == instrumentNames ((ProductionStyle) style)[0]);
            for (auto& st : stems)
            {
                bool fin = true; float pk = 0;
                for (size_t i = 0; i < st.left.size(); ++i) { fin &= std::isfinite (st.left[i]) && std::isfinite (st.right[i]); pk = std::max (pk, std::abs (st.left[i])); }
                CHECK (fin);
                CHECK (pk > 0.001f && pk < 2.0f);
            }
        }
    });

    test ("AI band hits the live beat, not a fixed grid", [&]
    {
        const auto g = makeSong (84, 4, false, 0, 3);
        const auto s = analyseSong ({ g.audio.data() }, (int) g.audio.size(), fs);
        ArrangeOptions ao; ao.style = ProductionStyle::Pop; ao.bass = ao.keys = ao.pad = false; ao.energy = 1.0f;
        const auto stems = arrangeSong (s, fs, (int) g.audio.size(), ao);
        CHECK (stems.size() == 1);
        if (stems.empty()) return;
        // find drum onsets and compare with the true (drifting) beats
        const auto& d = stems[0].left;
        const int hop = (int) (0.005 * fs);
        std::vector<double> onsets;
        double prev = 0;
        for (size_t i = 0; i + (size_t) hop < d.size(); i += (size_t) hop)
        {
            double e = 0; for (int k = 0; k < hop; ++k) e += (double) d[i + (size_t) k] * d[i + (size_t) k];
            if (e > prev * 4.0 && e > 1e-3) onsets.push_back ((double) i / fs);
            prev = e;
        }
        int close = 0, cnt = 0;
        for (double o : onsets)
        {
            double best = 1e9;
            for (double tb : g.beats) best = std::min (best, std::abs (o - tb));
            for (size_t k = 0; k + 1 < g.beats.size(); ++k) best = std::min (best, std::abs (o - 0.5 * (g.beats[k] + g.beats[k + 1])));
            ++cnt; close += best < 0.04 ? 1 : 0;
        }
        std::printf ("    %d drum hits, %d on the live beat grid\n", cnt, close);
        CHECK (cnt > 50 && close > cnt * 85 / 100);
    });

    test ("AI ranks chains for a voice", []
    {
        auto v = singNotes ({ 60, 62, 64, 65, 67, 65, 64, 62, 60 }, 0.6, 0.2, 0.3f);
        const auto rep = analyzeTake (v.data(), (int) v.size(), fs, SourceType::Vocal);
        std::vector<ChainCandidate> cands;
        for (auto* p : presetsFor (SourceType::Vocal)) cands.push_back ({ p->name, p->settings, false });
        cands.push_back ({ "Telephone FX", ChannelSettings(), true });
        const auto ranked = rankChains (v.data(), (int) v.size(), fs, rep, cands);
        CHECK (ranked.size() == presetsFor (SourceType::Vocal).size());
        for (size_t i = 1; i < ranked.size(); ++i) CHECK (ranked[i - 1].score >= ranked[i].score);
        if (! ranked.empty()) std::printf ("    best: %s (%d) - %s\n", ranked[0].name.c_str(), ranked[0].score, ranked[0].why.c_str());
    });

    test ("guitar is taken out of the vocal mic, the voice stays", []
    {
        const int n = (int) (fs * 24);
        std::vector<float> gtr ((size_t) n, 0.0f), mic ((size_t) n, 0.0f);
        std::mt19937 rng (3); std::normal_distribution<float> nd (0.0f, 1.0f);
        // a strummed guitar: a decaying chord every 0.5 s, all the way through
        for (int s = 0; s < n; s += (int) (fs * 0.5))
            for (int i = 0; i < (int) (fs * 0.5) && s + i < n; ++i)
            {
                const double t = i / fs, env = std::exp (-t * 5.0);
                double v = 0; for (double f : { 110.0, 165.0, 220.0, 277.0, 330.0 }) v += std::sin (2.0 * 3.14159265 * f * (s + i) / fs);
                gtr[(size_t) (s + i)] = (float) (0.15 * env * v);
            }
        // the vocal mic hears the guitar quieter and duller (a small delay, a low-pass) - and the voice from 8 s to 16 s
        float lp = 0.0f;
        for (int i = 0; i < n; ++i) { const float in = i >= 48 ? gtr[(size_t) (i - 48)] : 0.0f; lp += 0.3f * (in - lp); mic[(size_t) i] = 0.4f * lp; }
        const auto voice = singNotes ({ 57, 60, 64, 62, 60, 59, 57, 60, 64, 62 }, 0.7, 0.1, 0.3f);
        const int v0 = (int) (fs * 8);
        for (size_t i = 0; i < voice.size() && v0 + (int) i < n; ++i) mic[(size_t) v0 + i] += voice[i];
        auto energy = [&] (const std::vector<float>& x, double a, double b) { double e = 0; for (int i = (int) (a * fs); i < (int) (b * fs); ++i) e += (double) x[(size_t) i] * x[(size_t) i]; return 10.0 * std::log10 (e + 1e-20); };
        const double gBefore = energy (mic, 1.0, 6.0), gAfter0 = energy (mic, 19.0, 23.0);
        const auto before = mic;
        const auto rep = removeGuitarBleed (mic, gtr, fs);
        const double gDown = gBefore - energy (mic, 1.0, 6.0), gDown2 = gAfter0 - energy (mic, 19.0, 23.0);
        // the voice: compare the sung part with the voice alone
        double ev = 0, ed = 0;
        for (size_t i = (size_t) (fs * 0.3); i + (size_t) (fs * 0.3) < voice.size(); ++i) { const double d = mic[(size_t) v0 + i] - voice[i]; ev += (double) voice[i] * voice[i]; ed += d * d; }
        double eb = 0; for (size_t i = (size_t) (fs * 0.3); i + (size_t) (fs * 0.3) < voice.size(); ++i) { const double d = before[(size_t) v0 + i] - voice[i]; eb += d * d; }
        std::printf ("    applied %d: guitar-only parts -%.1f / -%.1f dB (report %.1f dB); guitar left under the voice %.1f dB -> %.1f dB\n",
                     (int) rep.applied, gDown, gDown2, rep.betweenPhrasesDb, 10.0 * std::log10 (eb / ev), 10.0 * std::log10 (ed / ev));
        CHECK (rep.applied);
        CHECK (gDown > 10.0 && gDown2 > 10.0);
        CHECK (ed < eb);                 // under the voice there is less guitar than before
        std::printf ("    sung parts changed %.2f dB\n", rep.voiceChangeDb);
        CHECK (rep.voiceChangeDb > -3.0f);   // includes the guitar that was under the voice (-8.8 dB here)
    });

    test ("SpasiX Hall reverb: same level as before, smooth and dense, decay follows Size", []
    {
        auto irOf = [] (auto& rv, float size, float dark, double secs)
        {
            ReverbParams rp; rp.roomSize = size; rp.damping = dark; rp.preDelayMs = 0; rp.lowCutHz = 20; rp.highCutHz = 20000;
            rv.prepare (fs); rv.setParams (rp);
            const int n = (int) (fs * secs);
            std::vector<float> in ((size_t) n, 0.0f), l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
            in[0] = 1.0f;
            rv.process (in.data(), l.data(), r.data(), n);
            return std::make_pair (l, r);
        };
        auto energy = [] (const std::vector<float>& x, int a, int b) { double e = 0; for (int i = a; i < b && i < (int) x.size(); ++i) e += (double) x[(size_t) i] * x[(size_t) i]; return e; };
        // 1. level: a sung-like noise burst through both, wet energy within 3 dB
        {
            std::mt19937 rng (5); std::normal_distribution<float> nd (0.0f, 0.2f);
            const int n = (int) (fs * 3);
            std::vector<float> in ((size_t) n, 0.0f);
            for (int i = 0; i < (int) (fs * 1.0); ++i) in[(size_t) i] = nd (rng);
            auto run = [&] (auto& rv)
            {
                ReverbParams rp; rp.roomSize = 0.62f; rp.damping = 0.5f; rv.prepare (fs); rv.setParams (rp);
                std::vector<float> l ((size_t) n, 0.0f), r ((size_t) n, 0.0f);
                rv.process (in.data(), l.data(), r.data(), n);
                double e = 0; for (int i = 0; i < n; ++i) e += (double) l[(size_t) i] * l[(size_t) i] + (double) r[(size_t) i] * r[(size_t) i];
                return 10.0 * std::log10 (e + 1e-20);
            };
            ClassicReverb oldR; Reverb newR;
            const double a = run (oldR), b = run (newR);
            std::printf ("    wet level: classic %.1f dB, SpasiX Hall %.1f dB\n", a, b);
            CHECK (std::abs (a - b) < 3.0);
        }
        // 2. decay time follows Size (RT60 from the energy decay curve)
        auto rt60 = [&] (float size)
        {
            Reverb rv; auto [l, r] = irOf (rv, size, 0.3f, 8.0);
            const int n = (int) l.size();
            std::vector<double> edc ((size_t) n);
            double acc = 0; for (int i = n; i-- > 0;) { acc += (double) l[(size_t) i] * l[(size_t) i] + (double) r[(size_t) i] * r[(size_t) i]; edc[(size_t) i] = acc; }
            int t5 = 0, t25 = 0;
            for (int i = 0; i < n; ++i) { const double db = 10.0 * std::log10 (edc[(size_t) i] / edc[0] + 1e-30); if (! t5 && db < -5) t5 = i; if (! t25 && db < -25) { t25 = i; break; } }
            return t25 > t5 ? 3.0 * (t25 - t5) / fs : 0.0;
        };
        const double small = rt60 (0.3f), big = rt60 (0.8f);
        std::printf ("    decay: size 30%% -> %.2f s, size 80%% -> %.2f s\n", small, big);
        CHECK (small > 0.4 && small < 2.5);
        CHECK (big > small * 1.5);
        // 3. smooth: the echo density after 100 ms - the tail has no gaps (most 1 ms windows carry energy)
        {
            Reverb rv; auto [l, r] = irOf (rv, 0.7f, 0.3f, 1.0);
            int filled = 0, total = 0;
            const int w = (int) (fs * 0.001);
            for (int a = (int) (fs * 0.1); a + w < (int) (fs * 0.4); a += w)
            {
                ++total;
                if (energy (l, a, a + w) > 1e-10) ++filled;
            }
            std::printf ("    density: %d of %d 1-ms windows filled\n", filled, total);
            CHECK (filled >= total * 95 / 100);
        }
        // 4. stable: a long loud input never blows up
        {
            Reverb rv; ReverbParams rp; rp.roomSize = 1.0f; rp.damping = 0.0f; rv.prepare (fs); rv.setParams (rp);
            std::vector<float> in ((size_t) fs * 4, 0.9f), l (in.size(), 0.0f), r (in.size(), 0.0f);
            rv.process (in.data(), l.data(), r.data(), (int) in.size());
            float pk = 0; for (auto v : l) pk = std::max (pk, std::abs (v));
            std::printf ("    largest output at full size, DC in: %.2f\n", pk);
            CHECK (std::isfinite (pk) && pk < 20.0f);
        }
        // 5. long recordings: a tone burst after 6 minutes gets the same clean tail as at the start
        //    (a float of the sample counter lost precision after 2^24 samples = 5:49 and the tails turned metallic)
        {
            auto tailAfter = [&] (double startSec)
            {
                Reverb rv; ReverbParams rp; rp.roomSize = 0.8f; rp.damping = 0.5f; rp.movement = 0.0f; rv.prepare (fs); rv.setParams (rp);   // still tail: any difference is the bug
                const int blk = 4096; std::vector<float> in ((size_t) blk, 0.0f), l ((size_t) blk), r ((size_t) blk);
                const long start = (long) (startSec * fs);
                for (long p = 0; p < start; p += blk) rv.process (in.data(), l.data(), r.data(), (int) std::min<long> (blk, start - p));
                std::vector<float> burst ((size_t) (fs * 2), 0.0f), ol (burst.size()), orr (burst.size());
                for (size_t i = 0; i < (size_t) (fs * 0.2); ++i) burst[i] = 0.5f * (float) std::sin (2 * M_PI * 2500 * (double) i / fs);
                rv.process (burst.data(), ol.data(), orr.data(), (int) burst.size());
                return ol;
            };
            const auto early = tailAfter (1.0), late = tailAfter (370.0);
            double e = 0, d = 0;
            for (size_t i = 0; i < early.size(); ++i) { e += (double) early[i] * early[i]; d += std::pow ((double) early[i] - late[i], 2); }
            std::printf ("    tail after 6:10 differs from the tail at the start by %.1f dB\n", 10 * std::log10 (d / e + 1e-30));
            CHECK (10 * std::log10 (d / e + 1e-30) < -40.0);
        }
    });

    test ("ducked echo: stays down while you sing, opens in the gaps", []
    {
        const double fs = 48000.0;
        auto run = [&] (float duck, double from, double to)
        {
            ModuleSettings m; m.type = ModuleType::Delay; m.delayMs = 465; m.feedback = 0.25f; m.mix = 1.0f; m.pingPong = false; m.duckDb = duck;
            FxModule fx (m); fx.prepare (fs, 512);
            std::vector<float> l ((size_t) (fs * 3.5), 0.0f);
            for (size_t i = 0; i < (size_t) (fs * 2); ++i) l[i] = 0.22f * (float) std::sin (2 * M_PI * 300 * (double) i / fs);   // 2 s of singing, then a gap
            auto r = l;
            for (size_t p = 0; p < l.size(); p += 512) fx.process (l.data() + p, r.data() + p, (int) std::min<size_t> (512, l.size() - p), 0);
            double e = 0; for (size_t i = (size_t) (from * fs); i < (size_t) (to * fs); ++i) e += (double) l[i] * l[i];
            return 10 * std::log10 (e / ((to - from) * fs) + 1e-15);
        };
        const double singPlain = run (0, 1.0, 1.9), singDuck = run (12, 1.0, 1.9), gapPlain = run (0, 2.5, 3.0), gapDuck = run (12, 2.5, 3.0);
        std::printf ("    while singing: %.1f dB lower; in the gap: %.1f dB lower\n", singPlain - singDuck, gapPlain - gapDuck);
        CHECK (singPlain - singDuck > 10.0);
        CHECK (gapPlain - gapDuck < 3.0);
        CHECK_NEAR (run (0, 1.0, 1.9), singPlain, 0.01);   // off = exactly the old echo
    });

    test ("sync: a part recorded late is found to the millisecond (against other tracks or the click)", []
    {
        const double fs = 48000.0;
        std::mt19937 rng (7);
        std::uniform_real_distribution<double> uni (0.0, 1.0);
        const int n = (int) (fs * 20);
        const double bpm = 96.0, eighth = fs * 60.0 / bpm / 2.0;
        std::vector<double> hits;
        for (double t = fs * 0.5; t < n - fs; t += eighth) hits.push_back (t + (uni (rng) - 0.5) * fs * 0.008);   // played by a human: +-4 ms
        // the guitar that was already there: bright strums that ring
        std::vector<float> guitar ((size_t) n, 0.0f);
        for (double h : hits)
            for (int i = 0; i < (int) (fs * 0.25) && (int) h + i < n; ++i)
                guitar[(size_t) ((int) h + i)] += (float) (0.3 * std::exp (-i / (fs * 0.08)) * (std::sin (2 * M_PI * 196 * i / fs) + 0.5 * std::sin (2 * M_PI * 1250 * i / fs) + 0.3 * (uni (rng) - 0.5)));
        // the new part: a voice on most of the beats, softer attacks, a different sound - recorded 23.4 ms late
        auto makePart = [&] (double lateMs)
        {
            std::vector<float> v ((size_t) n, 0.0f);
            const int late = (int) (lateMs * fs / 1000.0);
            for (size_t k = 0; k < hits.size(); ++k)
            {
                if (uni (rng) < 0.35) continue;
                const int h = (int) hits[k] + late + (int) ((uni (rng) - 0.5) * fs * 0.006);
                for (int i = 0; i < (int) (fs * 0.18) && h + i < n; ++i)
                    if (h + i >= 0) v[(size_t) (h + i)] += (float) (0.25 * std::min (1.0, i / (fs * 0.004)) * std::exp (-i / (fs * 0.1)) * std::sin (2 * M_PI * 330 * i / fs));
            }
            for (auto& x : v) x += (float) (0.002 * (uni (rng) - 0.5));
            return v;
        };
        const auto part = makePart (23.4);
        const auto r = findLateness (part.data(), n, guitar.data(), n, fs);
        std::printf ("    against the guitar: %.1f ms late (confidence %.1f)\n", r.lagMs, r.confidence);
        CHECK (r.found);
        CHECK_NEAR (r.lagMs, 23.4, 1.5);
        // against the click: the first take of a song (the click was on), 37 ms late
        const auto part2 = makePart (37.0);
        const auto click = clickReference (n, fs, bpm * 2.0, (long long) (fs * 0.5));   // the 8th-note grid
        const auto r2 = findLateness (part2.data(), n, click.data(), n, fs);
        std::printf ("    against the click: %.1f ms late (confidence %.1f)\n", r2.lagMs, r2.confidence);
        CHECK (r2.found);
        CHECK_NEAR (r2.lagMs, 37.0, 2.0);
        // in time already: about 0
        const auto r3 = findLateness (guitar.data(), n, guitar.data(), n, fs);
        CHECK_NEAR (r3.lagMs, 0.0, 0.6);
        // nothing in common (random hits): no answer, nothing gets moved
        std::vector<float> other ((size_t) n, 0.0f);
        for (int k = 0; k < 60; ++k)
        {
            const int h = (int) (uni (rng) * (n - fs));
            for (int i = 0; i < (int) (fs * 0.1); ++i) other[(size_t) (h + i)] += (float) (0.3 * std::exp (-i / (fs * 0.05)) * std::sin (2 * M_PI * 440 * i / fs));
        }
        const auto r4 = findLateness (other.data(), n, guitar.data(), n, fs);
        std::printf ("    unrelated part: confidence %.1f (found: %s)\n", r4.confidence, r4.found ? "yes" : "no");
        CHECK (! r4.found);
        // moving it into place
        std::vector<float> x { 0, 0, 1, 2, 3 };
        shiftEarlier (x, 2);
        CHECK (x[0] == 1 && x[2] == 3 && x[4] == 0);
    });

    test ("delay test: the computer's real recording delay is measured from the bursts coming back in (mic or Loopback)", []
    {
        const double fs = 48000.0;
        const auto sent = delayTestSignal (fs);
        const int n = (int) sent.size();
        std::mt19937 rng (7);
        std::uniform_real_distribution<double> uni (-1.0, 1.0);
        for (double delayMs : { 12.0, 143.0, 377.0 })
        {
            // heard through headphones held to the mic: quieter, coloured, with room noise and the sound ringing on
            std::vector<float> heard ((size_t) n, 0.0f);
            const int d = (int) (delayMs * fs / 1000.0);
            float lp = 0;
            for (int i = 0; i < n; ++i)
            {
                const float x = i - d >= 0 ? sent[(size_t) (i - d)] : 0.0f;
                lp += 0.3f * (x - lp);
                heard[(size_t) i] = 0.05f * lp + (float) (0.002 * uni (rng));
            }
            const auto r = findRoundTrip (sent.data(), n, heard.data(), n, fs);
            std::printf ("    %.0f ms: measured %.1f ms (confidence %.1f)\n", delayMs, r.lagMs, r.confidence);
            CHECK (r.found);
            CHECK_NEAR (r.lagMs, delayMs, 2.0);
        }
        // an input that heard nothing: no answer
        std::vector<float> quiet ((size_t) n);
        for (auto& v : quiet) v = (float) (0.002 * uni (rng));
        CHECK (! findRoundTrip (sent.data(), n, quiet.data(), n, fs).found);
    });

    test ("long recordings: every effect sounds the same after 13 minutes as at the start (no counter / precision drift)", []
    {
        // the reverb once read wrong samples after 2^24 samples (5:49); this runs EVERY module type past 2^25 (11:39)
        // and compares the response to the same sound at the start and after 13 minutes
        const double fs = 48000.0;
        const long late = (long) (fs * 13.0 * 60.0);
        auto burst = [&]
        {
            std::vector<float> b ((size_t) (fs * 1.5), 0.0f);
            for (size_t i = 0; i < (size_t) (fs * 0.3); ++i)
                b[i] = 0.3f * (float) (std::sin (2 * M_PI * 440 * (double) i / fs) + 0.5 * std::sin (2 * M_PI * 3100 * (double) i / fs) + 0.3 * std::sin (2 * M_PI * 9000 * (double) i / fs));
            return b;
        };
        // energy in 6 bands of the output - modulated effects (chorus, phaser...) differ in phase, never in tone or level
        auto bands = [&] (const std::vector<float>& x)
        {
            const double edges[] = { 60, 250, 1000, 3000, 6000, 12000, 20000 };
            std::array<double, 6> e {};
            const int w = 4096;
            for (size_t p = 0; p + (size_t) w <= x.size(); p += (size_t) w)
            {
                std::vector<std::complex<double>> X ((size_t) w);
                for (int i = 0; i < w; ++i) X[(size_t) i] = x[p + (size_t) i] * (0.5 - 0.5 * std::cos (2 * M_PI * i / (w - 1)));
                // plain DFT on a few bins per band is enough here: sample 64 bins per band
                for (int b = 0; b < 6; ++b)
                    for (int k = 0; k < 12; ++k)
                    {
                        const double f = edges[b] * std::pow (edges[b + 1] / edges[b], (k + 0.5) / 12.0);
                        std::complex<double> acc = 0; const double wv = 2 * M_PI * f / fs;
                        for (int i = 0; i < w; i += 1) acc += X[(size_t) i] * std::complex<double> (std::cos (wv * i), -std::sin (wv * i));
                        e[(size_t) b] += std::norm (acc);
                    }
            }
            return e;
        };
        auto runModule = [&] (const ModuleSettings& m, long startAt)
        {
            FxModule fx (m); fx.prepare (fs, 4096);
            std::vector<float> zl (4096, 0.0f), zr (4096, 0.0f);
            for (long p = 0; p < startAt; p += 4096) { std::fill (zl.begin(), zl.end(), 0.0f); std::fill (zr.begin(), zr.end(), 0.0f); fx.process (zl.data(), zr.data(), (int) std::min<long> (4096, startAt - p), 100.0); }
            auto l = burst(); auto r = l;
            for (size_t p = 0; p < l.size(); p += 4096) fx.process (l.data() + p, r.data() + p, (int) std::min<size_t> (4096, l.size() - p), 100.0);
            for (size_t i = 0; i < l.size(); ++i) l[i] = 0.5f * (l[i] + r[i]);
            return l;
        };
        const ModuleType all[] = { ModuleType::EQ, ModuleType::Compressor, ModuleType::DeEsser, ModuleType::Reverb, ModuleType::Delay, ModuleType::Chorus,
                                   ModuleType::Saturation, ModuleType::Exciter, ModuleType::Doubler, ModuleType::Bitcrusher, ModuleType::Filter, ModuleType::DynamicEQ,
                                   ModuleType::PitchCorrect, ModuleType::Phaser, ModuleType::Flanger, ModuleType::Widener, ModuleType::Drive, ModuleType::Gate,
                                   ModuleType::Limiter, ModuleType::Multiband };
        for (auto t : all)
        {
            ModuleSettings m; m.type = t; m.mix = t == ModuleType::Reverb || t == ModuleType::Delay ? 0.5f : 1.0f;
            if (t == ModuleType::EQ) { m.bands[0] = { true, EqBand::Peak, 3000.0f, 6.0f, 1.0f, 1 }; }
            if (t == ModuleType::Delay) m.duckDb = 0.0f;
            m.rateHz = 1.0f;   // the wobble (chorus, phaser...) at exactly 1 Hz: at 1 s and at 13:00 it is at the same point of its cycle
            // the doubler wobbles at a fixed 0.35 Hz: start the early run on a whole number of its cycles too (20 cycles)
            const long early = t == ModuleType::Doubler ? (long) std::lround (fs * 20.0 / 0.35) : (long) fs;
            const auto a = runModule (m, early), b = runModule (m, late);
            const auto ea = bands (a), eb = bands (b);
            double worst = 0;
            double top = 0; for (auto v : ea) top = std::max (top, v);
            for (int k = 0; k < 6; ++k) if (ea[(size_t) k] > top * 1e-3) worst = std::max (worst, std::abs (10.0 * std::log10 ((eb[(size_t) k] + 1e-12) / ea[(size_t) k])));
            double e = 0, d = 0; for (size_t i = 0; i < a.size(); ++i) { e += (double) a[i] * a[i]; d += std::pow ((double) a[i] - b[i], 2); }
            const double same = 10.0 * std::log10 (d / (e + 1e-30) + 1e-30);
            std::printf ("    %-17s after 13 min: tone differs by %.2f dB at most, waveform %s\n", toString (t), worst,
                         same < -60.0 ? "identical" : "moves (modulated) - tone checked");
            CHECK (worst < 1.0);
        }
        // whole channels with your presets (reverb movement still, so the waveform must match exactly)
        for (const char* name : { "VIP Vocal - Studio Mic Soul Depth", "VIP Guitar - Pickup Natural Depth" })
        {
            ChannelSettings cs; for (auto& p : presetLibrary()) if (p.name == std::string (name)) cs = toRack (p.settings);
            for (auto& m : cs.inserts) { if (m.type == ModuleType::Reverb) m.reverb.movement = 0.0f; if (m.type == ModuleType::Doubler) m.mix = 0.0f; }
            auto runStrip = [&] (long startAt)
            {
                ChannelStrip st; st.prepare (fs, 4096); st.setSettings (cs);
                std::vector<float> z (4096, 0.0f), ol (4096), orr (4096);
                for (long p = 0; p < startAt; p += 4096) st.process (z.data(), ol.data(), orr.data(), (int) std::min<long> (4096, startAt - p));
                auto in = burst(); std::vector<float> L (in.size()), R (in.size());
                for (size_t p = 0; p < in.size(); p += 4096) st.process (in.data() + p, L.data() + p, R.data() + p, (int) std::min<size_t> (4096, in.size() - p));
                return L;
            };
            const auto a2 = runStrip ((long) fs), b2 = runStrip (late);
            double e = 0, d = 0; for (size_t i = 0; i < a2.size(); ++i) { e += (double) a2[i] * a2[i]; d += std::pow ((double) a2[i] - b2[i], 2); }
            std::printf ("    %s after 13 min: differs by %.1f dB\n", name, 10.0 * std::log10 (d / (e + 1e-30) + 1e-30));
            CHECK (10.0 * std::log10 (d / (e + 1e-30) + 1e-30) < -40.0);
        }
        // the whole master the same way
        {
            auto runMaster = [&] (long startAt)
            {
                MasteringChain mc; mc.prepare (fs, 4096); MasterSettings s; mc.setSettings (s);
                std::vector<float> zl (4096, 0.0f), zr (4096, 0.0f);
                for (long p = 0; p < startAt; p += 4096) { std::fill (zl.begin(), zl.end(), 0.0f); std::fill (zr.begin(), zr.end(), 0.0f); mc.process (zl.data(), zr.data(), (int) std::min<long> (4096, startAt - p)); }
                auto l = burst(); auto r = l;
                for (size_t p = 0; p < l.size(); p += 4096) mc.process (l.data() + p, r.data() + p, (int) std::min<size_t> (4096, l.size() - p));
                return l;
            };
            const auto a = runMaster ((long) fs), b = runMaster (late);
            double e = 0, d = 0; for (size_t i = 0; i < a.size(); ++i) { e += (double) a[i] * a[i]; d += std::pow ((double) a[i] - b[i], 2); }
            std::printf ("    master after 13 min: differs by %.1f dB\n", 10.0 * std::log10 (d / (e + 1e-30) + 1e-30));
            CHECK (10.0 * std::log10 (d / (e + 1e-30) + 1e-30) < -40.0);
        }
    });

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
