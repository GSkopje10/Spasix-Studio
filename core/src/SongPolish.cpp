#include "spasix/SongPolish.h"
#include "spasix/Biquad.h"
#include "spasix/Loudness.h"

#include <algorithm>
#include <initializer_list>
#include <cmath>

namespace spasix
{

bool SongPolish::isOriginal() const
{
    return reverb <= 0.001f && warmth <= 0.001f && std::abs (brightness) <= 0.001f && std::abs (presence) <= 0.001f
           && std::abs (lowEnd) <= 0.001f && glue <= 0.001f;
}

std::vector<ModuleSettings> buildSongChain (const SongPolish& p)
{
    std::vector<ModuleSettings> chain;
    if (p.isOriginal()) return chain;

    // tone: low shelf, presence bell, high shelf
    if (std::abs (p.lowEnd) > 0.001f || std::abs (p.presence) > 0.001f || std::abs (p.brightness) > 0.001f)
    {
        ModuleSettings eq;
        eq.type = ModuleType::EQ;
        eq.label = "Tone";
        eq.bands[0] = { std::abs (p.lowEnd) > 0.001f, EqBand::LowShelf, 110.0f, 5.0f * p.lowEnd, 0.7f };
        eq.bands[1] = { std::abs (p.presence) > 0.001f, EqBand::Peak, 3000.0f, 4.0f * p.presence, 0.8f };
        eq.bands[2] = { std::abs (p.brightness) > 0.001f, EqBand::HighShelf, 9500.0f, 5.0f * p.brightness, 0.7f };
        // warmth also softens the boxy region a touch so the extra body stays clean
        eq.bands[3] = { p.warmth > 0.001f, EqBand::Peak, 350.0f, -1.5f * p.warmth, 1.0f };
        chain.push_back (eq);
    }
    if (p.glue > 0.001f)
    {
        ModuleSettings c;
        c.type = ModuleType::Compressor;
        c.label = "Glue";
        c.comp = { -14.0f - 10.0f * p.glue, 1.5f + 1.5f * p.glue, 6.0f, 30.0f, 200.0f, 1.0f + 3.0f * p.glue };
        chain.push_back (c);
    }
    if (p.warmth > 0.001f)
    {
        ModuleSettings s;
        s.type = ModuleType::Saturation;
        s.label = "Warmth";
        s.drive = 0.15f + 0.45f * p.warmth;
        s.mix = 0.25f + 0.45f * p.warmth;
        chain.push_back (s);
    }
    if (p.reverb > 0.001f)
    {
        ModuleSettings r;
        r.type = ModuleType::Reverb;
        r.label = "Space";
        r.reverb.roomSize = std::clamp (p.roomSize, 0.0f, 1.0f);
        r.reverb.damping = 0.62f;           // darker tails sound natural
        r.reverb.preDelayMs = 30.0f + 40.0f * p.roomSize;
        r.reverb.lowCutHz = 280.0f;          // keep the bass and kick dry
        r.reverb.highCutHz = 8000.0f;
        r.mix = 0.30f * p.reverb;
        chain.push_back (r);
    }
    return chain;
}

const std::vector<SongPolishPreset>& songPolishPresets()
{
    static const std::vector<SongPolishPreset> presets = []
    {
        std::vector<SongPolishPreset> v;
        auto add = [&v] (const char* name, const char* desc, float reverb, float room, float warmth, float bright, float pres, float low, float glue)
        {
            SongPolish p;
            p.preset = name; p.reverb = reverb; p.roomSize = room; p.warmth = warmth; p.brightness = bright; p.presence = pres; p.lowEnd = low; p.glue = glue;
            v.push_back ({ name, desc, p });
        };
        add ("Original",        "Exactly as imported - nothing added.",                          0, 0.75f, 0, 0, 0, 0, 0);
        add ("Natural Polish",  "Subtle: a touch of clarity, glue and air. Still sounds like you.", 0.12f, 0.6f, 0.1f, 0.2f, 0.2f, 0.05f, 0.3f);
        add ("Add Depth",       "More space and fullness behind the voice, natural and warm.",    0.45f, 0.8f, 0.2f, 0.0f, 0.1f, 0.2f, 0.25f);
        add ("Big Hall",        "A large, open hall - ballads and big endings.",                   0.65f, 0.95f, 0.1f, 0.05f, 0.1f, 0.1f, 0.2f);
        add ("Warm & Full",     "Thicker low-mids and soft highs, like analogue tape.",           0.15f, 0.65f, 0.55f, -0.15f, 0.0f, 0.35f, 0.35f);
        add ("Bright & Clear",  "Open top and forward words for a dull or muffled recording.",    0.10f, 0.6f, 0.0f, 0.5f, 0.35f, -0.1f, 0.25f);
        add ("Vocal Forward",   "The singer steps in front of the music.",                         0.15f, 0.65f, 0.1f, 0.15f, 0.55f, -0.05f, 0.35f);
        add ("Vintage Tape",    "Warm, rounded, a little compressed - old-record charm.",         0.20f, 0.6f, 0.75f, -0.3f, 0.0f, 0.2f, 0.5f);
        return v;
    }();
    return presets;
}

SongPolish suggestSongPolish (const float* left, const float* right, int n, double fs, std::vector<std::string>& why)
{
    SongPolish p;
    p.preset = "AI suggestion";
    why.clear();
    if (n < (int) fs) { why.push_back ("The song is too short to judge."); return p; }

    // band energies (dB) on the mid signal, compared with a modern-mix tilt
    auto bandDb = [&] (BiquadCoeffs lo, BiquadCoeffs hi)
    {
        Biquad a, b; a.setCoeffs (lo); b.setCoeffs (hi);
        double e = 0;
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (left[i] + right[i]);
            const float y = b.process (a.process (m));
            e += (double) y * y;
        }
        return 10.0 * std::log10 (e / n + 1e-20);
    };
    const double low  = bandDb (BiquadCoeffs::highPass (fs, 40, 0.7),   BiquadCoeffs::lowPass (fs, 150, 0.7));
    const double mid  = bandDb (BiquadCoeffs::highPass (fs, 300, 0.7),  BiquadCoeffs::lowPass (fs, 1500, 0.7));
    const double pres = bandDb (BiquadCoeffs::highPass (fs, 2000, 0.7), BiquadCoeffs::lowPass (fs, 5000, 0.7));
    const double air  = bandDb (BiquadCoeffs::highPass (fs, 8000, 0.7), BiquadCoeffs::lowPass (fs, 16000, 0.7));

