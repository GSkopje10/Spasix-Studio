#pragma once

#include <JuceHeader.h>
#include "AudioEngine.h"
#include "Library.h"

/** Nothing is exported from a song without a name: every file is filed as "Song name - ... - date".
    ensure() runs `then` straight away for a named song; for "My Song" & co. it asks for the name first,
    renames the song (its folder moves, nothing is lost) and then runs `then`. */
namespace NameSong
{
    inline bool rename (AudioEngine& engine, const juce::String& wanted, juce::String& error)
    {
        const auto name = juce::File::createLegalFileName (wanted.trim());
        if (name.isEmpty() || Library::isUnnamed (name)) { error = "Please give the song a real name (not 'My Song')."; return false; }
        const auto target = Library::songsRoot().getChildFile (name);
        if (target.exists()) { error = "A song called '" + name + "' already exists - pick another name."; return false; }
        Library::songsRoot().createDirectory();
        engine.stop();
        engine.saveMix();
        const auto old = engine.getSongFolder();
        // let go of the song's files first (a temporary empty song), move the folder, open it under its new name
        const auto temp = "SpasiX Temp " + juce::String (juce::Random::getSystemRandom().nextInt (1000000));
        engine.setSongName (temp);
        const bool ok = ! old.exists() || old.moveFileTo (target);
        Library::songsRoot().getChildFile (temp).deleteRecursively();
        engine.setSongName (ok ? name : old.getFileName());
        if (! ok) { error = "Couldn't rename - is a file from this song open in another app?"; return false; }
        engine.syncDryFolder();   // its dry originals are filed now, under the new name
        return true;
    }

    inline void ensure (AudioEngine& engine, std::function<void()> then)
    {
        if (! Library::isUnnamed (engine.getSongName())) { then(); return; }
        auto* w = new juce::AlertWindow ("Name your song first",
                                         "Every export is filed by its song name and date, e.g.\n"
                                         "'Every Day With You - Take 2 - " + Library::dateStamp() + ".wav'.\n\n'" + engine.getSongName()
                                         + "' has no name yet - what is the song called?",
                                         juce::MessageBoxIconType::QuestionIcon);
        w->addTextEditor ("name", "", "Song name:");
        w->addButton ("Name it and export", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([&engine, w, then] (int r)
        {
            if (r != 1) return;
            juce::String err;
            if (rename (engine, w->getTextEditorContents ("name"), err)) then();
            else juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Name your song", err);
        }), true);
    }
}
