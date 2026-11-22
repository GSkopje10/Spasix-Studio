#pragma once

#include <JuceHeader.h>
#include "spasix/Modules.h"

/** What every knob does to YOUR song, in plain words with an example - shown when you hover it. */
namespace KnobHelp
{
    inline juce::String forEffect (spasix::ModuleType t, const juce::String& caption)
    {
        using T = spasix::ModuleType;
        const auto c = caption.toLowerCase();
        // ---- the reverb: the room around your voice
        if (t == T::Reverb)
        {
            if (c.startsWith ("amount")) return "How much room you hear around the voice.\nHigher: you sound further away, like singing in a church - big and dreamy on the high notes.\nLower: closer, drier, more intimate - every word in your face.\nExample: 8-12 % for verses, 15-20 % for a big ballad chorus.";
            if (c.startsWith ("size"))   return "How big the room is - how long the echo of the room rings after you stop.\nHigher: a hall or cathedral, the last note floats for seconds.\nLower: a small room, short and tight.\nExample: 50-70 % for a soul ballad; 20-30 % for an upbeat song so the words stay clear.";
            if (c.startsWith ("dark"))   return "How dull or bright the room sounds.\nHigher: a warm, soft room - the reverb sits behind you and never hisses on the 's' sounds.\nLower: a bright, shiny room - more sparkle, but the esses can splash.\nExample: around 50 % keeps your high notes shining without harshness.";
            if (c.startsWith ("distance")) return "How far away the room sounds.\nCloser (low): more early reflections - you sound present, in a real room, right in front.\nFurther (high): only the soft tail - the reverb sits far behind you, dreamy.\nExample: 30-40 % for verses, 50-60 % for a big ballad.";
            if (c.startsWith ("bass"))     return "How long the low body of the reverb lasts compared to the rest.\nLower: a clean, tight reverb - no boom, the guitar stays clear.\nHigher: a big warm hall, more weight under long notes.\nExample: 70-90 % for voice + guitar.";
            if (c.startsWith ("movement")) return "How much the reverb tail gently moves (like a lush hall or a vintage plate).\nHigher: richer, shimmering long notes. Lower: still and natural.\nExample: 40-60 %; above 80 % sounds dreamy / chorused.";
            if (c.startsWith ("low cut"))  return "Keeps rumble out of the reverb so the mix stays clear.\nHigher: thinner, cleaner reverb. Lower: fuller.\nExample: 200-300 Hz for vocals.";
            if (c.startsWith ("pre"))    return "A short gap before the room answers.\nHigher (20-40 ms): your words come out clean first, then the space blooms after them - clarity AND size.\nLower (0-10 ms): the room glues to the voice at once - smoother, but less clear.\nExample: 20 ms keeps every word clear in a big reverb.";
        }
        // ---- the echo / delay
        if (t == T::Delay)
        {
            if (c.startsWith ("time"))     return "How long until the echo repeats your words.\nLonger: a clear 'echo... echo' you can hear on the ends of phrases.\nShorter: a thickening slap, like a vintage record.\nExample: about 1/4 note (e.g. 375 ms at 80 bpm) for ballad throws.";
            if (c.startsWith ("feedback")) return "How many times the echo repeats.\nHigher: the echo keeps going - dreamy, but can blur fast singing and runs.\nLower: one or two repeats - tasteful.\nExample: 20-30 % for ballads.";
            if (c.startsWith ("mix") || c.startsWith ("amount")) return "How loud the echo is compared to your voice.\nHigher: you clearly hear the repeats. Lower: you just feel more space.\nExample: 10-18 % so the echo supports your high notes without covering the next words.";
        }
        // ---- the compressor / leveler: evens out loud and soft
        if (t == T::Compressor || t == T::Limiter)
        {
            if (c.startsWith ("threshold")) return "From what level the compressor starts to hold your voice down.\nLower: it works all the time - every word is even and in front, but too low sounds squashed.\nHigher: it only catches your loudest belts.\nExample: set it so the meter shows 3-6 dB of hold on your loud notes.";
            if (c.startsWith ("ratio"))     return "How strongly the loud parts are held down.\nHigher (6:1+): your belts and soft parts end up almost the same loudness - radio style.\nLower (2:1): gentle and natural, your dynamics breathe.\nExample: 3:1 for a natural soul vocal.";
            if (c.startsWith ("attack"))    return "How fast it grabs a loud note.\nFaster: catches the first hit of every word - smooth, but can dull consonants.\nSlower: lets the start of each word punch through - more energy and clarity.\nExample: 10 ms for vocals, 20-30 ms for strummed guitar.";
            if (c.startsWith ("release"))   return "How fast it lets go after a loud note.\nFaster: lively, but you may hear it 'breathe'. Slower: smooth and steady.\nExample: 100-150 ms suits most of your songs.";
            if (c.startsWith ("makeup"))    return "Turns the voice back up after the compressor took level away.\nHigher: louder, more in front. Example: about half of what the compressor holds down.";
            if (c.startsWith ("mix"))       return "Blends the compressed voice with the natural one (parallel compression).\nHigher: more punch and weight - helps low notes. Lower: more natural.\nExample: 30-40 % for 'Soul Power'.";
        }
        if (t == T::DeEsser)
        {
            if (c.startsWith ("threshold") || c.startsWith ("max")) return "Tames the sharp 's', 'sh' and 't' sounds.\nMore: softer, smoother esses - too much and you sound like you lisp.\nLess: crisper words, but esses can whistle with reverb.\nExample: just enough that 'yes' and 'cross' stop stinging on headphones.";
            if (c.startsWith ("freq")) return "Where your 's' lives. Around 6-8 kHz for most voices; yours sits near 6.5 kHz.";
        }
        if (t == T::EQ || t == T::DynamicEQ)
        {
            if (c.contains ("low cut"))  return "Removes rumble under the voice (desk knocks, breath pops, traffic).\nHigher: cleaner and lighter, but too high makes your low notes thin.\nExample: 80-100 Hz for your voice, 60-80 Hz for the guitar.";
            if (c.contains ("high cut")) return "Takes away hiss and harsh fizz above the instrument.\nLower: softer, darker, more vintage. Example: 16-18 kHz to keep air but lose hiss.";
            if (c.contains ("freq") || c.contains ("band") || c.endsWith ("hz")) return "Which part of the sound this band changes.\n100-250 Hz = body and warmth (too much = muddy).\n300-600 Hz = boxy / cardboard.\n2-5 kHz = clarity of the words.\n8-12 kHz = air and shine.";
            if (c.contains ("gain") || c == "low" || c == "high" || c.contains ("db")) return "How much this band is turned up (+) or down (-).\nExample: -2 to -3 dB around 300-400 Hz removes the 'boxy' laptop / room sound; +2 dB around 10 kHz adds air on your high notes.";
            if (c.contains ("q") || c.contains ("width")) return "How wide the change is. Narrow: surgical, fixes one ringing note. Wide: a gentle, musical tone change.";
        }
        if (t == T::Multiband)
        {
            if (c.contains ("split")) return "Where the bands meet.\nLow / mid split: below it is the 'low' band (body, boom). Example: 150-250 Hz.\nMid / high split: above it is the 'high' band (air, sharpness). Example: 3-5 kHz.";
            if (c.contains ("threshold")) return "From what level this band gets held down - ONLY this band, the rest of the sound stays as it is.\nLower: it works more often. Watch the graph: 2-4 dB on the loud parts is plenty.\nExample: a boomy acoustic guitar - lower the LOW threshold until the boom stops jumping out.";
            if (c.contains ("ratio")) return "How strongly this band is held down when it gets loud.\n2:1 gentle and natural, 4:1 firm. Example: 3:1 on a harsh mid band of a loud singer.";
            if (c.contains ("level")) return "Turns this band up or down after its compressor - like an EQ that only moves the whole band.\nExample: +1.5 dB on HIGH for more air once the harshness is under control.";
        }
        if (t == T::PitchCorrect)
            return "Gentle tuning: nudges long notes to the nearest note, steps aside on runs and slides so your improvisations stay yours.\nHigher speed / amount: more modern, polished (too much = robotic). Lower: natural.";
        if (t == T::Saturation || t == T::Drive || t == T::Exciter)
            return "Adds harmonics - like a warm tape machine or tube amp.\nMore: thicker, warmer, more present on phones; too much = fuzzy.\nLess: clean.\nExample: a little (10-25 %) makes a vocal sound 'expensive'.";
        if (t == T::Chorus || t == T::Doubler || t == T::Widener)
            return "Makes the sound wider by adding a slightly shifted copy.\nMore: big, stereo, like two singers / two guitars. Less: focused in the centre.\nExample: subtle on the guitar, very little on a lead vocal.";
        if (t == T::Gate)
            return "Silences the track between phrases (room noise, guitar bleed, breaths).\nHigher threshold: cleaner gaps, but quiet word endings can be cut. Lower: more natural.";
        if (c.startsWith ("output")) return "The level after this effect. Use it to match the volume when you switch the effect on and off, so you judge the sound, not the loudness.";
        if (c.startsWith ("mix") || c.startsWith ("amount")) return "How much of the effect you hear. 0 % = off, 100 % = only the effect.";
        return "Turn it and press Play - compare with BEFORE / AFTER to hear what it does to your song.";
    }