    // reference offsets relative to the 300-1500 Hz band for a balanced modern mix
    const double dLow = (low - mid) - (-1.0), dPres = (pres - mid) - (-9.0), dAir = (air - mid) - (-20.0);

    if (dAir < -4.0)      { p.brightness = (float) std::clamp (-dAir / 16.0, 0.0, 0.6); why.push_back ("The top end is dull - adding brightness and air."); }
    else if (dAir > 5.0)  { p.brightness = (float) std::clamp (-dAir / 20.0, -0.4, 0.0); why.push_back ("The top end is a bit harsh - softening it."); }
    if (dPres < -3.0)     { p.presence = (float) std::clamp (-dPres / 12.0, 0.0, 0.5); why.push_back ("Words sit back in the mix - bringing the voice forward."); }
    else if (dPres > 4.0) { p.presence = (float) std::clamp (-dPres / 16.0, -0.35, 0.0); why.push_back ("The 2-5 kHz range is pushy - taming it."); }
    if (dLow < -4.0)      { p.lowEnd = (float) std::clamp (-dLow / 16.0, 0.0, 0.45); p.warmth = 0.2f; why.push_back ("It's thin at the bottom - adding low end and warmth."); }
    else if (dLow > 5.0)  { p.lowEnd = (float) std::clamp (-dLow / 20.0, -0.4, 0.0); why.push_back ("The bass is boomy - tightening it."); }

    // dynamics: a very dynamic mix gets some glue
    const float* chans[2] = { left, right };
    const auto loud = measureLoudness (chans, 2, n, fs);
    if (loud.loudnessRangeLu > 9.0f) { p.glue = 0.4f; why.push_back ("Big jumps between quiet and loud parts - gentle glue holds it together."); }
    else                              p.glue = 0.2f;

