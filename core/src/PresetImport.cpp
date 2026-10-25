#include "spasix/PresetImport.h"

#include <cmath>
#include <cstring>
#include <map>

namespace spasix
{

namespace
{
    using Params = std::map<std::string, double>;

    std::string attrValue (const std::string& s, size_t from, const char* attr)
    {
        const std::string key = std::string (attr) + "=\"";
        const size_t a = s.find (key, from);
        if (a == std::string::npos) return {};
        const size_t b = s.find ('"', a + key.size());
        return b == std::string::npos ? std::string() : s.substr (a + key.size(), b - a - key.size());
    }

    int hexVal (char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    }

    /** Steinberg's internal plugin state: 4-byte header, then records of
        char name[128] + int32 index + float64 value (little endian). */
    Params decodeComponent (const std::string& hexText)
    {
        std::vector<unsigned char> data;
        data.reserve (hexText.size() / 2);
        int hi = -1;
        for (char c : hexText)
        {
            const int v = hexVal (c);
            if (v < 0) continue;
            if (hi < 0) hi = v;
            else { data.push_back ((unsigned char) (hi * 16 + v)); hi = -1; }
        }

        Params p;
        for (size_t pos = 4; pos + 140 <= data.size(); pos += 140)
        {
            const char* nm = reinterpret_cast<const char*> (&data[pos]);
            const size_t len = strnlen (nm, 128);
            if (len == 0) break;
            bool printable = true;
            for (size_t i = 0; i < len; ++i) if (nm[i] < 32 || nm[i] > 126) printable = false;
            if (! printable) break;
            double value;
            unsigned char bytes[8];
            for (int i = 0; i < 8; ++i) bytes[i] = data[pos + 132 + (size_t) i];   // stored little endian (x86/ARM)
            std::memcpy (&value, bytes, 8);
            p[std::string (nm, len)] = value;
        }
        return p;
    }

    double get (const Params& p, const char* k, double def) { auto it = p.find (k); return it == p.end() ? def : it->second; }

    // StudioEQ outer-band types: 0 Parametric I, 1 Parametric II, 2 Shelf, 3 Cut
    EqBand::Kind studioLowKind (double t)  { return t < 1.5 ? EqBand::Peak : (t < 2.5 ? EqBand::LowShelf : EqBand::LowCut); }
    EqBand::Kind studioHighKind (double t) { return t < 1.5 ? EqBand::Peak : (t < 2.5 ? EqBand::HighShelf : EqBand::HighCut); }
    // channel EQ outer-band types: 0-1 parametric, 2-4 shelves, 5+ cut filters
    EqBand::Kind lowKind (double t)  { return t < 1.5 ? EqBand::Peak : (t < 4.5 ? EqBand::LowShelf : EqBand::LowCut); }
    EqBand::Kind highKind (double t) { return t < 1.5 ? EqBand::Peak : (t < 4.5 ? EqBand::HighShelf : EqBand::HighCut); }

    // note-value index used by Steinberg's tempo-synced delays/modulation -> quarter notes
    float noteToBeats (double idx)
    {
        const int i = std::clamp ((int) std::lround (idx), 0, 6);
        return 4.0f / (float) (1 << i);   // 0: 1/1, 1: 1/2, 2: 1/4, 3: 1/8, 4: 1/16, ...
    }