    inline juce::String forMaster (const juce::String& caption)
    {
        const auto c = caption.toLowerCase();
        if (c.startsWith ("glue"))       return "Gently squeezes the whole song together so voice and guitar feel like one performance.\nHigher: tighter, more 'produced', louder-feeling. Lower: more open and dynamic.\nExample: 30-40 % for an acoustic ballad.";
        if (c.startsWith ("tape"))       return "The warmth of an old tape machine on the whole song.\nHigher: rounder, softer top, vintage. Lower: clean and modern.\nExample: 20-35 % for a warm soul sound.";
        if (c.startsWith ("bright"))     return "Tilts the whole song brighter (+) or darker (-).\n+: more air and shine on phones and earbuds. -: warmer, softer, less harsh.\nExample: +10 to +20 if the song sounds dull; -10 if the guitar strings sound sharp.";
        if (c.startsWith ("low"))        return "The weight of the bottom end of the whole song.\n+: fuller, warmer, bigger on speakers. -: tighter, less boom (good if the guitar pickup is boomy).\nExample: -10 to -20 for a pickup guitar, +10 for a thin laptop recording.";
        if (c.startsWith ("width"))      return "How wide the song sounds in stereo.\nHigher: bigger, more spacious. 100 % = as mixed. Lower: more centred and solid.\nExample: 105-115 % for a ballad.";
        if (c.startsWith ("ceiling"))    return "The highest peak allowed - stops distortion when Spotify / YouTube convert the file.\nExample: -1.0 dB is the safe standard for streaming.";
        if (c.startsWith ("loud"))       return "How loud the finished song is (LUFS).\n-14 = Spotify / YouTube level (they turn louder songs down anyway).\n-9 = very loud and punchy, but less dynamic and more tiring.\nExample: -14 for your ballads.";
        return {};
    }
}
