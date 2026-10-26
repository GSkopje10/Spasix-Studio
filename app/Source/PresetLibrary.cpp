#include "PresetLibrary.h"

namespace PresetLibrary
{
    static std::vector<Entry>& store()
    {
        static std::vector<Entry> entries;
        return entries;
    }

    static bool loaded = false;

    juce::File folder()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("SpasiX Studio").getChildFile ("Presets").getChildFile ("Cubase");
    }

    void reload()
    {
        auto& entries = store();
        entries.clear();
        auto files = folder().findChildFiles (juce::File::findFiles, false, "*.trackpreset");
        files.sort();
        for (auto& f : files)
        {
            const auto chain = spasix::importCubaseTrackPreset (f.loadFileAsString().toStdString(),
                                                                f.getFileNameWithoutExtension().toStdString());
            if (! chain.error.empty()) continue;
            Entry e;
            e.name = f.getFileNameWithoutExtension();
            e.isEffect = chain.isEffect;
            e.group = chain.isEffect ? "Effects" : "Cubase";
            e.settings = chain.toChannelSettings();
            e.description = juce::String ((int) chain.modules.size()) + " effects";
            entries.push_back (e);
        }
        loaded = true;
    }

    const std::vector<Entry>& imported()
    {
        if (! loaded) reload();
        return store();
    }

    juce::String importFiles (const juce::Array<juce::File>& files)
    {
        folder().createDirectory();
        int ok = 0;
        juce::StringArray problems, approximated;
        for (auto& f : files)
        {
            const auto chain = spasix::importCubaseTrackPreset (f.loadFileAsString().toStdString(), f.getFileNameWithoutExtension().toStdString());
            if (! chain.error.empty()) { problems.add (f.getFileName() + ": " + juce::String (chain.error)); continue; }
            f.copyFileTo (folder().getChildFile (f.getFileName()));
            ++ok;
            for (auto& a : chain.approximated) approximated.addIfNotAlreadyThere (juce::String (a));
            for (auto& sk : chain.skipped) problems.addIfNotAlreadyThere ("Not recreated yet: " + juce::String (sk));
        }
        reload();
        juce::String msg;
        msg << ok << " preset" << (ok == 1 ? "" : "s") << " imported.";
        if (! approximated.isEmpty()) msg << "\n\nRecreated closely with SpasiX effects: " << approximated.joinIntoString (", ") << ".";
        if (! problems.isEmpty()) msg << "\n\n" << problems.joinIntoString ("\n");
        return msg;
    }

    bool acceptsImportedChains (spasix::SourceType s)
    {
        return s == spasix::SourceType::Vocal || s == spasix::SourceType::OneMicCombined || s == spasix::SourceType::PhoneOrLaptopMic;
    }

    std::vector<Entry> forSource (spasix::SourceType source)
    {
        std::vector<Entry> out;
        for (auto* p : spasix::presetsFor (source))
            out.push_back ({ juce::String (p->name), "SpasiX", juce::String (p->description), p->settings, false });
        if (acceptsImportedChains (source))
            for (auto& e : imported()) out.push_back (e);
        return out;
    }
}
