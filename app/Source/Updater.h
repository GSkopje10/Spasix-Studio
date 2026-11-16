#pragma once

#include <JuceHeader.h>

/** Keeps SpasiX up to date in place: no new folder for every version.
    Checks the newest release on GitHub, downloads it, and replaces the app files after SpasiX closes,
    then starts the new version. Songs, presets and settings live outside the app folder, so they stay. */
namespace Updater
{
    inline constexpr const char* releasesApi = "https://api.github.com/repos/GSkopje10/Spasix-Studio/releases/latest";

    /** This build's number (vX.Y.N on the Releases page); 0 for a local build, which never updates itself. */
    inline int thisBuild()
    {
       #ifdef SPASIX_BUILD_NUMBER
        return SPASIX_BUILD_NUMBER;
       #else
        return 0;
       #endif
    }

    /** "v0.3.31" - the same name as on the Releases page; "test build" for a local build. */
    inline juce::String versionText() { return thisBuild() > 0 ? "v0.3." + juce::String (thisBuild()) : juce::String ("test build"); }

    struct Release { int build = 0; juce::String tag, zipUrl, setupUrl, notes; };

    /** Blocking: call from a background thread. */
    inline Release latest()
    {
        Release r;
        // GitHub's API refuses requests without a User-Agent
        auto stream = juce::URL (releasesApi).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                     .withExtraHeaders ("User-Agent: SpasiX-Studio\r\nAccept: application/vnd.github+json")
                                                                     .withConnectionTimeoutMs (15000));
        const auto text = stream != nullptr ? stream->readEntireStreamAsString() : juce::String();
        const auto json = juce::JSON::parse (text);
        if (! json.isObject()) return r;
        r.tag = json["tag_name"].toString();
        r.build = r.tag.fromLastOccurrenceOf (".", false, false).getIntValue();
        r.notes = json["body"].toString().fromFirstOccurrenceOf ("Changes:", false, false).trim();
        if (auto* assets = json["assets"].getArray())
            for (auto& a : *assets)
            {
                const auto name = a["name"].toString();
                if (name.endsWithIgnoreCase ("-Setup.exe") && r.setupUrl.isEmpty()) r.setupUrl = a["browser_download_url"].toString();
                if (name.endsWithIgnoreCase (".zip") && r.zipUrl.isEmpty())        r.zipUrl = a["browser_download_url"].toString();
            }
        return r;
    }

    inline bool isNewer (const Release& r) { return thisBuild() > 0 && r.build > thisBuild() && (r.zipUrl.isNotEmpty() || r.setupUrl.isNotEmpty()); }

    /** Blocking: downloads and unpacks the new version, writes the swap script.
        Returns an error, or empty when ready - then quit SpasiX and the script finishes the job. */
    inline juce::String prepare (const Release& r, std::function<void (float)> progress)
    {
        const auto work = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SpasiX-update");
        work.deleteRecursively();
        work.createDirectory();
        const bool viaInstaller = r.setupUrl.isNotEmpty();
        const auto zip = work.getChildFile (viaInstaller ? "SpasiX-Studio-Setup.exe" : "SpasiX-Studio-Windows.zip");

        auto stream = juce::URL (viaInstaller ? r.setupUrl : r.zipUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                                 .withConnectionTimeoutMs (15000).withNumRedirectsToFollow (8));
        if (stream == nullptr) return "Couldn't reach GitHub to download the update.";
        {
            juce::FileOutputStream out (zip);
            if (! out.openedOk()) return "Couldn't save the download.";
            const auto total = stream->getTotalLength();
            juce::HeapBlock<char> buf (1 << 16);
            long long got = 0;
            for (;;)
            {
                const int n = stream->read (buf.get(), 1 << 16);
                if (n <= 0) break;
                out.write (buf.get(), (size_t) n);
                got += n;
                if (progress && total > 0) progress ((float) got / (float) total * 0.8f);
            }
            out.flush();
            if (got < 1000000) return "The download was incomplete - try again later.";
            if (total > 0 && got < total) return "The download was interrupted - try again.";
        }

        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        if (viaInstaller)
        {
            // the installer replaces the app in place (silently, no questions) and SpasiX opens again
            const bool installed = exe.getParentDirectory().getChildFile ("unins000.exe").existsAsFile();
            const auto target = installed ? exe
                              : juce::File (juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getFullPathName())).getChildFile ("Programs").getChildFile ("SpasiX Studio").getChildFile (exe.getFileName());
            const auto bat = work.getChildFile ("update.bat");
            juce::String s;
            s << "@echo off\r\n"
              << "title Updating SpasiX Studio\r\n"
              << "echo Updating SpasiX Studio - one moment...\r\n"
              << ":wait\r\n"
              << "tasklist /FI \"IMAGENAME eq " << exe.getFileName() << "\" 2>NUL | find /I \"" << exe.getFileName() << "\" >NUL\r\n"
              << "if not errorlevel 1 (timeout /t 1 /nobreak >NUL & goto wait)\r\n"
              << "\"" << zip.getFullPathName() << "\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS\r\n"
              << "start \"\" \"" << target.getFullPathName() << "\"\r\n";
            if (! bat.replaceWithText (s)) return "Couldn't write the update script.";
            if (progress) progress (1.0f);
            return {};
        }

        const auto unpacked = work.getChildFile ("new");
        juce::ZipFile zf (zip);
        if (zf.getNumEntries() == 0 || zf.uncompressTo (unpacked).failed()) return "Couldn't unpack the update.";
        if (progress) progress (0.95f);

        // the app can't overwrite itself while running: a tiny script waits for SpasiX to close, copies, restarts
        const auto appDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        const auto exeName = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFileName();
        const auto bat = work.getChildFile ("update.bat");
        juce::String s;
        s << "@echo off\r\n"
          << "title Updating SpasiX Studio\r\n"
          << "echo Updating SpasiX Studio - one moment...\r\n"
          << ":wait\r\n"
          << "tasklist /FI \"IMAGENAME eq " << exeName << "\" 2>NUL | find /I \"" << exeName << "\" >NUL\r\n"
          << "if not errorlevel 1 (timeout /t 1 /nobreak >NUL & goto wait)\r\n"
          << "xcopy /E /Y /Q /I \"" << unpacked.getFullPathName() << "\\*\" \"" << appDir.getFullPathName() << "\\\" >NUL\r\n"
          << "start \"\" \"" << appDir.getChildFile (exeName).getFullPathName() << "\"\r\n";
        if (! bat.replaceWithText (s)) return "Couldn't write the update script.";
        if (progress) progress (1.0f);
        return {};
    }

    /** Starts the swap script; quit SpasiX right after. */
    inline bool launchSwap()
    {
        const auto bat = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SpasiX-update").getChildFile ("update.bat");
        return bat.existsAsFile() && bat.startAsProcess();
    }
}
