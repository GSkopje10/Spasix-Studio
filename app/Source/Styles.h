#pragma once

#include <JuceHeader.h>
#include "StudioTheme.h"
#include "spasix/Mastering.h"
#include "spasix/Session.h"

/** Song styles: ONE choice at the start that decides the sound of the whole song -
    the preset the AI puts on your vocal and on your guitar after every take, and how the master is finished.
    Everything can still be changed by hand on the Mix and Master tabs. */
namespace Styles
{
    /** The finish of the whole song (the master). */
    struct MasterTemplate { const char* name; spasix::MasterTarget target; float lufs, ceiling, glue, warmth, bright, low, width; };

    inline const MasterTemplate masterTemplates[] = {
        { "VIP Acoustic - your sound (streaming)",  spasix::MasterTarget::Spotify,     -14.0f, -1.0f, 0.35f, 0.25f,  0.15f, -0.10f, 1.05f },
        { "VIP Warm Ballad",                         spasix::MasterTarget::Spotify,     -14.0f, -1.0f, 0.30f, 0.35f, -0.05f,  0.05f, 1.15f },
        { "VIP Live / Unplugged (natural)",          spasix::MasterTarget::Spotify,     -15.0f, -1.0f, 0.20f, 0.20f,  0.05f, -0.05f, 1.00f },
        { "Pop Radio (bright, wide)",                spasix::MasterTarget::AppleMusic,  -12.0f, -1.0f, 0.60f, 0.20f,  0.25f,  0.15f, 1.25f },
        { "Loud & Punchy (-9 LUFS)",                 spasix::MasterTarget::Custom,       -9.0f, -0.8f, 0.70f, 0.30f,  0.15f,  0.20f, 1.15f },
        { "Clean & Open (gentle, dynamic)",          spasix::MasterTarget::Spotify,     -16.0f, -1.0f, 0.15f, 0.10f,  0.10f,  0.00f, 1.05f },
        { "Social media / phone speakers",           spasix::MasterTarget::SocialMedia, -14.0f, -1.0f, 0.55f, 0.25f,  0.20f, -0.20f, 1.00f },
        { "Dark & Vintage (tape)",                   spasix::MasterTarget::Spotify,     -14.0f, -1.0f, 0.45f, 0.60f, -0.30f,  0.10f, 1.10f },
        { "VIP Studio Soul - modern commercial",     spasix::MasterTarget::Custom,      -11.0f, -1.0f, 0.40f, 0.25f,  0.10f,  0.00f, 1.15f },
    };
    constexpr int studioSoulMaster = 8;
    constexpr int masterTemplateCount = (int) (sizeof (masterTemplates) / sizeof (masterTemplates[0]));

    inline void applyTemplate (spasix::MasterSettings& s, int index)
    {
        const auto& t = masterTemplates[juce::jlimit (0, masterTemplateCount - 1, index)];
        s.target = t.target; s.customLufs = t.lufs; s.ceilingDb = t.ceiling; s.glue = t.glue; s.warmth = t.warmth;
        s.brightness = t.bright; s.lowEnd = t.low; s.width = t.width;
    }

    struct Style
    {
        const char* name;
        const char* blurb;
        const char* vocal;    // the vocal preset the AI uses
        const char* guitar;   // the guitar preset the AI uses
        int master;           // index into masterTemplates
        juce::uint32 colour;
    };

    inline const Style styles[] = {
        { "Warm Ballad",       "Your favourite: depth, reverb and echo that bloom on the high notes",           "VIP Vocal - Warm Ballad",          "VIP Guitar - Warm Ballad",  1, 0xffc8913a },
        { "Soul Power",        "Big chest and help for the low notes - for strong, belted songs",               "VIP Tenor - Soul Power",           "VIP Guitar - Real Acoustic", 0, 0xffe0457b },
        { "Modern Shine",      "Today's radio vocal: gentle tuning, shine and wide echoes",                      "VIP Modern - Soul Shine",          "VIP Guitar - Bright Strum",  3, 0xff8b5cf6 },
        { "Big Room Ballad",   "A ballad in a big hall: long reverb, throws on the last words",                  "VIP Modern - Big Room Ballad",     "VIP Guitar - Warm Ballad",  1, 0xff3b82f6 },
        { "Warm Ballad + Echo","Your Warm Ballad with a soft ping-pong echo on the phrases",                     "VIP Modern - Warm Ballad + Echo",  "VIP Guitar - Warm Ballad",  1, 0xffd4a537 },
        { "Live & Unplugged",  "Natural and honest, like you're in the room - little processing",               "VIP Vocal - Natural Depth",        "VIP Guitar - Real Acoustic", 2, 0xff2fb67c },
        { "Intimate",          "Close, soft and breathy - for quiet, personal songs",                            "VIP Vocal - Intimate",             "VIP Guitar - Warm Ballad",  5, 0xff21b5b0 },
        { "Pop / Social",      "Bright and loud enough for phones, Reels and TikTok",                            "VIP Vocal - Clear Pop",            "VIP Guitar - Bright Strum",  6, 0xfff08c2e },
        { "Studio Soul (your sound)", "Modern commercial: your voice up front, dense and bright, gently tuned, a close plate - no echo",
                                                                                                            "VIP Vocal - Modern Commercial", "VIP Guitar - Pickup Natural Depth", 8, 0xffe8735a },
    };
    constexpr int styleCount = (int) (sizeof (styles) / sizeof (styles[0]));

    constexpr int studioSoulStyle = 8;
    /** -1 = none chosen (the AI decides by itself). */
    inline int current()            { auto* p = Theme::settings(); return p == nullptr ? -1 : juce::jlimit (-1, styleCount - 1, p->getIntValue ("songStyle", -1)); }
    inline juce::String currentName() { const int i = current(); return i >= 0 ? juce::String (styles[i].name) : juce::String ("AI decides"); }

    /** The style becomes the AI's choice for every new take (vocal + guitar presets, the master finish). */
    inline void choose (int index)
    {
        auto* p = Theme::settings();
        if (p == nullptr) return;
        p->setValue ("songStyle", index);
        if (index >= 0)
        {
            const auto& st = styles[index];
            Theme::setFavouritePreset ((int) spasix::SourceType::Vocal, st.vocal);
            Theme::setFavouritePreset ((int) spasix::SourceType::AcousticGuitarDI, st.guitar);
            Theme::setFavouritePreset ((int) spasix::SourceType::AcousticGuitarMic, st.guitar);
        }
        else
        {
            for (auto s : { spasix::SourceType::Vocal, spasix::SourceType::AcousticGuitarDI, spasix::SourceType::AcousticGuitarMic })
                p->removeValue ("favPreset" + juce::String ((int) s));
        }
        p->saveIfNeeded();
    }
}
