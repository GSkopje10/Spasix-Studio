#pragma once

#include <JuceHeader.h>

#include "spasix/ChannelStrip.h"
#include "spasix/Mastering.h"
#include "spasix/Session.h"

/** JSON (juce::var) conversion for everything a song remembers: session, track chains, master. */
namespace SettingsIO
{
    using juce::var;

    inline var obj() { return var (new juce::DynamicObject()); }
    inline void set (var& o, const char* k, const var& v) { o.getDynamicObject()->setProperty (k, v); }
    inline float f (const var& o, const char* k, float def) { return o.hasProperty (k) ? (float) (double) o[k] : def; }
    inline int   i (const var& o, const char* k, int def)   { return o.hasProperty (k) ? (int) o[k] : def; }
    inline bool  b (const var& o, const char* k, bool def)  { return o.hasProperty (k) ? (bool) o[k] : def; }

    inline var toVar (const spasix::ModuleSettings& m)
    {
        auto o = obj();
        set (o, "type", (int) m.type); set (o, "bypass", m.bypass); set (o, "mix", m.mix); set (o, "out", m.outputDb);
        juce::Array<var> bands;
        for (auto& band : m.bands)
        {
            auto bo = obj();
            set (bo, "on", band.on); set (bo, "kind", (int) band.kind); set (bo, "freq", band.freq); set (bo, "gain", band.gainDb); set (bo, "q", band.q); set (bo, "slope", band.slope);
            bands.add (bo);
        }
        set (o, "bands", bands);
        set (o, "cThr", m.comp.thresholdDb); set (o, "cRatio", m.comp.ratio); set (o, "cKnee", m.comp.kneeDb);
        set (o, "cAtt", m.comp.attackMs); set (o, "cRel", m.comp.releaseMs); set (o, "cMake", m.comp.makeupDb);
        set (o, "dsFreq", m.deEss.frequencyHz); set (o, "dsThr", m.deEss.thresholdDb); set (o, "dsMax", m.deEss.maxReductionDb);
        set (o, "rvSize", m.reverb.roomSize); set (o, "rvDamp", m.reverb.damping); set (o, "rvWidth", m.reverb.width);
        set (o, "rvPre", m.reverb.preDelayMs); set (o, "rvLow", m.reverb.lowCutHz); set (o, "rvHigh", m.reverb.highCutHz);
        set (o, "rvBass", m.reverb.bassDecay); set (o, "rvDist", m.reverb.distance); set (o, "rvMove", m.reverb.movement);
        set (o, "dMs", m.delayMs); set (o, "dBeats", m.delayBeats); set (o, "fb", m.feedback);
        set (o, "lowCut", m.lowCutHz); set (o, "highCut", m.highCutHz); set (o, "ping", m.pingPong); set (o, "duck", m.duckDb);
        set (o, "rate", m.rateHz); set (o, "depth", m.depthMs); set (o, "base", m.baseDelayMs);
        set (o, "drive", m.drive); set (o, "freq", m.freqHz); set (o, "reso", m.resonance); set (o, "fKind", m.filterKind);
        set (o, "bits", m.bits); set (o, "down", m.downsample); set (o, "label", juce::String (m.label));
        set (o, "gThr", m.gate.thresholdDb); set (o, "gRange", m.gate.rangeDb); set (o, "ceil", m.ceilingDb); set (o, "width", m.width);
        set (o, "listen", m.listen); set (o, "mbLo", m.mbLowHz); set (o, "mbHi", m.mbHighHz);
        for (int k = 0; k < 3; ++k)
        {
            const juce::String p = "mb" + juce::String (k);
            set (o, (p + "Thr").toRawUTF8(), m.mb[(size_t) k].thresholdDb); set (o, (p + "Ratio").toRawUTF8(), m.mb[(size_t) k].ratio);
            set (o, (p + "Att").toRawUTF8(), m.mb[(size_t) k].attackMs); set (o, (p + "Rel").toRawUTF8(), m.mb[(size_t) k].releaseMs);
            set (o, (p + "Gain").toRawUTF8(), m.mbGainDb[(size_t) k]);
        }
        set (o, "tKey", m.tuneKey); set (o, "tScale", m.tuneScale); set (o, "tSpeed", m.tuneSpeed); set (o, "tAmount", m.tuneAmount);
        return o;
    }

