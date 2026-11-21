#include "VideoTools.h"

namespace VideoTools
{
    static const juce::StringArray& extensions()
    {
        static const juce::StringArray e { ".mp4", ".mov", ".mkv", ".avi", ".webm", ".m4v", ".wmv", ".3gp" };
        return e;
    }

    bool isVideo (const juce::File& f) { return extensions().contains (f.getFileExtension().toLowerCase()); }

    juce::String videoWildcard()
    {
        juce::StringArray w;
        for (auto& e : extensions()) w.add ("*" + e);
        return w.joinIntoString (";");
    }

    juce::File ffmpeg()
    {
       #if JUCE_WINDOWS
        const juce::String exe = "ffmpeg.exe";
       #else
        const juce::String exe = "ffmpeg";
       #endif
        const auto appDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        for (auto f : { appDir.getChildFile (exe), appDir.getChildFile ("ffmpeg").getChildFile (exe),
                        appDir.getChildFile ("ffmpeg").getChildFile ("bin").getChildFile (exe) })
            if (f.existsAsFile()) return f;

        for (auto& dir : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                                                        juce::File::getSeparatorChar() == (juce::juce_wchar) 92 ? ";" : ":", {}))
            if (dir.isNotEmpty())
            {
                auto f = juce::File (dir.unquoted()).getChildFile (exe);
                if (f.existsAsFile()) return f;
            }
        return appDir.getChildFile (exe);
    }

    bool available() { return ffmpeg().existsAsFile(); }

    static juce::String run (juce::StringArray args, int timeoutMs)
    {
        const auto exe = ffmpeg();
        if (! exe.existsAsFile())
            return "The video helper (ffmpeg.exe) is missing. It comes in the SpasiX download zip - keep it in the same folder as SpasiX Studio.exe.";
        args.insert (0, exe.getFullPathName());
        juce::ChildProcess p;
        if (! p.start (args, juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut))
            return "Could not start ffmpeg.";
        // ffmpeg writes progress to stderr; read it as we go so its pipe never fills up
        juce::String log;
        const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
        while (p.isRunning())
        {
            char buf[4096];
            const int n = p.readProcessOutput (buf, sizeof (buf));
            if (n > 0) log += juce::String (juce::CharPointer_UTF8 (buf), (size_t) n);
            else juce::Thread::sleep (20);
            if (juce::Time::getMillisecondCounter() > until) { p.kill(); return "ffmpeg took too long and was stopped."; }
            if (log.length() > 200000) log = log.getLastCharacters (20000);
        }
        log += p.readAllProcessOutput();
        if (p.getExitCode() != 0)
        {
            auto lines = juce::StringArray::fromLines (log.trim());
            lines.removeEmptyStrings();
            return "ffmpeg failed: " + (lines.isEmpty() ? juce::String ("unknown error") : lines[lines.size() - 1]);
        }
        return {};
    }

    juce::String extractAudio (const juce::File& video, const juce::File& wavOut)
    {
        wavOut.getParentDirectory().createDirectory();
        auto err = run ({ "-y", "-hide_banner", "-loglevel", "error", "-i", video.getFullPathName(),
                          "-vn", "-ac", "2", "-ar", "48000", "-c:a", "pcm_s24le", wavOut.getFullPathName() }, 10 * 60 * 1000);
        if (err.isEmpty() && ! wavOut.existsAsFile()) err = video.getFileName() + " has no sound to edit.";
        return err;
    }

    juce::File outputFor (const juce::File& video, const juce::File& folder, const juce::String& baseName)
    {
        // keep the container when it takes AAC sound, otherwise MP4 plays everywhere
        const auto ext = video.getFileExtension().toLowerCase();
        const juce::String outExt = (ext == ".mov" || ext == ".mkv" || ext == ".m4v") ? ext : juce::String (".mp4");
        // never over an earlier export: "... (2)", "... (3)"
        auto f = folder.getChildFile (juce::File::createLegalFileName (baseName) + outExt);
        for (int k = 2; f.exists() && k < 1000; ++k) f = folder.getChildFile (juce::File::createLegalFileName (baseName + " (" + juce::String (k) + ")") + outExt);
        return f;
    }

    juce::String encodeMp3 (const juce::File& wav, const juce::File& mp3Out)
    {
        return run ({ "-y", "-hide_banner", "-loglevel", "error", "-i", wav.getFullPathName(), "-codec:a", "libmp3lame", "-b:a", "320k",
                      mp3Out.getFullPathName() }, 10 * 60 * 1000);
    }

    juce::String encodeAnalysisPack (const juce::File& vocal, const juce::File& guitar, const juce::File& mp3Out)
    {
        mp3Out.getParentDirectory().createDirectory();
        if (! guitar.existsAsFile())
            return run ({ "-y", "-hide_banner", "-loglevel", "error", "-i", vocal.getFullPathName(), "-ac", "1",
                          "-codec:a", "libmp3lame", "-b:a", "160k", mp3Out.getFullPathName() }, 10 * 60 * 1000);
        return run ({ "-y", "-hide_banner", "-loglevel", "error", "-i", vocal.getFullPathName(), "-i", guitar.getFullPathName(),
                      "-filter_complex", "[0:a]pan=mono|c0=c0[v];[1:a]pan=mono|c0=c0[g];[v][g]join=inputs=2:channel_layout=stereo[a]",
                      "-map", "[a]", "-codec:a", "libmp3lame", "-b:a", "256k", "-joint_stereo", "0", mp3Out.getFullPathName() }, 10 * 60 * 1000);
    }

    juce::String replaceAudio (const juce::File& video, const juce::File& audio, const juce::File& videoOut)
    {
        videoOut.getParentDirectory().createDirectory();
        return run ({ "-y", "-hide_banner", "-loglevel", "error", "-i", video.getFullPathName(), "-i", audio.getFullPathName(),
                      "-map", "0:v:0", "-map", "1:a:0", "-c:v", "copy", "-c:a", "aac", "-b:a", "320k", "-ar", "48000",
                      "-shortest", "-movflags", "+faststart", videoOut.getFullPathName() }, 30 * 60 * 1000);
    }
}
