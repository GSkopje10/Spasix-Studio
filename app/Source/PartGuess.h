#pragma once

#include <JuceHeader.h>

/** What a recording is, from its file name - every kind of part a band records.
    Used when importing: SpasiX guesses, you confirm in one dropdown. */
namespace PartGuess
{
    inline juce::StringArray names()
    {
        return { "Lead Vocal", "Backing Vocal", "Guitar", "Electric Guitar", "Bass", "Drums", "Keys", "Horns", "Instrument", "Backing / beat", "Full song (stereo)" };
    }

    inline juce::String fromName (const juce::File& f)
    {
        const auto n = " " + f.getFileNameWithoutExtension().toLowerCase().replaceCharacters ("_-.()[]", "       ") + " ";
        auto has = [&n] (std::initializer_list<const char*> words) { for (auto* w : words) if (n.contains (w)) return true; return false; };
        const bool vocal = has ({ "vox", "vocal", "voice", "lead", "sing" });
        const bool guitar = has ({ "gtr", "guitar" });
        if (has ({ "master", "production", "with effects", "final" }) || (vocal && guitar && ! n.contains ("dry"))) return "Full song (stereo)";
        if (has ({ "backing vocal", "backing vox", " bv ", " bvs ", "harmony", "harmonies", "choir", "double", "adlib" })) return "Backing Vocal";
        if (vocal && ! guitar) return "Lead Vocal";
        if (has ({ "bass" })) return "Bass";
        if (has ({ "drum", "kick", "snare", "overhead", " oh ", "hihat", "hi hat", " tom", "perc", "cajon", "shaker" })) return "Drums";
        if (guitar && has ({ "electric", " e gtr", "egtr", " amp", "dist" })) return "Electric Guitar";
        if (guitar || has ({ "acoustic" })) return "Guitar";
        if (has ({ "piano", "keys", " key ", "synth", "organ", "rhodes", " pad ", "wurli" })) return "Keys";
        if (has ({ "sax", "trumpet", "horn", "brass", "trombone", "flute", "clarinet" })) return "Horns";
        if (has ({ "beat", "instrumental", "backing", "karaoke", "playback" })) return "Backing / beat";
        if (has ({ "mix", "song" })) return "Full song (stereo)";
        return "Instrument";
    }
}
