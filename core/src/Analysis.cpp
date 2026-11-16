#include "spasix/Analysis.h"
#include "spasix/Loudness.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace spasix
{

namespace
{
    // ------------------------------------------------------------ helpers

    float percentile (std::vector<float> v, double q)
    {
        if (v.empty()) return -120.0f;
        std::sort (v.begin(), v.end());
        return v[(size_t) std::clamp ((long) std::lround (q * (double) (v.size() - 1)), 0L, (long) v.size() - 1)];
    }

    /** RMS level of consecutive frames, in dBFS. */
    std::vector<float> frameLevels (const float* x, int n, int frame, int hop)
    {
        std::vector<float> out;
        if (n < frame) { if (n > 0) frame = n; else return out; }
        for (int start = 0; start + frame <= n; start += hop)
        {
            double e = 0;
            for (int i = 0; i < frame; ++i) e += (double) x[start + i] * x[start + i];
            out.push_back (powerToDb (e / frame));
        }
        return out;
    }

    /** Band-limits a copy of the signal with 4th-order high- and low-pass edges (0 = no edge). */
    std::vector<float> bandFilter (const float* x, int n, double fs, double loHz, double hiHz)
    {
        std::vector<float> y (x, x + n);
        if (loHz > 0)
        {
            Biquad a, b;
            a.setCoeffs (BiquadCoeffs::highPass (fs, loHz, 0.5412)); b.setCoeffs (BiquadCoeffs::highPass (fs, loHz, 1.3066));
            for (auto& v : y) v = b.process (a.process (v));
        }
        if (hiHz > 0 && hiHz < fs * 0.49)
        {
            Biquad a, b;
            a.setCoeffs (BiquadCoeffs::lowPass (fs, hiHz, 0.5412)); b.setCoeffs (BiquadCoeffs::lowPass (fs, hiHz, 1.3066));
            for (auto& v : y) v = b.process (a.process (v));
        }
        return y;
    }

    std::string clock (double sec)
    {
        if (sec < 0) sec = 0;
        const int total = (int) sec;
        char buf[32];
        std::snprintf (buf, sizeof (buf), "%d:%02d", total / 60, total % 60);
        return buf;
    }

    std::string fmt (const char* f, double a)            { char b[256]; std::snprintf (b, sizeof (b), f, a); return b; }
    std::string fmt (const char* f, double a, double c)  { char b[256]; std::snprintf (b, sizeof (b), f, a, c); return b; }
    std::string fmt (const char* f, double a, double c, double d) { char b[256]; std::snprintf (b, sizeof (b), f, a, c, d); return b; }

    struct Event { double start, end; float strength; };

    std::vector<Event> mergeEvents (std::vector<Event> ev, double gapSec)
    {
        std::sort (ev.begin(), ev.end(), [] (const Event& a, const Event& b) { return a.start < b.start; });
        std::vector<Event> out;
        for (const auto& e : ev)
        {
            if (! out.empty() && e.start - out.back().end <= gapSec)
            {
                out.back().end = std::max (out.back().end, e.end);
                out.back().strength = std::max (out.back().strength, e.strength);
            }
            else out.push_back (e);
        }
        return out;
    }

    // Long-term spectral balance targets per source type (fraction of total band energy).
    // Heuristic starting points; refined as real recordings are analysed.
    bool toneTargets (SourceType s, float (&t)[6])
    {
        switch (s)
        {
            case SourceType::Vocal:
            case SourceType::PhoneOrLaptopMic:  { const float v[6] = { 0.01f, 0.33f, 0.36f, 0.20f, 0.07f, 0.03f }; std::copy (v, v + 6, t); return true; }
            case SourceType::AcousticGuitarDI:  { const float v[6] = { 0.04f, 0.35f, 0.30f, 0.20f, 0.07f, 0.04f }; std::copy (v, v + 6, t); return true; }
            case SourceType::AcousticGuitarMic: { const float v[6] = { 0.05f, 0.38f, 0.27f, 0.19f, 0.07f, 0.04f }; std::copy (v, v + 6, t); return true; }
            case SourceType::OneMicCombined:    { const float v[6] = { 0.03f, 0.36f, 0.32f, 0.19f, 0.07f, 0.03f }; std::copy (v, v + 6, t); return true; }
            case SourceType::BackingVocal:      { const float v[6] = { 0.01f, 0.30f, 0.36f, 0.22f, 0.08f, 0.03f }; std::copy (v, v + 6, t); return true; }
            case SourceType::ElectricGuitarDI:  // raw DI tone is shaped by the amp sim, not judged
            case SourceType::ElectricGuitarMic:
            case SourceType::Bass:
            case SourceType::Drums:
            case SourceType::Keys:
            case SourceType::Horns:
            case SourceType::Generic:           return false;
        }
        return false;
    }

    double wrapCents (double c) { while (c > 50) c -= 100; while (c < -50) c += 100; return c; }
}

// ================================================================== pitch

std::vector<PitchFrame> trackPitch (const float* mono, int numSamples, double fs, float minHz, float maxHz)
{
    std::vector<PitchFrame> frames;
    if (numSamples <= 0 || fs <= 0) return frames;

    // downsample to ~16 kHz: pitch lives well below 4 kHz and this keeps YIN fast
    const int dec = std::max (1, (int) std::floor (fs / 16000.0));
    const double fsd = fs / dec;
    std::vector<float> x;
    {
        Biquad a, b;
        a.setCoeffs (BiquadCoeffs::lowPass (fs, 0.42 * fsd, 0.5412)); b.setCoeffs (BiquadCoeffs::lowPass (fs, 0.42 * fsd, 1.3066));
        x.reserve ((size_t) (numSamples / dec + 1));
        for (int i = 0; i < numSamples; ++i)
        {
            const float v = b.process (a.process (mono[i]));
            if (i % dec == 0) x.push_back (v);
        }
    }

    const int n = (int) x.size();
    const int W = (int) std::lround (0.032 * fsd);
    const int tauMin = std::max (2, (int) std::floor (fsd / maxHz));
    const int tauMax = (int) std::ceil (fsd / minHz);
    const int hop = std::max (1, (int) std::lround (0.01 * fsd));
    std::vector<double> d ((size_t) tauMax + 2, 0.0);

    for (int t = 0; t + W + tauMax + 1 < n; t += hop)
    {
        PitchFrame pf;
        pf.timeSec = (t + W * 0.5) / fsd;

        double energy = 0;
        for (int j = 0; j < W; ++j) energy += (double) x[(size_t) (t + j)] * x[(size_t) (t + j)];
        if (powerToDb (energy / W) < -50.0f) { frames.push_back (pf); continue; }

        // difference function + cumulative mean normalisation
        d[0] = 1.0;
        double running = 0;
        for (int tau = 1; tau <= tauMax + 1; ++tau)
        {
            double s = 0;
            const float* a = &x[(size_t) t];
            const float* b = &x[(size_t) (t + tau)];
            for (int j = 0; j < W; ++j) { const double df = (double) a[j] - b[j]; s += df * df; }
            running += s;
            d[(size_t) tau] = running > 0 ? s * tau / running : 1.0;
        }

        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (d[(size_t) tau] < 0.15)
            {
                while (tau + 1 <= tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0)
        {
            best = tauMin;
            for (int tau = tauMin; tau <= tauMax; ++tau) if (d[(size_t) tau] < d[(size_t) best]) best = tau;
            if (d[(size_t) best] > 0.35) { frames.push_back (pf); continue; }
        }

        // parabolic interpolation for sub-sample period
        double period = best;
        if (best > 1 && best < tauMax)
        {
            const double s0 = d[(size_t) best - 1], s1 = d[(size_t) best], s2 = d[(size_t) best + 1];
            const double denom = s0 - 2 * s1 + s2;
            if (std::abs (denom) > 1e-12) period = best + 0.5 * (s0 - s2) / denom;
        }
        pf.hz = (float) (fsd / period);
        pf.confidence = (float) std::clamp (1.0 - d[(size_t) best], 0.0, 1.0);
        if (pf.hz < minHz || pf.hz > maxHz) pf.hz = 0;
        frames.push_back (pf);
    }
    return frames;
}

// ================================================================== descriptions

std::string describeRange (double startSec, double endSec, const AnalysisOptions& opts)
{
    std::string clockPart = clock (startSec);
    if (endSec - startSec >= 1.0) clockPart += "-" + clock (endSec);

    if (opts.bpm > 0)
    {
        const double barLen = opts.beatsPerBar * 60.0 / opts.bpm;
        const int b0 = std::max (1, (int) std::floor ((startSec - opts.gridOffsetSec) / barLen) + 1);
        const int b1 = std::max (b0, (int) std::floor ((endSec - opts.gridOffsetSec) / barLen) + 1);
        char buf[64];
        if (b1 > b0) std::snprintf (buf, sizeof (buf), "Bars %d-%d", b0, b1);
        else         std::snprintf (buf, sizeof (buf), "Bar %d", b0);
        return std::string (buf) + " (" + clockPart + ")";
    }
    return clockPart;
}

const char* toString (Verdict v)
{
    switch (v)
    {
        case Verdict::Keep:    return "Keeper";
        case Verdict::PunchIn: return "Punch in a few spots";
        case Verdict::Redo:    return "Record it again";
    }
    return "";
}

const char* toString (Severity s)
{
    switch (s)
    {
        case Severity::Info:     return "Info";
        case Severity::Minor:    return "Minor";
        case Severity::Major:    return "Major";
        case Severity::Critical: return "Critical";
    }
    return "";
}

// ================================================================== take analysis

TakeReport analyzeTake (const float* x, int n, double fs, SourceType source, const AnalysisOptions& opts)
{
    TakeReport r;
    r.source = source;
    r.durationSec = n / fs;
    if (n < (int) (fs * 0.5))
    {
        r.summary = "Take is too short to analyse (record at least a few seconds).";
        r.score = 0;
        r.verdict = Verdict::Redo;
        return r;
    }

    const bool vocalish = source == SourceType::Vocal || source == SourceType::OneMicCombined || source == SourceType::PhoneOrLaptopMic;
    auto add = [&] (IssueType t, Severity s, double a, double b, bool mixFix, std::string title, std::string detail, std::string fix)
    {
        r.issues.push_back ({ t, s, a, b, mixFix, std::move (title), std::move (detail), std::move (fix) });
    };

    // ---------------- levels
    {
        const float* chans[1] = { x };
        const auto ld = measureLoudness (chans, 1, n, fs);
        r.peakDb = ld.samplePeakDb;
        r.truePeakDb = ld.truePeakDb;
        r.loudnessLufs = ld.integratedLufs;
    }

    const int f50 = (int) (0.05 * fs), h25 = (int) (0.025 * fs);
    const auto lv = frameLevels (x, n, f50, h25);
    r.noiseFloorDb = std::max (-120.0f, percentile (lv, 0.03));

    std::vector<float> active;
    std::vector<bool> activeMask (lv.size(), false);
    for (size_t i = 0; i < lv.size(); ++i)
        if (lv[i] > r.noiseFloorDb + 12.0f && lv[i] > -65.0f) { active.push_back (lv[i]); activeMask[i] = true; }
    const float activeMedian = percentile (active, 0.5);
    r.dynamicRangeDb = active.size() > 4 ? percentile (active, 0.95) - percentile (active, 0.10) : 0.0f;

    // ---------------- clipping
    {
        std::vector<Event> ev;
        int run = 0;
        for (int i = 0; i < n; ++i)
        {
            const float a = std::abs (x[i]);
            if (a >= 0.995f) ++run;
            else
            {
                if (run >= 3) ev.push_back ({ (i - run) / fs, i / fs, 1.0f });
                run = 0;
            }
            if (a > 1.0001f) ev.push_back ({ i / fs, i / fs, 1.0f });   // float overs
        }
        ev = mergeEvents (ev, 0.3);
        r.clipCount = (int) ev.size();
        double clipped = 0;
        for (auto& e : ev) clipped += e.end - e.start + 0.01;

        if (! ev.empty())
        {
            const bool critical = ev.size() > 3 || clipped > r.durationSec * 0.005;
            size_t shown = 0;
            for (auto& e : ev)
            {
                if (shown++ >= 6) break;
                add (IssueType::Clipping, critical ? Severity::Critical : Severity::Major, e.start, e.end, false,
                     "Clipping", "The input overloaded here - the distortion is baked into the recording.",
                     "Lower the input gain on the interface by 6 dB and retake this part.");
            }
            if (ev.size() > shown)
                add (IssueType::Clipping, Severity::Critical, 0, 0, false, "Clipping throughout",
                     fmt ("%.0f clipped spots in total.", (double) ev.size()), "Turn the gain knob down until the loudest parts peak around -10 dBFS (meter in the yellow), then record again.");
        }
        else if (r.peakDb > -0.5f)
        {
            add (IssueType::TooHot, Severity::Minor, 0, 0, true, "Very hot level",
                 fmt ("Peaks reach %.1f dBFS - no clipping, but no safety margin either.", r.peakDb),
                 "Leave headroom: aim for peaks between -12 and -6 dBFS. SpasiX adds the loudness at mastering.");
        }
    }

    // ---------------- too quiet
    if (r.peakDb < -24.0f)
    {
        std::string fix = fmt ("Raise the input gain by about %.0f dB so peaks land around -10 dBFS.", -10.0 - r.peakDb);
        if (source == SourceType::Vocal)
            fix += " Dynamic mics like the SM7B need a lot of clean gain - if the gain knob is near maximum, use an inline booster (Cloudlifter / FetHead) or sing a little closer (2-5 cm).";
        add (IssueType::TooQuiet, r.peakDb < -36.0f ? Severity::Major : Severity::Minor, 0, 0, r.peakDb >= -36.0f,
             "Recorded too quietly", fmt ("The loudest peak is only %.1f dBFS, so noise is amplified when the take is brought up.", r.peakDb), fix);
    }

    // ---------------- noise floor / room
    // Noise can only be judged where the performance pauses. A continuously strummed guitar has
    // no gaps, so its quietest frames are music, not room noise.
    int gapFrames = 0;
    for (float l : lv) if (l < activeMedian - 20.0f) ++gapFrames;
    const bool hasGaps = ! lv.empty() && gapFrames >= (int) (0.05 * (double) lv.size());

    if (r.durationSec > 3.0 && hasGaps)
    {
        const float snr = activeMedian - r.noiseFloorDb;
        if (r.noiseFloorDb > -50.0f || (snr < 25.0f && ! active.empty()))
        {
            const bool bad = r.noiseFloorDb > -40.0f || snr < 15.0f;
            add (IssueType::NoisyRoom, bad ? Severity::Major : Severity::Minor, 0, 0, ! bad, "Background noise",
                 fmt ("Noise between phrases sits at %.0f dBFS (%.0f dB below the performance).", r.noiseFloorDb, snr),
                 "Switch off fans/AC, close windows, move away from the computer. SpasiX's gate will clean the gaps, "
                 "but quieter rooms always sound more professional.");
        }
    }

    // ---------------- plosives (10 ms frames, low band vs full band)
    if (vocalish)
    {
        const int f10 = (int) (0.01 * fs);
        const auto lowBand = bandFilter (x, n, fs, 0, 150);
        const auto lowLv = frameLevels (lowBand.data(), n, f10, f10);
        const auto fullLv = frameLevels (x, n, f10, f10);
        std::vector<Event> ev;
        for (size_t i = 3; i < lowLv.size() && i < fullLv.size(); ++i)
        {
            const float prev = std::min ({ lowLv[i - 1], lowLv[i - 2], lowLv[i - 3] });
            if (lowLv[i] > -35.0f && lowLv[i] - fullLv[i] > -4.0f && lowLv[i] - prev > 12.0f)
                ev.push_back ({ i * 0.01, i * 0.01 + 0.03, lowLv[i] });
        }
        ev = mergeEvents (ev, 0.15);
        r.plosiveCount = (int) ev.size();
        size_t shown = 0;
        for (auto& e : ev)
        {
            if (shown++ >= 6) break;
            const bool severe = e.strength > -10.0f;
            add (IssueType::Plosive, severe ? Severity::Major : Severity::Minor, e.start, e.end, ! severe,
                 "Plosive pop", severe ? "A hard 'P/B' pop overloaded the low end of the mic." : "A 'P/B' burst of air hit the mic.",
                 severe ? "Retake with a pop filter or angle the mic slightly off-axis." : "Handled by the low-cut in the AI chain. Use a pop filter for the next takes.");
        }
        if (ev.size() > shown)
            add (IssueType::Plosive, Severity::Minor, 0, 0, true, "Frequent plosives",
                 fmt ("%.0f pops detected in this take.", (double) ev.size()), "Use a pop filter or a foam windscreen (the SM7B's thicker A7WS cover works well).");
    }

    // ---------------- sibilance
    if (vocalish)
    {
        const int f10 = (int) (0.01 * fs);
        const auto sib = bandFilter (x, n, fs, 5000, 10000);
        const auto sibLv = frameLevels (sib.data(), n, f10, f10);
        const auto fullLv = frameLevels (x, n, f10, f10);
        std::vector<size_t> sibFrames;
        int act = 0, harsh = 0;
        for (size_t i = 0; i < sibLv.size() && i < fullLv.size(); ++i)
        {
            if (fullLv[i] < r.noiseFloorDb + 20.0f) continue;
            ++act;
            const float ratio = sibLv[i] - fullLv[i];
            if (ratio > -8.0f) sibFrames.push_back (i);
            if (ratio > -3.0f) ++harsh;
        }
        r.sibilanceAmount = act > 0 ? std::clamp ((float) harsh / (float) act * 20.0f, 0.0f, 1.0f) : 0.0f;

        if (! sibFrames.empty())
        {
            float bestHz = 0; double bestE = -1;
            for (float c : { 4500.0f, 5500.0f, 6500.0f, 7500.0f, 8500.0f, 9500.0f })
            {
                if (c > fs * 0.45) break;
                Biquad bp; bp.setCoeffs (BiquadCoeffs::bandPass (fs, c, 3.0));
                double e = 0; size_t k = 0;
                for (int i = 0; i < n; ++i)
                {
                    const float y = bp.process (x[i]);
                    const size_t frame = (size_t) (i / f10);
                    while (k < sibFrames.size() && sibFrames[k] < frame) ++k;
                    if (k < sibFrames.size() && sibFrames[k] == frame) e += (double) y * y;
                }
                if (e > bestE) { bestE = e; bestHz = c; }
            }
            r.sibilanceHz = bestHz;
        }
        if (r.sibilanceAmount > 0.3f)
            add (IssueType::Sibilance, r.sibilanceAmount > 0.75f ? Severity::Minor : Severity::Info, 0, 0, true, "Sharp 'S' sounds",
                 fmt ("Sibilance peaks around %.1f kHz.", r.sibilanceHz / 1000.0),
                 fmt ("The AI chain tunes the de-esser to %.1f kHz. Tip: point the mic at your chin rather than straight at your mouth.", r.sibilanceHz / 1000.0));
    }

    // ---------------- pitch (sustained notes)
    if (source == SourceType::Vocal || source == SourceType::PhoneOrLaptopMic)
    {
        const auto frames = trackPitch (x, n, fs);
        struct Note { double start, end; double midi; };
        std::vector<Note> notes;
        std::vector<double> seg;
        double segStart = 0, segEnd = 0, anchor = 0;

        auto closeSegment = [&]
        {
            if (seg.size() >= 3 && segEnd - segStart >= 0.22)
            {
                // ignore the first/last 20 % (scoops into and falls off the note)
                const size_t cut = seg.size() / 5;
                std::vector<double> core (seg.begin() + (long) cut, seg.end() - (long) cut);
                std::sort (core.begin(), core.end());
                notes.push_back ({ segStart, segEnd, core[core.size() / 2] });
            }
            seg.clear();
        };

        for (const auto& f : frames)
        {
            if (f.hz <= 0 || f.confidence < 0.8f) { closeSegment(); continue; }
            const double midi = 69.0 + 12.0 * std::log2 (f.hz / 440.0);
            if (seg.empty() || std::abs (midi - anchor) > 0.5 || f.timeSec - segEnd > 0.025)
            {
                closeSegment();
                segStart = f.timeSec;
                anchor = midi;
            }
            seg.push_back (midi);
            anchor = anchor * 0.9 + midi * 0.1;
            segEnd = f.timeSec;
        }
        closeSegment();

        if (notes.size() >= 6)
        {
            // singer's reference tuning (circular mean of cents offsets)
            double sx = 0, sy = 0;
            for (auto& nt : notes)
            {
                const double c = (nt.midi - std::round (nt.midi)) * 100.0;
                const double ang = c * 2.0 * kPi / 100.0;
                sx += std::cos (ang); sy += std::sin (ang);
            }
            r.tuningOffsetCents = (float) (std::atan2 (sy, sx) * 100.0 / (2.0 * kPi));

            double absSum = 0, durSum = 0;
            std::vector<Event> flat, sharp;
            for (auto& nt : notes)
            {
                const double rel = wrapCents ((nt.midi - std::round (nt.midi)) * 100.0 - r.tuningOffsetCents);
                const double dur = nt.end - nt.start;
                absSum += std::abs (rel) * dur; durSum += dur;
                if (dur >= 0.3 && std::abs (rel) > 28.0)
                    (rel < 0 ? flat : sharp).push_back ({ nt.start, nt.end, (float) std::abs (rel) });
            }
            r.pitchAccuracyCents = durSum > 0 ? (float) (absSum / durSum) : 0.0f;

            for (int pass = 0; pass < 2; ++pass)
            {
                auto list = mergeEvents (pass == 0 ? flat : sharp, 1.5);
                for (auto& e : list)
                {
                    const bool major = e.strength > 40.0f;
                    add (pass == 0 ? IssueType::PitchFlat : IssueType::PitchSharp, major ? Severity::Major : Severity::Minor,
                         e.start, e.end, ! major, pass == 0 ? "Pitch flat" : "Pitch sharp",
                         fmt (pass == 0 ? "Held note sits about %.0f cents flat." : "Held note sits about %.0f cents sharp.", e.strength),
                         major ? "Punch in this phrase - a natural retake beats heavy tuning." : "Light pitch correction can tidy this, a retake would be even better.");
                }
            }
            if (std::abs (r.tuningOffsetCents) > 15.0f)
                add (IssueType::PitchFlat, Severity::Info, 0, 0, true, "Reference tuning",
                     fmt ("You are singing consistently %+.0f cents from A440.", r.tuningOffsetCents),
                     "Usually the guitar is tuned off A440. Tune to A440 so added instruments match, or SpasiX will tune the arrangement to you.");
        }
    }

    // ---------------- timing against the grid
    if (opts.bpm > 0 && (isGuitar (source) || source == SourceType::OneMicCombined))
    {
        const int f5 = std::max (1, (int) (0.005 * fs));
        const auto hi = bandFilter (x, n, fs, 1500, 0);
        const auto e = frameLevels (hi.data(), n, f5, f5);
        std::vector<double> onsets;
        double last = -1;
        for (size_t i = 6; i < e.size(); ++i)
        {
            double m = 0; for (size_t k = i - 6; k < i; ++k) m += e[k]; m /= 6.0;
            const double t = i * 0.005;
            if (e[i] - m > 9.0 && e[i] > r.noiseFloorDb + 15.0f && t - last > 0.06) { onsets.push_back (t); last = t; }
        }

        const double step = 60.0 / opts.bpm / 4.0;   // 16th-note grid
        const double barLen = opts.beatsPerBar * 60.0 / opts.bpm;
        const int bars = (int) std::ceil (r.durationSec / barLen) + 1;
        std::vector<double> sum ((size_t) bars, 0.0);
        std::vector<int> cnt ((size_t) bars, 0);
        for (double t : onsets)
        {
            const double rel = t - opts.gridOffsetSec;
            if (rel < 0) continue;
            const double dev = rel - std::round (rel / step) * step;
            const int bar = (int) (rel / barLen);
            if (bar < bars) { sum[(size_t) bar] += dev; ++cnt[(size_t) bar]; }
        }
        std::vector<Event> rush, drag;
        for (int b = 0; b < bars; ++b)
        {
            if (cnt[(size_t) b] < 4) continue;
            const double meanMs = sum[(size_t) b] / cnt[(size_t) b] * 1000.0;
            const Event ev { opts.gridOffsetSec + b * barLen, opts.gridOffsetSec + (b + 1) * barLen, (float) std::abs (meanMs) };
            if (meanMs < -22.0) rush.push_back (ev);
            else if (meanMs > 22.0) drag.push_back (ev);
        }
        for (int pass = 0; pass < 2; ++pass)
            for (auto& ev : mergeEvents (pass == 0 ? rush : drag, 0.01))
                add (pass == 0 ? IssueType::Rushing : IssueType::Dragging, ev.strength > 35.0f ? Severity::Major : Severity::Minor,
                     ev.start, ev.end, false, pass == 0 ? "Rushing" : "Dragging",
                     fmt (pass == 0 ? "Playing about %.0f ms ahead of the click." : "Playing about %.0f ms behind the click.", ev.strength),
                     "Punch in these bars, or let SpasiX follow your feel instead of the click when building the arrangement.");
    }

    // ---------------- bandwidth: phone / Bluetooth-headset quality detection
    if (! active.empty())
    {
        const double edges[] = { 300, 3000, 5000, 7000, 9500, 12500, 16000 };
        double e[6] = {};
        for (int b = 0; b < 6; ++b)
        {
            if (edges[b + 1] > fs * 0.45) break;
            const auto y = bandFilter (x, n, fs, edges[b], edges[b + 1]);
            for (size_t f = 0; f < activeMask.size(); ++f)
            {
                if (! activeMask[f]) continue;
                const size_t s0 = f * (size_t) h25;
                for (size_t i = s0; i < s0 + (size_t) f50 && i < y.size(); ++i) e[b] += (double) y[i] * y[i];
            }
        }
        r.bandwidthHz = 3000.0f;
        for (int b = 1; b < 6; ++b)
            if (e[0] > 0 && powerToDb (e[b] / e[0]) > -42.0f) r.bandwidthHz = (float) edges[b + 1];

        if (r.bandwidthHz <= 7000.0f)
            add (IssueType::LowBandwidth, Severity::Major, 0, 0, true, "Phone-quality sound",
                 fmt ("Almost nothing above %.0f kHz was recorded - typical of a Bluetooth headset mic, or Windows using the headphones in 'Hands-Free' mode.", r.bandwidthHz / 1000.0),
                 "In Setup, record from the laptop's 'Microphone' (or the Scarlett), and listen on the headphones' 'Stereo' device, not 'Hands-Free'. "
                 "The AI chain adds an exciter to rebuild some air, but a full-range recording sounds far better.");
        else if (r.bandwidthHz <= 12500.0f && vocalish)
            add (IssueType::LowBandwidth, Severity::Info, 0, 0, true, "Limited top end",
                 fmt ("Content stops around %.1f kHz (typical for laptop mics).", r.bandwidthHz / 1000.0),
                 "The AI chain adds an exciter for extra air and presence.");
    }

    // ---------------- tonal balance
    float targets[6];
    if (toneTargets (source, targets))
    {
        const double edges[7] = { 40, 120, 500, 1500, 5000, 10000, std::min (16000.0, fs * 0.45) };
        double e[6] = {}, total = 0;
        for (int b = 0; b < 6; ++b)
        {
            const auto y = bandFilter (x, n, fs, edges[b], edges[b + 1]);
            for (size_t f = 0; f < activeMask.size(); ++f)
            {
                if (! activeMask[f]) continue;
                const size_t s0 = f * (size_t) h25;
                for (size_t i = s0; i < s0 + (size_t) f50 && i < y.size(); ++i) e[b] += (double) y[i] * y[i];
            }
            total += e[b];
        }
        if (total > 0)
        {
            float dev[6];
            for (int b = 0; b < 6; ++b) dev[b] = powerToDb (e[b] / total) - powerToDb (targets[b]);
            r.tone = { dev[0], dev[1], dev[2], dev[3], dev[4], dev[5] };

            if (dev[0] > 5.0f)  add (IssueType::Boomy, Severity::Minor, 0, 0, true, "Boomy low end", fmt ("Too much energy below 120 Hz (+%.0f dB).", dev[0]),
                                     vocalish ? "AI chain raises the low-cut. Singing very close boosts bass (proximity effect) - back off a little if it's too much."
                                              : "AI chain raises the low-cut to keep the low end clean for bass and drums.");
            if (dev[1] > 4.0f)  add (IssueType::Muddy, Severity::Minor, 0, 0, true, "Muddy low-mids", fmt ("Build-up between 120-500 Hz (+%.0f dB).", dev[1]), "AI chain cuts the mud band.");
            if (dev[2] > 4.0f)  add (IssueType::Boxy, Severity::Minor, 0, 0, true, "Boxy / nasal", fmt ("Build-up between 0.5-1.5 kHz (+%.0f dB).", dev[2]), "AI chain moves the mid cut up to the boxy region. Small untreated rooms cause this - hang a duvet behind the mic.");
            if (dev[3] > 5.0f)  add (IssueType::Harsh, Severity::Minor, 0, 0, true, "Harsh upper mids", fmt ("Too much 1.5-5 kHz (+%.0f dB).", dev[3]), "AI chain softens the presence band.");
            if (dev[3] < -5.0f) add (IssueType::Thin, Severity::Minor, 0, 0, true, "Lacks clarity", fmt ("Not enough 1.5-5 kHz (%.0f dB).", dev[3]), "AI chain lifts presence so the words cut through.");
            if (dev[5] < -6.0f) add (IssueType::Dull, Severity::Info, 0, 0, true, "Dark top end", fmt (vocalish ? "Little air above 10 kHz (%.0f dB) - typical for dynamic mics like the SM7B." : "Little air above 10 kHz (%.0f dB).", dev[5]), "AI chain adds an air shelf.");
        }
    }

    // ---------------- score + verdict
    int score = 100, toneDeduction = 0;
    bool redo = false, punch = false;
    std::vector<Event> retake;
    for (const auto& is : r.issues)
    {
        int d = 0;
        switch (is.severity)
        {
            case Severity::Critical: d = 30; break;
            case Severity::Major:    d = 12; break;
            case Severity::Minor:    d = 4;  break;
            case Severity::Info:     d = 0;  break;
        }
        const bool toneIssue = is.type == IssueType::Boomy || is.type == IssueType::Muddy || is.type == IssueType::Boxy
                            || is.type == IssueType::Harsh || is.type == IssueType::Thin || is.type == IssueType::Dull || is.type == IssueType::Sibilance;
        if (toneIssue) { d = std::min (d, 10 - toneDeduction); toneDeduction += d; }
        score -= d;

        const bool local = is.endSec > is.startSec || is.startSec > 0;
        if (! is.fixableInMix)
        {
            if (is.severity == Severity::Critical && (! local || is.type == IssueType::Clipping)) redo = true;
            if (is.severity == Severity::Critical && local && is.type != IssueType::Clipping) punch = true;
            if (is.severity == Severity::Major && ! local) redo = true;
            if (is.severity >= Severity::Major && local) { punch = true; retake.push_back ({ is.startSec, is.endSec, 1 }); }
        }
    }
    r.score = std::clamp (score, 0, 100);

    for (auto& e : retake) { e.start = std::max (0.0, e.start - 0.75); e.end = std::min (r.durationSec, e.end + 0.75); }
    for (auto& e : mergeEvents (retake, 2.0)) r.retakeRanges.push_back ({ e.start, e.end });

    double retakeTime = 0;
    for (auto& t : r.retakeRanges) retakeTime += t.endSec - t.startSec;
    if (retakeTime > r.durationSec * 0.4 || r.score < 45) redo = true;

    r.verdict = redo ? Verdict::Redo : (punch ? Verdict::PunchIn : Verdict::Keep);

    // ---------------- summary
    switch (r.verdict)
    {
        case Verdict::Keep:
            r.summary = "Solid take. Everything left is handled by the AI chain - no retake needed.";
            break;
        case Verdict::PunchIn:
        {
            r.summary = "Good take - punch in ";
            for (size_t i = 0; i < r.retakeRanges.size(); ++i)
            {
                if (i > 0) r.summary += (i + 1 == r.retakeRanges.size()) ? " and " : ", ";
                r.summary += describeRange (r.retakeRanges[i].startSec, r.retakeRanges[i].endSec, opts);
            }
            r.summary += " and it's a keeper.";
            break;
        }
        case Verdict::Redo:
            r.summary = r.clipCount > 0 ? "Record it again with lower input gain - clipping can't be repaired cleanly."
                                        : "Record it again - see the issues below for what to change first.";
            break;
    }
    return r;
}

// ================================================================== chain suggestion

ChainSuggestion suggestChain (const TakeReport& r, const ChannelSettings& base)
{
    ChainSuggestion out;
    ChannelSettings s = base;
    auto note = [&] (std::string t) { out.changes.push_back (std::move (t)); };

    // gain staging: bring the take to a healthy level into the chain (about -18 dBFS RMS)
    const float activeLevel = r.loudnessLufs > -70.0f ? r.loudnessLufs : r.peakDb - 15.0f;
    const float gain = std::clamp (-18.0f - activeLevel, -12.0f, 18.0f);
    if (std::abs (gain) >= 1.0f)
    {
        s.inputGainDb = std::round (gain * 2.0f) / 2.0f;
        note (fmt ("Input gain %+.1f dB to feed the chain at a healthy level.", s.inputGainDb));
    }

    const ToneProfile& t = r.tone;
    const bool hasTone = r.source != SourceType::ElectricGuitarDI && r.source != SourceType::Generic;

    if (hasTone)
    {
        if (t.boomDb > 3.0f)
        {
            s.hpfOn = true;
            s.hpfHz = std::min (160.0f, std::max (s.hpfHz, s.hpfHz + 10.0f * t.boomDb * 0.5f));
            note (fmt ("Low-cut raised to %.0f Hz to remove boom and rumble.", s.hpfHz));
        }
        if (t.boxDb > t.mudDb + 2.0f && t.boxDb > 2.0f)
        {
            s.mudHz = 700.0f;
            s.mudDb = std::min (s.mudDb, -std::min (t.boxDb * 0.6f, 5.0f));
            note (fmt ("Boxiness cut: %.1f dB at 700 Hz.", s.mudDb));
        }
        else if (t.mudDb > 2.0f)
        {
            s.mudDb = std::min (s.mudDb, -std::min (t.mudDb * 0.6f, 5.0f));
            note (fmt ("Mud cut: %.1f dB around %.0f Hz.", s.mudDb, s.mudHz));
        }
        else if (t.mudDb < -4.0f)
        {
            s.mudDb = std::max (s.mudDb, 0.0f);
            s.lowDb = std::min (s.lowDb + 1.5f, 4.0f);
            note ("Added warmth in the low end - the take was a bit thin.");
        }

        if (t.presenceDb < -2.0f)
        {
            s.presenceDb = std::min (s.presenceDb + std::min (-t.presenceDb * 0.5f, 4.0f), 6.0f);
            note (fmt ("Presence +%.1f dB so the performance cuts through.", s.presenceDb));
        }
        else if (t.presenceDb > 3.0f)
        {
            s.presenceDb = std::max (s.presenceDb - std::min (t.presenceDb * 0.5f, 4.0f), -4.0f);
            note (fmt ("Presence tamed to %+.1f dB to remove harshness.", s.presenceDb));
        }

        if (t.airDb < -3.0f)
        {
            s.airDb = std::min (s.airDb + std::min (-t.airDb * 0.5f, 5.0f), 7.0f);
            note (fmt ("Air shelf +%.1f dB for sparkle.", s.airDb));
        }
        else if (t.airDb > 4.0f)
        {
            s.airDb = std::max (s.airDb - 2.0f, -3.0f);
            note ("Top end softened slightly - it was already very bright.");
        }
    }

    // de-esser tuned to the singer's measured sibilance
    if (r.sibilanceHz > 0 && (r.source == SourceType::Vocal || r.source == SourceType::OneMicCombined || r.source == SourceType::PhoneOrLaptopMic))
    {
        s.deEssOn = true;
        s.deEss.frequencyHz = r.sibilanceHz;
        s.deEss.maxReductionDb = 4.0f + 6.0f * r.sibilanceAmount;
        s.deEss.thresholdDb = -26.0f - 6.0f * r.sibilanceAmount;
        note (fmt ("De-esser tuned to your 'S' at %.1f kHz (up to %.0f dB).", r.sibilanceHz / 1000.0, s.deEss.maxReductionDb));
    }

    // compression from the measured dynamics
    if (r.dynamicRangeDb > 0)
    {
        s.compOn = true;
        if (r.dynamicRangeDb > 18.0f)      { s.comp.ratio = 4.0f; s.comp.thresholdDb = -24.0f; s.comp2On = true; }
        else if (r.dynamicRangeDb > 10.0f) { s.comp.ratio = 3.0f; s.comp.thresholdDb = -21.0f; }
        else                               { s.comp.ratio = 2.0f; s.comp.thresholdDb = -18.0f; }
        s.comp.makeupDb = std::clamp ((-12.0f - s.comp.thresholdDb) * (1.0f - 1.0f / s.comp.ratio) * 0.6f, 0.0f, 8.0f);
        note (fmt ("Compressor %.0f:1 at %.0f dB - your dynamics span %.0f dB.", s.comp.ratio, s.comp.thresholdDb, r.dynamicRangeDb)
              + (s.comp2On ? " Peak-catcher stage enabled." : ""));
    }

    // gate from the noise floor (measured after the gain change)
    const float floorAfterGain = r.noiseFloorDb + s.inputGainDb;
    if (floorAfterGain > -60.0f && r.dynamicRangeDb > 6.0f)
    {
        s.gateOn = true;
        s.gate.thresholdDb = std::min (floorAfterGain + 8.0f, -30.0f);
        s.gate.rangeDb = floorAfterGain > -45.0f ? 18.0f : 12.0f;
        note (fmt ("Gate at %.0f dB cleans the noise between phrases.", s.gate.thresholdDb));
    }

    // dull / band-limited recordings: rebuild air with an exciter instead of just boosting EQ
    if (r.bandwidthHz <= 12500.0f && hasTone)
    {
        s.exciter = r.bandwidthHz <= 7000.0f ? 0.8f : 0.5f;
        note (fmt ("Exciter %.0f%% - rebuilds the air your mic didn't capture.", s.exciter * 100.0));
    }

    // a finished vocal is wide and has space; a dry mono vocal sounds like a demo
    if (r.source == SourceType::Vocal || r.source == SourceType::OneMicCombined || r.source == SourceType::PhoneOrLaptopMic)
    {
        if (s.doubler < 0.25f) { s.doubler = 0.3f; note ("Subtle stereo double for width."); }
        if (s.reverbSend < 0.16f) { s.reverbSend = 0.2f; note ("Reverb raised to 20% so the vocal sits in a space."); }
        if (s.delaySend < 0.08f) { s.delaySend = 0.1f; note ("Tempo delay throws added for depth."); }
    }

    if (r.pitchAccuracyCents > 20.0f)
        note (fmt ("Pitch is %.0f cents off on average - natural-sounding pitch correction is on the roadmap.", r.pitchAccuracyCents));

    if (out.changes.empty()) note ("Your take already fits this preset - no changes needed.");
    out.settings = s;
    return out;
}

// ================================================================== chain ranking

std::vector<ChainMatch> rankChains (const float* x, int n, double fs, const TakeReport& report, const std::vector<ChainCandidate>& candidates)
{
    std::vector<ChainMatch> out;
    if (n < (int) fs) return out;

    // the loudest ~15 s: where the voice really works
    const int win = std::min (n, (int) (15.0 * fs));
    int bestStart = 0;
    {
        double best = -1;
        const int hop = (int) fs;
        for (int st = 0; st + win <= n; st += hop)
        {
            double e = 0;
            for (int i = st; i < st + win; i += 16) e += (double) x[i] * x[i];
            if (e > best) { best = e; bestStart = st; }
        }
    }
    const float* seg = x + bestStart;

    const float activeLevel = report.loudnessLufs > -70.0f ? report.loudnessLufs : report.peakDb - 15.0f;
    const float stageGain = std::clamp (-18.0f - activeLevel, -12.0f, 18.0f);
    float targets[6];
    const bool haveTargets = toneTargets (SourceType::Vocal, targets);

    for (const auto& cand : candidates)
    {
        if (cand.isEffect) continue;
        ChannelSettings cs = cand.settings;
        cs.inputGainDb = stageGain;

        ChannelStrip strip;
        const int block = 1024;
        strip.prepare (fs, block);
        strip.setSettings (cs);
        std::vector<float> mono ((size_t) win, 0.0f), l ((size_t) block), r ((size_t) block);
        for (int pos = 0; pos < win; pos += block)
        {
            const int m = std::min (block, win - pos);
            std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f);
            strip.process (seg + pos, l.data(), r.data(), m);
            for (int i = 0; i < m; ++i) mono[(size_t) (pos + i)] = 0.5f * (l[(size_t) i] + r[(size_t) i]);
        }

        // tonal balance against a finished-vocal curve
        const int f50 = (int) (0.05 * fs), h25 = (int) (0.025 * fs);
        const auto lv = frameLevels (mono.data(), win, f50, h25);
        const float floorDb = percentile (lv, 0.05);
        std::vector<bool> act (lv.size());
        std::vector<float> activeLv;
        for (size_t i = 0; i < lv.size(); ++i) { act[i] = lv[i] > floorDb + 12.0f && lv[i] > -60.0f; if (act[i]) activeLv.push_back (lv[i]); }

        double toneErr = 0;
        std::string worst;
        float worstDev = 0;
        if (haveTargets)
        {
            const double edges[7] = { 40, 120, 500, 1500, 5000, 10000, std::min (16000.0, fs * 0.45) };
            const char* names[6] = { "boomy", "muddy", "boxy", "harsh", "sibilant", "airy" };
            double e[6] = {}, total = 0;
            for (int b = 0; b < 6; ++b)
            {
                const auto y = bandFilter (mono.data(), win, fs, edges[b], edges[b + 1]);
                for (size_t f = 0; f < act.size(); ++f)
                {
                    if (! act[f]) continue;
                    const size_t s0 = f * (size_t) h25;
                    for (size_t i = s0; i < s0 + (size_t) f50 && i < y.size(); ++i) e[b] += (double) y[i] * y[i];
                }
                total += e[b];
            }
            if (total > 0)
                for (int b = 0; b < 6; ++b)
                {
                    const float dev = powerToDb (e[b] / total) - powerToDb (targets[b]);
                    // a clean low end and extra air are fine; too much boom or too little air is not
                    float err = std::abs (dev);
                    if (b == 0 && dev < 0) err = 0.0f;
                    if (b == 5 && dev > 0) err *= 0.5f;
                    const double w = (b == 1 || b == 3) ? 1.3 : 1.0;   // mud and presence matter most for vocals
                    toneErr += w * std::min (10.0f, err);
                    if (b == 0 && dev < 0) continue;
                    if (std::abs (dev) > std::abs (worstDev)) { worstDev = dev; { const char* low[6] = { "thin", "thin", "hollow", "lacking presence", "dull", "dull" }; worst = dev > 0 ? names[b] : low[b]; } }
                }
        }

        // controlled, but alive: 6-10 dB of short-term movement
        const float dyn = activeLv.size() > 4 ? percentile (activeLv, 0.95) - percentile (activeLv, 0.10) : 8.0f;
        const float dynPenalty = dyn > 12.0f ? (dyn - 12.0f) * 2.0f : (dyn < 4.0f ? (4.0f - dyn) * 3.0f : 0.0f);

        // harsh "s" frames
        float sibPenalty = 0;
        {
            const int f10 = (int) (0.01 * fs);
            const auto sib = bandFilter (mono.data(), win, fs, 5000, 10000);
            const auto sLv = frameLevels (sib.data(), win, f10, f10);
            const auto fLv = frameLevels (mono.data(), win, f10, f10);
            int harsh = 0, cnt = 0;
            for (size_t i = 0; i < sLv.size() && i < fLv.size(); ++i)
            {
                if (fLv[i] < floorDb + 15.0f) continue;
                ++cnt;
                if (sLv[i] - fLv[i] > -3.0f) ++harsh;
            }
            sibPenalty = cnt > 0 ? std::min (20.0f, 400.0f * (float) harsh / (float) cnt) : 0.0f;
        }

        ChainMatch m;
        m.name = cand.name;
        m.settings = cand.settings;
        m.score = std::clamp ((int) std::lround (100.0 - toneErr * 2.2 - dynPenalty - sibPenalty), 0, 100);
        m.why = "Balanced on your voice";
        if (! worst.empty() && std::abs (worstDev) >= 3.0f)
        {
            char buf[128];
            std::snprintf (buf, sizeof (buf), "Slightly %s on your voice (%+.0f dB)", worst.c_str(), (double) worstDev);
            m.why = buf;
        }
        out.push_back (std::move (m));
    }
    std::sort (out.begin(), out.end(), [] (const ChainMatch& a, const ChainMatch& b) { return a.score > b.score; });
    return out;
}

} // namespace spasix