    bool convert (const std::string& plugin, const Params& p, ImportedChain& out)
    {
        ModuleSettings m;
        m.label = plugin;
        m.bypass = get (p, "bypass", 0) > 0.5;

        if (plugin == "StudioEQ")
        {
            m.type = ModuleType::EQ;
            const char* f[4] = { "freqlfl", "freqp1l", "freqp2l", "freqhfl" };
            const char* g[4] = { "gainlfl", "gainp1l", "gainp2l", "gainhfl" };
            const char* q[4] = { "qlfl", "qp1l", "qp2l", "qhfl" };
            const char* on[4] = { "on1l", "on2l", "on3l", "on4l" };
            for (size_t b = 0; b < 4; ++b)
            {
                auto& band = m.bands[b];
                band.on = get (p, on[b], 0) > 0.5;
                band.freq = (float) get (p, f[b], 1000);
                band.gainDb = (float) get (p, g[b], 0);
                band.q = (float) get (p, q[b], 1);
                band.kind = b == 0 ? studioLowKind (get (p, "lftype", 0)) : b == 3 ? studioHighKind (get (p, "hftype", 0)) : EqBand::Peak;
                if (band.kind == EqBand::LowCut || band.kind == EqBand::HighCut) band.q = 0.707f;
                if (band.kind == EqBand::Peak && std::abs (band.gainDb) < 0.05f) band.on = false;
            }
            m.outputDb = (float) get (p, "outputl", 0);
        }
        else if (plugin == "EQ")
        {
            m.type = ModuleType::EQ;
            const char* f[4] = { "freqlf", "freqp1", "freqp2", "freqhf" };
            const char* g[4] = { "gainlf", "gainp1", "gainp2", "gainhf" };
            const char* q[4] = { "qlf", "qp1", "qp2", "qhf" };
            const char* on[4] = { "on1", "on2", "on3", "on4" };
            bool any = false;
            for (size_t b = 0; b < 4; ++b)
            {
                auto& band = m.bands[b];
                band.on = get (p, on[b], 0) > 0.5;
                band.freq = (float) get (p, f[b], 1000);
                band.gainDb = (float) get (p, g[b], 0);
                band.q = (float) get (p, q[b], 1);
                band.kind = b == 0 ? lowKind (get (p, "lftype", 0)) : b == 3 ? highKind (get (p, "hftype", 0)) : EqBand::Peak;
                any |= band.on;
            }
            if (! any) return true;   // switched-off channel EQ: nothing to add
        }
        else if (plugin == "Compressor")
        {
            m.type = ModuleType::Compressor;
            m.comp.thresholdDb = (float) get (p, "threshold", -20);
            m.comp.ratio = (float) get (p, "ratio", 2);
            m.comp.attackMs = (float) get (p, "attack", 10);
            m.comp.releaseMs = (float) get (p, "release", 150);
            m.comp.makeupDb = (float) get (p, "makeUp", 0);
            m.comp.kneeDb = get (p, "softknee", 0) > 0.5 ? 6.0f : 0.0f;
            m.mix = 1.0f - (float) get (p, "drymix", 0) / 100.0f;
        }
        else if (plugin == "Tube Compressor" || plugin == "VintageCompressor")
        {
            // fixed-threshold style compressors: input gain drives into them
            const double in = get (p, "inputgain", 6);
            m.type = ModuleType::Compressor;
            m.comp.thresholdDb = (float) (-6.0 - in * 0.9);
            m.comp.ratio = plugin == "Tube Compressor" ? (get (p, "highratio", 0) > 0.5 ? 8.0f : 3.5f)
                                                       : (float) std::pow (2.0, 1.0 + std::clamp (get (p, "ratio", 1), 0.0, 3.0));
            m.comp.attackMs = (float) std::max (0.5, get (p, "attack", 1));
            m.comp.releaseMs = (float) get (p, "release", 300);
            m.comp.makeupDb = (float) (get (p, "outputgain", 0) + in * 0.45);
            m.mix = (float) get (p, "mix", 100) / 100.0f;
            out.modules.push_back (m);
            if (plugin == "Tube Compressor" && get (p, "drive", 0) > 0.1)
            {
                ModuleSettings sat; sat.type = ModuleType::Saturation; sat.label = plugin + " (tube)";
                sat.drive = (float) std::clamp (get (p, "drive", 1) / 6.0, 0.05, 1.0);
                sat.mix = m.mix;
                out.modules.push_back (sat);
            }
            out.approximated.push_back (plugin);
            return true;
        }
        else if (plugin == "DeEsser")
        {
            m.type = ModuleType::DeEsser;
            m.deEss.frequencyHz = (float) std::clamp (get (p, "lowfreq", 6000), 2500.0, 12000.0);
            m.deEss.thresholdDb = get (p, "autothreshold", 0) > 0.5 ? -30.0f : (float) get (p, "threshold", -25);
            m.deEss.maxReductionDb = (float) (4.0 + 10.0 * std::clamp (get (p, "reduction", 0.5), 0.0, 1.0));
        }
        else if (plugin == "RoomWorks" || plugin == "RoomWorks SE")
        {
            m.type = ModuleType::Reverb;
            m.mix = (float) std::clamp (get (p, "mix", 0.2), 0.0, 1.0);
            const double time = get (p, "time", 0.5);
            m.reverb.roomSize = (float) std::clamp (0.45 + 0.53 * time, 0.3, 0.98);
            m.reverb.damping = (float) std::clamp (0.3 + 0.6 * get (p, "highAmount", 0.2), 0.0, 1.0);
            m.reverb.width = (float) std::clamp (get (p, "width", 1.0), 0.0, 1.0);
            m.reverb.preDelayMs = (float) (get (p, "preDelay", 0.2) * 100.0);
            out.approximated.push_back (plugin);
        }
        else if (plugin == "PingPongDelay")
        {
            m.type = ModuleType::Delay;
            m.pingPong = true;
            m.delayMs = (float) get (p, "delay", 375);
            m.delayBeats = get (p, "temposync", 0) > 0.5 ? noteToBeats (get (p, "syncnote", 3)) : 0.0f;
            m.feedback = (float) std::clamp (get (p, "feedback", 30) / 100.0, 0.0, 0.95);
            m.lowCutHz = get (p, "filterLOn", 0) > 0.5 ? (float) get (p, "filterL", 200) : 20.0f;
            m.highCutHz = get (p, "filterHOn", 0) > 0.5 ? (float) get (p, "filterH", 8000) : 18000.0f;
            m.mix = (float) std::clamp (get (p, "mix", 20) / 100.0, 0.0, 1.0);
        }
        else if (plugin == "StereoDelay")
        {
            m.type = ModuleType::Delay;
            m.pingPong = true;
            m.delayMs = (float) get (p, "delay1", 375);
            m.delayBeats = get (p, "temposync1", 0) > 0.5 ? noteToBeats (get (p, "syncnote1", 3)) : 0.0f;
            m.feedback = (float) std::clamp (get (p, "feedback1", 30) / 100.0, 0.0, 0.95);
            m.lowCutHz = get (p, "filterLOn1", 0) > 0.5 ? (float) get (p, "filterL1", 200) : 20.0f;
            m.highCutHz = get (p, "filterHOn1", 0) > 0.5 ? (float) get (p, "filterH1", 8000) : 18000.0f;
            m.mix = (float) std::clamp ((get (p, "mix1", 20) + get (p, "mix2", 0)) / 200.0, 0.0, 1.0);
            out.approximated.push_back (plugin);
        }
        else if (plugin == "Chorus" || plugin == "Phaser" || plugin == "Flanger")
        {
            m.type = ModuleType::Chorus;
            m.mix = (float) std::clamp (get (p, "mix", 30) / 100.0, 0.0, 1.0);
            m.rateHz = (float) std::clamp (get (p, "rate", 0.5), 0.05, 5.0);
            m.depthMs = plugin == "Flanger" ? 1.5f : (float) std::clamp (get (p, "width", 20) / 10.0, 0.5, 8.0);
            m.baseDelayMs = plugin == "Flanger" ? 2.0f : (float) std::clamp (get (p, "delay", 18), 4.0, 40.0);
            if (plugin != "Chorus") out.approximated.push_back (plugin);
        }
        else if (plugin == "DaTube")
        {
            m.type = ModuleType::Saturation;
            m.drive = (float) std::clamp (get (p, "drive", 40) / 100.0, 0.1, 1.0);
            out.approximated.push_back (plugin);
        }
        else if (plugin == "Bitcrusher")
        {
            m.type = ModuleType::Bitcrusher;
            m.bits = (float) get (p, "depth", 8);
            m.downsample = (int) std::max (1.0, get (p, "sampledivider", 2));
            m.mix = (float) std::clamp (get (p, "mix", 60) / 100.0, 0.0, 1.0);
            out.approximated.push_back (plugin);
        }
        else if (plugin == "DualFilter" || plugin == "MorphFilter")
        {
            m.type = ModuleType::Filter;
            if (plugin == "DualFilter")
            {
                const double pos = get (p, "pos", 0);   // < 0 low-pass, > 0 high-pass
                m.filterKind = pos >= 0 ? 1 : 0;
                m.freqHz = (float) (pos >= 0 ? 20.0 * std::pow (1000.0, pos / 100.0) : 20000.0 * std::pow (0.001, -pos / 100.0));
                m.resonance = (float) std::clamp (0.5 + get (p, "reso", 0) / 10.0, 0.5, 4.0);
            }
            else
            {
                // morphing filter: approximated with a resonant low-pass for the "muffled / distant" types
                m.filterKind = 0;
                m.freqHz = (float) std::clamp (get (p, "lofreq", 1500) * 6.0, 400.0, 8000.0);
                m.resonance = (float) std::clamp (0.7 + get (p, "resonance", 0) / 100.0, 0.5, 2.0);
            }
            out.approximated.push_back (plugin);
        }
        else
            return false;

        out.modules.push_back (m);
        return true;
    }
}

ChannelSettings ImportedChain::toChannelSettings() const
{
    ChannelSettings s;
    s.hpfOn = true;
    s.hpfHz = 60.0f;      // safety rumble filter; the chain's own EQ does the shaping
    s.compOn = false;
    s.deEssOn = false;
    s.reverbSend = 0.0f;  // the chain carries its own reverb / delay inserts
    s.delaySend = 0.0f;
    s.inserts = modules;
    s.chainName = name;
    return s;
}

ImportedChain importCubaseTrackPreset (const std::string& text, const std::string& presetName)
{
    ImportedChain out;
    out.name = presetName;
    out.isEffect = presetName.find ("SFX") != std::string::npos;

    if (text.find ("<trackpreset") == std::string::npos)
    {
        out.error = "Not a Cubase track preset";
        return out;
    }

    // only the track's own insert rack (not routing / metadata)
    const size_t rackStart = text.find ("name=\"InsertFolder\"");
    if (rackStart == std::string::npos)
    {
        out.error = "No insert effects in this preset";
        return out;
    }

    const std::string tag = "<string name=\"Plugin Name\" value=\"";
    for (size_t pos = text.find (tag, rackStart); pos != std::string::npos; pos = text.find (tag, pos + tag.size()))
    {
        const std::string plugin = attrValue (text, pos, "value");
        const size_t next = text.find (tag, pos + tag.size());
        const size_t binStart = text.find ("<bin name=\"audioComponent\">", pos);
        Params params;
        if (binStart != std::string::npos && (next == std::string::npos || binStart < next))
        {
            const size_t contentStart = binStart + std::strlen ("<bin name=\"audioComponent\">");
            const size_t binEnd = text.find ("</bin>", contentStart);
            if (binEnd != std::string::npos) params = decodeComponent (text.substr (contentStart, binEnd - contentStart));
        }
        if (plugin == "Panner" || plugin == "Input Filter" || plugin == "Standard Panner") continue;
        if (! convert (plugin, params, out)) out.skipped.push_back (plugin);
    }
    if (out.modules.empty() && out.error.empty()) out.error = "No supported effects found";
    return out;
}

} // namespace spasix