    // space: when a note stops, a dry recording falls silent at once; a roomy one leaves a tail
    {
        const int hop = (int) (0.01 * fs);
        std::vector<float> env;
        for (int i = 0; i + hop <= n; i += hop)
        {
            double e = 0;
            for (int k = 0; k < hop; ++k) { const float m = 0.5f * (left[i + k] + right[i + k]); e += (double) m * m; }
            env.push_back ((float) (10.0 * std::log10 (e / hop + 1e-12)));
        }
        double fall = 0; int cnt = 0;
        for (size_t i = 3; i + 12 < env.size(); ++i)
        {
            const float before = std::max ({ env[i - 3], env[i - 2], env[i - 1] });
            if (before > -40.0f && env[i] < before - 6.0f)   // a note ending
            {
                fall += before - env[i + 10];                 // how far it has fallen 100 ms later
                ++cnt;
                i += 10;
            }
        }
        // continuous music never stops long enough to hear the room: assume a little extra depth helps
        const double avgFall = cnt >= 8 ? fall / cnt : 20.0;
        // a mono (or nearly mono) recording has no room around it at all
        double mid = 0, side = 0;
        for (int i = 0; i < n; ++i) { const double m = 0.5 * (left[i] + right[i]), sd = 0.5 * (left[i] - right[i]); mid += m * m; side += sd * sd; }
        const double sideDb = 10.0 * std::log10 ((side + 1e-20) / (mid + 1e-20));
        if (sideDb < -20.0) { p.reverb = 0.4f; p.roomSize = 0.78f; why.push_back ("It's a mono recording with no room around it - adding natural stereo depth and space."); }
        else if (avgFall > 30.0)      { p.reverb = 0.4f; p.roomSize = 0.78f; why.push_back ("It sounds dry - adding natural depth and space."); }
        else if (avgFall > 18.0) { p.reverb = 0.2f; p.roomSize = 0.7f;  why.push_back ("A little more space for depth."); }
        else                     { p.reverb = 0.0f; why.push_back ("It already has enough space - no reverb added."); }
    }
    if (p.reverb == 0.0f && p.glue < 0.3f && p.brightness == 0.0f && p.presence == 0.0f && p.lowEnd == 0.0f)
        why.push_back ("The balance is already good - only light touches.");
    return p;
}

MasterSettings suggestMaster (const float* left, const float* right, int n, double fs, MasterTarget target, std::vector<std::string>& why)
{
    MasterSettings m;
    m.target = target;
    why.clear();
    if (n < (int) fs) { why.push_back ("The mix is too short to judge - standard settings."); return m; }

    // reuse the song analysis, then translate its moves into gentle master-bus amounts
    std::vector<std::string> notes;
    const auto p = suggestSongPolish (left, right, n, fs, notes);
    m.brightness = std::clamp (p.brightness * 0.6f, -0.35f, 0.4f);
    m.lowEnd = std::clamp (p.lowEnd * 0.6f, -0.35f, 0.35f);
    if (m.brightness > 0.05f) why.push_back ("A little more air on top so it sounds open on phones and earbuds.");
    if (m.brightness < -0.05f) why.push_back ("Softening the top so it isn't tiring on loud speakers.");
    if (m.lowEnd > 0.05f) why.push_back ("More weight in the low end for a full, warm sound.");
    if (m.lowEnd < -0.05f) why.push_back ("Tightening the low end so it doesn't boom.");

    const float* chans[2] = { left, right };
    const auto loud = measureLoudness (chans, 2, n, fs);
    if (loud.loudnessRangeLu > 10.0f)     { m.glue = 0.65f; why.push_back ("Big jumps between quiet and loud: more glue so it holds together."); }
    else if (loud.loudnessRangeLu < 4.0f) { m.glue = 0.3f;  why.push_back ("Already even: light glue to keep it breathing."); }
    else                                  { m.glue = 0.5f; }
    m.warmth = 0.25f;

    double mid = 0, side = 0;
    for (int i = 0; i < n; ++i) { const double a = 0.5 * (left[i] + right[i]), b = 0.5 * (left[i] - right[i]); mid += a * a; side += b * b; }
    const double sideDb = 10.0 * std::log10 ((side + 1e-20) / (mid + 1e-20));
    if (sideDb < -20.0) { m.width = 1.0f; why.push_back ("The mix is (almost) mono - keeping it centred and solid."); }
    else if (sideDb < -12.0) { m.width = 1.2f; why.push_back ("Widening the stereo image a little."); }
    else m.width = 1.05f;

    why.push_back (std::string ("Loudness set for ") + toString (target) + " - true-peak safe, no clipping.");
    return m;
}

} // namespace spasix
