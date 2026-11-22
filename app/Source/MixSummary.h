#pragma once

#include "AudioEngine.h"

/** Plain-words description of what is on the song right now: per track the chain, AI parts, mastering,
    and what you are hearing. Shown on the Sound and Master pages so you always know what's been added. */
namespace MixSummary
{
    inline bool audible (const spasix::ModuleSettings& m)
    {
        if (m.bypass) return false;
        if (m.type == spasix::ModuleType::EQ)
        {
            for (auto& b : m.bands) if (b.on && (std::abs (b.gainDb) > 0.05f || b.kind == spasix::EqBand::LowCut || b.kind == spasix::EqBand::HighCut)) return true;
            return false;
        }
        return true;
    }

    inline juce::String describe (const spasix::ModuleSettings& m)
    {
        using spasix::ModuleType;
        switch (m.type)
        {
            case ModuleType::EQ:         return "EQ";
            case ModuleType::Compressor: return "compressor";
            case ModuleType::DeEsser:    return "de-esser";
            case ModuleType::Reverb:     return "reverb " + juce::String (juce::roundToInt (m.mix * 100.0f)) + "%";
            case ModuleType::Delay:      return "echo " + juce::String (juce::roundToInt (m.mix * 100.0f)) + "%";
            case ModuleType::Saturation: return "tape warmth";
            case ModuleType::Exciter:    return "air";
            case ModuleType::Doubler:    return "doubler";
            case ModuleType::Chorus:     return "chorus";
            case ModuleType::Filter:     return "filter";
            case ModuleType::DynamicEQ:  return "dynamic EQ";
            case ModuleType::PitchCorrect: return "gentle tuning";
            case ModuleType::Phaser:     return "phaser";
            case ModuleType::Flanger:    return "flanger";
            case ModuleType::Widener:    return "widener";
            case ModuleType::Drive:      return "drive";
            case ModuleType::Gate:       return "gate";
            case ModuleType::Limiter:    return "limiter";
            case ModuleType::Bitcrusher: return "lo-fi";
            case ModuleType::Multiband:  return "multiband";
        }
        return {};
    }

    inline juce::String chain (const std::vector<spasix::ModuleSettings>& rack, const juce::String& name)
    {
        juce::StringArray parts;
        for (auto& m : rack) if (audible (m)) parts.addIfNotAlreadyThere (describe (m));
        if (parts.isEmpty()) return "clean - no effects";
        return (name.isNotEmpty() ? name + "  (" : juce::String ("(")) + parts.joinIntoString (", ") + ")";
    }

    inline juce::String hearing (AudioEngine& e)
    {
        if (e.isFxBypassed()) return "BEFORE - exactly as recorded, no effects";
        return e.isMasterPreview() ? "AFTER + MASTER - as it will be exported" : "AFTER - your presets and effects, not mastered yet";
    }

    inline juce::String text (AudioEngine& e)
    {
        juce::StringArray lines;
        const int sel = e.getSelectedTake();
        if (sel < 0 || sel >= e.getTakes().size()) return "Nothing loaded yet.";
        const auto& take = e.getTakes().getReference (sel);
        for (int t = 0; t < juce::jmin (AudioEngine::maxTracks, take.trackFiles.size()); ++t)
        {
            const auto s = e.getTrackSettings (t);
            const auto rack = s.inserts.empty() ? spasix::toRack (s).inserts : s.inserts;
            lines.add (take.trackNames[t] + ":  " + chain (rack, juce::String (s.chainName)) + (s.mute ? "   [muted]" : ""));
        }
        int bv = 0;
        for (auto& st : e.getStems())
        {
            if (st.group == "vocals") ++bv;
            else if (st.group == "song" || st.group == "import" || st.group == "karaoke") lines.add (st.name + ":  " + chain (st.rack, st.rackName) + (st.mute ? "   [muted]" : ""));
        }
        if (bv > 0) lines.add ("AI backing vocals:  " + juce::String (bv) + " parts");   // older takes only
        const auto m = e.getMasterSettings();
        lines.add ("Mastering:  " + juce::String (spasix::toString (m.target)) + (e.isMasterPreview() ? "  - ON, you're hearing it" : "  - added when you export (press AFTER + MASTER to hear it)"));
        lines.add ("You hear:  " + hearing (e));
        return lines.joinIntoString ("\n");
    }
}