    inline spasix::ModuleSettings moduleFromVar (const var& o)
    {
        spasix::ModuleSettings m;
        m.type = (spasix::ModuleType) i (o, "type", 0); m.bypass = b (o, "bypass", false); m.mix = f (o, "mix", 1); m.outputDb = f (o, "out", 0);
        if (auto* arr = o["bands"].getArray())
            for (int k = 0; k < juce::jmin (spasix::maxEqBands, arr->size()); ++k)
            {
                const var& bo = arr->getReference (k);
                auto& band = m.bands[(size_t) k];
                band.on = b (bo, "on", false); band.kind = (spasix::EqBand::Kind) i (bo, "kind", 2);
                band.freq = f (bo, "freq", 1000); band.gainDb = f (bo, "gain", 0); band.q = f (bo, "q", 1); band.slope = i (bo, "slope", 1);
            }
        m.comp = { f (o, "cThr", -18), f (o, "cRatio", 3), f (o, "cKnee", 6), f (o, "cAtt", 10), f (o, "cRel", 120), f (o, "cMake", 0) };
        m.deEss = { f (o, "dsFreq", 6500), f (o, "dsThr", -30), f (o, "dsMax", 8) };
        m.reverb.roomSize = f (o, "rvSize", 0.7f); m.reverb.damping = f (o, "rvDamp", 0.45f); m.reverb.width = f (o, "rvWidth", 1);
        m.reverb.preDelayMs = f (o, "rvPre", 25); m.reverb.lowCutHz = f (o, "rvLow", 220); m.reverb.highCutHz = f (o, "rvHigh", 9000);
        m.reverb.bassDecay = f (o, "rvBass", 0.8f); m.reverb.distance = f (o, "rvDist", 0.4f); m.reverb.movement = f (o, "rvMove", 0.5f);
        m.delayMs = f (o, "dMs", 375); m.delayBeats = f (o, "dBeats", 0); m.feedback = f (o, "fb", 0.3f);
        m.lowCutHz = f (o, "lowCut", 200); m.highCutHz = f (o, "highCut", 6000); m.pingPong = b (o, "ping", true); m.duckDb = f (o, "duck", 0);
        m.rateHz = f (o, "rate", 0.6f); m.depthMs = f (o, "depth", 3); m.baseDelayMs = f (o, "base", 18);
        m.drive = f (o, "drive", 0.3f); m.freqHz = f (o, "freq", 3500); m.resonance = f (o, "reso", 0.7f); m.filterKind = i (o, "fKind", 0);
        m.gate.thresholdDb = f (o, "gThr", -50); m.gate.rangeDb = f (o, "gRange", 18); m.ceilingDb = f (o, "ceil", -1); m.width = f (o, "width", 1.5f);
        m.tuneKey = i (o, "tKey", -1); m.tuneScale = i (o, "tScale", 0); m.tuneSpeed = f (o, "tSpeed", 0.6f); m.tuneAmount = f (o, "tAmount", 0.6f);
        m.bits = f (o, "bits", 8); m.downsample = i (o, "down", 2); m.label = o["label"].toString().toStdString();
        m.listen = b (o, "listen", false); m.mbLowHz = f (o, "mbLo", 200); m.mbHighHz = f (o, "mbHi", 3000);
        for (int k = 0; k < 3; ++k)
        {
            const juce::String p = "mb" + juce::String (k);
            auto& c = m.mb[(size_t) k];
            c.thresholdDb = f (o, (p + "Thr").toRawUTF8(), c.thresholdDb); c.ratio = f (o, (p + "Ratio").toRawUTF8(), c.ratio);
            c.attackMs = f (o, (p + "Att").toRawUTF8(), c.attackMs); c.releaseMs = f (o, (p + "Rel").toRawUTF8(), c.releaseMs);
            m.mbGainDb[(size_t) k] = f (o, (p + "Gain").toRawUTF8(), 0);
        }
        return m;
    }

