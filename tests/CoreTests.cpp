// Core engine tests - no framework needed, run with ctest or directly.

#include "spasix/Analysis.h"
#include "spasix/BleedCanceller.h"
#include "spasix/ChannelStrip.h"
#include "spasix/Loudness.h"
#include "spasix/Mastering.h"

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
    test ("biquad low-pass attenuates above cutoff", []
    {
        Biquad lp; lp.setCoeffs (BiquadCoeffs::lowPass (fs, 1000, 0.707));
        auto hi = sine (10000, 0.5, 0.5f);   lp.process (hi.data(), (int) hi.size());
        Biquad lp2; lp2.setCoeffs (BiquadCoeffs::lowPass (fs, 1000, 0.707));
        auto lo = sine (100, 0.5, 0.5f);     lp2.process (lo.data(), (int) lo.size());
        CHECK (rmsDb (hi, 4800) < rmsDb (lo, 4800) - 35.0f);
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

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
