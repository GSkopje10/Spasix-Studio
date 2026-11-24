#pragma once

#include <JuceHeader.h>

#if JUCE_WINDOWS
extern "C" __declspec(dllimport) unsigned long __stdcall SetThreadExecutionState (unsigned long);
#endif

/** A studio never lets the screen go dark or the computer sleep while it is open: you play and sing for minutes
    without touching the mouse. Windows: the power manager is told the display is in use (works with every power plan,
    unlike a fake mouse move); the screen saver is off too. Everything returns to normal when SpasiX closes. */
namespace KeepAwake
{
    inline void on()
    {
       #if JUCE_WINDOWS
        SetThreadExecutionState (0x80000000ul /* ES_CONTINUOUS */ | 0x1ul /* ES_SYSTEM_REQUIRED */ | 0x2ul /* ES_DISPLAY_REQUIRED */);
       #endif
        juce::Desktop::setScreenSaverEnabled (false);
    }

    inline void off()
    {
       #if JUCE_WINDOWS
        SetThreadExecutionState (0x80000000ul /* ES_CONTINUOUS */);
       #endif
        juce::Desktop::setScreenSaverEnabled (true);
    }
}