    inline var toVar (const spasix::ChannelSettings& s)
    {
        auto o = obj();
        set (o, "in", s.inputGainDb); set (o, "hpfOn", s.hpfOn); set (o, "hpf", s.hpfHz);
        set (o, "gateOn", s.gateOn); set (o, "gThr", s.gate.thresholdDb); set (o, "gRange", s.gate.rangeDb);
        set (o, "amp", (int) s.amp); set (o, "drive", s.ampDrive); set (o, "tone", s.ampTone); set (o, "body", s.acousticBody);
        set (o, "low", s.lowDb); set (o, "lowHz", s.lowHz); set (o, "mud", s.mudDb); set (o, "mudHz", s.mudHz);
        set (o, "pres", s.presenceDb); set (o, "presHz", s.presenceHz); set (o, "air", s.airDb); set (o, "airHz", s.airHz);
        set (o, "dsOn", s.deEssOn); set (o, "dsFreq", s.deEss.frequencyHz); set (o, "dsThr", s.deEss.thresholdDb); set (o, "dsMax", s.deEss.maxReductionDb);
        set (o, "cOn", s.compOn); set (o, "cThr", s.comp.thresholdDb); set (o, "cRatio", s.comp.ratio); set (o, "cAtt", s.comp.attackMs);
        set (o, "cRel", s.comp.releaseMs); set (o, "cMake", s.comp.makeupDb); set (o, "c2On", s.comp2On);
        set (o, "warmth", s.warmth); set (o, "dlySend", s.delaySend); set (o, "dlyMs", s.delay.timeMs); set (o, "dlyFb", s.delay.feedback);
        set (o, "dlyPing", s.delay.pingPong); set (o, "rvSend", s.reverbSend); set (o, "rvSize", s.reverb.roomSize);
        set (o, "rvDamp", s.reverb.damping); set (o, "rvPre", s.reverb.preDelayMs);
        set (o, "exciter", s.exciter); set (o, "doubler", s.doubler);
        juce::Array<var> ins;
        for (auto& m : s.inserts) ins.add (toVar (m));
        set (o, "inserts", ins); set (o, "chain", juce::String (s.chainName));
        set (o, "pan", s.pan); set (o, "fader", s.faderDb); set (o, "mute", s.mute);
        set (o, "room", s.roomSend); set (o, "bus", s.busGroup);
        return o;
    }

    inline spasix::ChannelSettings channelFromVar (const var& o)
    {
        spasix::ChannelSettings s;
        s.inputGainDb = f (o, "in", 0); s.hpfOn = b (o, "hpfOn", true); s.hpfHz = f (o, "hpf", 80);
        s.gateOn = b (o, "gateOn", false); s.gate.thresholdDb = f (o, "gThr", -50); s.gate.rangeDb = f (o, "gRange", 18);
        s.amp = (spasix::AmpModel) i (o, "amp", 0); s.ampDrive = f (o, "drive", 0.4f); s.ampTone = f (o, "tone", 0.5f); s.acousticBody = f (o, "body", 0);
        s.lowDb = f (o, "low", 0); s.lowHz = f (o, "lowHz", 120); s.mudDb = f (o, "mud", 0); s.mudHz = f (o, "mudHz", 300);
        s.presenceDb = f (o, "pres", 0); s.presenceHz = f (o, "presHz", 3500); s.airDb = f (o, "air", 0); s.airHz = f (o, "airHz", 11000);
        s.deEssOn = b (o, "dsOn", false); s.deEss = { f (o, "dsFreq", 6500), f (o, "dsThr", -30), f (o, "dsMax", 8) };
        s.compOn = b (o, "cOn", true); s.comp.thresholdDb = f (o, "cThr", -18); s.comp.ratio = f (o, "cRatio", 3);
        s.comp.attackMs = f (o, "cAtt", 10); s.comp.releaseMs = f (o, "cRel", 120); s.comp.makeupDb = f (o, "cMake", 0); s.comp2On = b (o, "c2On", false);
        s.warmth = f (o, "warmth", 0); s.delaySend = f (o, "dlySend", 0); s.delay.timeMs = f (o, "dlyMs", 375); s.delay.feedback = f (o, "dlyFb", 0.3f);
        s.delay.pingPong = b (o, "dlyPing", true); s.reverbSend = f (o, "rvSend", 0); s.reverb.roomSize = f (o, "rvSize", 0.7f);
        s.reverb.damping = f (o, "rvDamp", 0.45f); s.reverb.preDelayMs = f (o, "rvPre", 25);
        s.exciter = f (o, "exciter", 0); s.doubler = f (o, "doubler", 0);
        if (auto* arr = o["inserts"].getArray()) for (auto& m : *arr) s.inserts.push_back (moduleFromVar (m));
        s.chainName = o["chain"].toString().toStdString();
        s.pan = f (o, "pan", 0); s.faderDb = f (o, "fader", 0); s.mute = b (o, "mute", false);
        s.roomSend = f (o, "room", 0); s.busGroup = (int) f (o, "bus", -1);
        return s;
    }

    inline var toVar (const spasix::SessionSetup& s)
    {
        auto o = obj();
        set (o, "mode", (int) s.mode); set (o, "bpm", s.bpm); set (o, "bpb", s.beatsPerBar); set (o, "bleed", s.bleedCancel);
        set (o, "backing", juce::String (s.backingTrack)); set (o, "backingGain", s.backingGainDb);
        juce::Array<var> tracks;
        for (auto& t : s.tracks)
        {
            auto to = obj();
            set (to, "name", juce::String (t.name)); set (to, "input", t.inputChannel); set (to, "source", (int) t.source); set (to, "ref", t.isBleedReference); set (to, "colour", (juce::int64) t.colour);
            tracks.add (to);
        }
        set (o, "tracks", tracks);
        return o;
    }

    inline spasix::SessionSetup sessionFromVar (const var& o)
    {
        spasix::SessionSetup s;
        s.mode = (spasix::RecordingMode) i (o, "mode", 0); s.bpm = f (o, "bpm", 0); s.beatsPerBar = i (o, "bpb", 4); s.bleedCancel = b (o, "bleed", false);
        s.backingTrack = o["backing"].toString().toStdString(); s.backingGainDb = f (o, "backingGain", -6);
        if (auto* arr = o["tracks"].getArray())
            for (auto& to : *arr)
                s.tracks.push_back ({ to["name"].toString().toStdString(), i (to, "input", 0), (spasix::SourceType) i (to, "source", 0), b (to, "ref", false),
                                      (unsigned int) (juce::int64) to.getProperty ("colour", 0) });
        if (s.tracks.empty()) s = spasix::SessionSetup::defaultsFor (s.mode);
        return s;
    }

    inline var toVar (const spasix::MasterSettings& m)
    {
        auto o = obj();
        set (o, "target", (int) m.target); set (o, "custom", m.customLufs); set (o, "ceiling", m.ceilingDb); set (o, "glue", m.glue);
        set (o, "warmth", m.warmth); set (o, "bright", m.brightness); set (o, "low", m.lowEnd); set (o, "width", m.width);
        set (o, "lowMid", m.lowMid); set (o, "presence", m.presence);
        set (o, "wLow", m.bandWidth[0]); set (o, "wMid", m.bandWidth[1]); set (o, "wHigh", m.bandWidth[2]);
        return o;
    }

    inline spasix::MasterSettings masterFromVar (const var& o)
    {
        spasix::MasterSettings m;
        m.target = (spasix::MasterTarget) i (o, "target", 0); m.customLufs = f (o, "custom", -14); m.ceilingDb = f (o, "ceiling", -1);
        m.glue = f (o, "glue", 0.5f); m.warmth = f (o, "warmth", 0.2f); m.brightness = f (o, "bright", 0); m.lowEnd = f (o, "low", 0); m.width = f (o, "width", 1.1f);
        m.lowMid = f (o, "lowMid", 0); m.presence = f (o, "presence", 0);
        m.bandWidth = { f (o, "wLow", 1), f (o, "wMid", 1), f (o, "wHigh", 1) };
        return m;
    }
}
