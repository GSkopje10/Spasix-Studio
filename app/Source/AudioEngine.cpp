#include "AudioEngine.h"
#include "VideoTools.h"
#include "SettingsIO.h"
#include "LastExport.h"
#include "Library.h"
#include "spasix/Repair.h"
#include "spasix/Sync.h"
#include "spasix/BleedRemoval.h"

#if ! JUCE_WINDOWS
 #include <unistd.h>
#else
bool spasixHardLink (const wchar_t* target, const wchar_t* existing);   // HardLink.cpp (keeps <windows.h> out of this file)
#endif

namespace
{
    /** A track before you add anything: what the mic heard, no filter, no compressor. */
    spasix::ChannelSettings cleanSettings()
    {
        spasix::ChannelSettings c;
        c.hpfOn = false;
        c.compOn = false;
        return c;
    }

    /** A second name for the same file (no extra disk space) - or a copy where the drive can't do that. */
    bool linkOrCopy (const juce::File& src, const juce::File& dst)
    {
       #if JUCE_WINDOWS
        if (spasixHardLink (dst.getFullPathName().toWideCharPointer(), src.getFullPathName().toWideCharPointer())) return true;
       #else
        if (::link (src.getFullPathName().toRawUTF8(), dst.getFullPathName().toRawUTF8()) == 0) return true;
       #endif
        return src.copyFileTo (dst);
    }
}

using namespace spasix;

namespace
{
    /** "Song - Take 3 - Master", or "... (2)", "... (3)" when an earlier export already has that name: nothing is ever overwritten. */
    juce::String freshName (const juce::File& folder, const juce::String& base)
    {
        auto taken = [&] (const juce::String& b)
        {
            for (auto* ext : { ".wav", ".flac", ".mp3", ".mp4" }) if (folder.getChildFile (b + ext).exists()) return true;
            return false;
        };
        if (! taken (base)) return base;
        for (int k = 2; k < 1000; ++k) if (! taken (base + " (" + juce::String (k) + ")")) return base + " (" + juce::String (k) + ")";
        return base + " " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
    }

    /** Puts a finished temp file in the place of a recording WITHOUT a moment where neither exists: Windows'
        ReplaceFile, retried (antivirus / indexer briefly hold new files). On failure the original stays as it was
        and the temp file stays too - a recording is never left missing. */
    bool safeReplace (const juce::File& tmp, const juce::File& target)
    {
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            if (! target.existsAsFile() ? tmp.moveFileTo (target) : tmp.replaceFileIn (target)) return true;
            juce::Thread::sleep (150);
        }
        return false;
    }

    std::unique_ptr<juce::AudioFormatWriter> makeWriter (juce::AudioFormat& format, const juce::File& file, double fs, int channels, int bits)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
        if (stream == nullptr) return {};
        return format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (fs)
                                                                               .withNumChannels (channels)
                                                                               .withBitsPerSample (bits));
    }

    float bufferPeak (const float* d, int n)
    {
        float p = 0;
        for (int i = 0; i < n; ++i) p = std::max (p, std::abs (d[i]));
        return p;
    }
}

AudioEngine::AudioEngine()
{
    formats.registerBasicFormats();
    writerThread.startThread();
    pluginFormats.addDefaultFormats();   // VST3 (and AU on a Mac)
    if (auto xml = juce::XmlDocument::parse (pluginListFile())) knownPlugins.recreateFromXml (*xml);

    session = SessionSetup::defaultsFor (RecordingMode::SplitRig);
    for (int t = 0; t < maxTracks; ++t)
        settings[(size_t) t] = t < (int) session.tracks.size() ? defaultSettingsFor (session.tracks[(size_t) t].source) : cleanSettings();

    const auto err = deviceManager.initialiseWithDefaultDevices (2, 2);
    if (err.isNotEmpty()) { DBG ("Audio init: " << err); }
    deviceManager.addAudioCallback (this);
    scanTakesOnDisk();
}

AudioEngine::~AudioEngine()
{
    ++previewGen;
    previewPool.removeAllJobs (true, 10000);
    stop();
    bridge.close();
    deviceManager.removeAudioCallback (this);
    writerThread.stopThread (2000);
    const juce::ScopedLock pl (pluginLock);
    for (auto& c : trackPlugins) c.clear();
    masterPlugins.clear();
}

// ============================================================== plugins

juce::File AudioEngine::pluginListFile() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("SpasiX Studio").getChildFile ("Plugins.xml");
}

void AudioEngine::saveKnownPlugins()
{
    if (auto xml = knownPlugins.createXml())
    {
        pluginListFile().getParentDirectory().createDirectory();
        xml->writeTo (pluginListFile());
    }
}

std::vector<std::unique_ptr<AudioEngine::PluginSlot>>* AudioEngine::pluginChain (int track)
{
    if (track == -1) return &masterPlugins;
    return track >= 0 && track < maxTracks ? &trackPlugins[(size_t) track] : nullptr;
}

const std::vector<std::unique_ptr<AudioEngine::PluginSlot>>* AudioEngine::pluginChain (int track) const
{
    if (track == -1) return &masterPlugins;
    return track >= 0 && track < maxTracks ? &trackPlugins[(size_t) track] : nullptr;
}

juce::String AudioEngine::addPlugin (int track, const juce::PluginDescription& d)
{
    auto* chain = pluginChain (track);
    if (chain == nullptr) return "No such track.";
    juce::String err;
    auto inst = pluginFormats.createPluginInstance (d, sampleRate, blockSize * 4, err);
    if (inst == nullptr) return err.isNotEmpty() ? err : juce::String ("The plugin didn't load.");
    // stereo in, stereo out when the plugin can; otherwise whatever it offers
    inst->enableAllBuses();
    juce::AudioProcessor::BusesLayout stereo;
    stereo.inputBuses.add (juce::AudioChannelSet::stereo());
    stereo.outputBuses.add (juce::AudioChannelSet::stereo());
    if (inst->checkBusesLayoutSupported (stereo)) inst->setBusesLayout (stereo);
    inst->prepareToPlay (sampleRate, blockSize * 4);
    auto slot = std::make_unique<PluginSlot>();
    slot->instance = std::move (inst);
    {
        const juce::ScopedLock pl (pluginLock);
        const juce::ScopedLock sl (lock);
        chain->push_back (std::move (slot));
        if (track >= 0) pluginSound = true;   // a new plugin: you hear it straight away
        applyStripBypass();
    }
    mixDirty = true;
    sendChangeMessage();
    return {};
}

void AudioEngine::removePlugin (int track, int index)
{
    auto* chain = pluginChain (track);
    if (chain == nullptr || index < 0 || index >= (int) chain->size()) return;
    if (onPluginRemoving) onPluginRemoving ((*chain)[(size_t) index]->instance.get());
    std::unique_ptr<PluginSlot> gone;
    {
        const juce::ScopedLock pl (pluginLock);
        const juce::ScopedLock sl (lock);
        gone = std::move ((*chain)[(size_t) index]);
        chain->erase (chain->begin() + index);
        applyStripBypass();
    }
    gone.reset();   // released outside the audio lock
    mixDirty = true;
    sendChangeMessage();
}

void AudioEngine::movePlugin (int track, int index, int delta)
{
    auto* chain = pluginChain (track);
    if (chain == nullptr) return;
    const int to = index + delta;
    if (index < 0 || to < 0 || index >= (int) chain->size() || to >= (int) chain->size()) return;
    {
        const juce::ScopedLock pl (pluginLock);
        const juce::ScopedLock sl (lock);
        std::swap ((*chain)[(size_t) index], (*chain)[(size_t) to]);
    }
    mixDirty = true;
    sendChangeMessage();
}

int AudioEngine::getNumPlugins (int track) const
{
    const auto* chain = pluginChain (track);
    return chain != nullptr ? (int) chain->size() : 0;
}

juce::AudioPluginInstance* AudioEngine::getPlugin (int track, int index) const
{
    const auto* chain = pluginChain (track);
    return chain != nullptr && index >= 0 && index < (int) chain->size() ? (*chain)[(size_t) index]->instance.get() : nullptr;
}

bool AudioEngine::isPluginBypassed (int track, int index) const
{
    const auto* chain = pluginChain (track);
    return chain != nullptr && index >= 0 && index < (int) chain->size() && (*chain)[(size_t) index]->bypass.load();
}

void AudioEngine::setPluginBypassed (int track, int index, bool b)
{
    auto* chain = pluginChain (track);
    if (chain == nullptr || index < 0 || index >= (int) chain->size()) return;
    (*chain)[(size_t) index]->bypass = b;
    mixDirty = true;
    sendChangeMessage();
}

void AudioEngine::runPlugins (std::vector<std::unique_ptr<PluginSlot>>& chain, float* l, float* r, int n, juce::MidiBuffer& midi, juce::AudioBuffer<float>& work)
{
    for (auto& slot : chain)
    {
        if (slot->bypass.load() || slot->instance == nullptr) continue;
        auto* p = slot->instance.get();
        const int chans = juce::jmax (2, juce::jmax (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels()));
        if (chans > work.getNumChannels() || n > work.getNumSamples()) continue;   // an odd layout: skip safely
        // the plugin works in its own buffer (it may want more channels than our stereo pair)
        for (int c = 0; c < chans; ++c) juce::FloatVectorOperations::clear (work.getWritePointer (c), n);
        juce::FloatVectorOperations::copy (work.getWritePointer (0), l, n);
        juce::FloatVectorOperations::copy (work.getWritePointer (1), r, n);
        juce::AudioBuffer<float> view (work.getArrayOfWritePointers(), chans, n);
        midi.clear();
        p->processBlock (view, midi);
        juce::FloatVectorOperations::copy (l, work.getReadPointer (0), n);
        juce::FloatVectorOperations::copy (r, work.getReadPointer (p->getTotalNumOutputChannels() > 1 ? 1 : 0), n);
    }
}

void AudioEngine::preparePlugins (double fs, int block)
{
    pluginTmp.setSize (8, juce::jmax (block, 4096));
    for (auto* chain : { &masterPlugins })
        for (auto& s : *chain) if (s->instance) { s->instance->prepareToPlay (fs, block); s->instance->reset(); }
    for (auto& chain : trackPlugins)
        for (auto& s : chain) if (s->instance) { s->instance->prepareToPlay (fs, block); s->instance->reset(); }
}

void AudioEngine::applyStripBypass()
{
    for (int t = 0; t < maxTracks; ++t)
        strips[(size_t) t].setBypassed (fxBypass.load() || (pluginSound.load() && ! trackPlugins[(size_t) t].empty()));
}

void AudioEngine::setPluginSound (bool on)
{
    pluginSound = on;
    {
        const juce::ScopedLock sl (lock);
        applyStripBypass();
    }
    mixDirty = true;
    sendChangeMessage();
}

void AudioEngine::preparePluginsLive()
{
    for (auto& chain : trackPlugins)
        for (auto& s : chain) if (s->instance) { s->instance->prepareToPlay (sampleRate, blockSize * 4); s->instance->reset(); }
}

void AudioEngine::masterPluginsOffline (std::vector<float>& l, std::vector<float>& r, double fs)
{
    const juce::ScopedLock pl (pluginLock);
    if (masterPlugins.empty()) return;
    pluginsOffline = true;
    const int block = 1024;
    for (auto& s : masterPlugins) if (s->instance) { s->instance->prepareToPlay (fs, block); s->instance->reset(); }
    juce::MidiBuffer midi;
    juce::AudioBuffer<float> work (8, block);
    const int n = (int) juce::jmin (l.size(), r.size());
    for (int pos = 0; pos < n; pos += block)
        runPlugins (masterPlugins, l.data() + pos, r.data() + pos, juce::jmin (block, n - pos), midi, work);
    for (auto& s : masterPlugins) if (s->instance) { s->instance->prepareToPlay (sampleRate, blockSize * 4); s->instance->reset(); }
    pluginsOffline = false;
}

juce::var AudioEngine::pluginsToVar()
{
    juce::Array<juce::var> arr;
    auto add = [&arr] (int track, const std::vector<std::unique_ptr<PluginSlot>>& chain)
    {
        for (auto& s : chain)
        {
            if (s->instance == nullptr) continue;
            auto o = SettingsIO::obj();
            SettingsIO::set (o, "track", track);
            SettingsIO::set (o, "plugin", s->instance->getPluginDescription().createXml()->toString());
            juce::MemoryBlock state;
            s->instance->getStateInformation (state);
            SettingsIO::set (o, "state", state.toBase64Encoding());
            SettingsIO::set (o, "bypass", s->bypass.load());
            arr.add (o);
        }
    };
    add (-1, masterPlugins);
    for (int t = 0; t < maxTracks; ++t) add (t, trackPlugins[(size_t) t]);
    return arr;
}

void AudioEngine::pluginsFromVar (const juce::var& v)
{
    // the song's plugins come back exactly as they were (the plugin must still be installed)
    pluginsMissing.clear();
    for (int t = -1; t < maxTracks; ++t) while (getNumPlugins (t) > 0) removePlugin (t, 0);
    auto* arr = v.getArray();
    if (arr == nullptr) return;
    for (auto& o : *arr)
    {
        juce::PluginDescription d;
        if (auto xml = juce::parseXML (o["plugin"].toString())) d.loadFromXml (*xml);
        // the scanned list knows where the plugin really is (it may have been updated or moved)
        for (auto& k : knownPlugins.getTypes())
            if (k.name == d.name && k.manufacturerName == d.manufacturerName && k.pluginFormatName == d.pluginFormatName) { d = k; break; }
        const int track = (int) o.getProperty ("track", -2);
        auto err = track >= -1 ? addPlugin (track, d) : juce::String ("bad track");
        if (err.isNotEmpty() && track >= -1)
        {
            // not scanned yet: find it from its file, then try again
            juce::OwnedArray<juce::PluginDescription> found;
            auto f = juce::File (d.fileOrIdentifier);
            while (f.exists() && ! f.hasFileExtension ("vst3") && f.getParentDirectory() != f) f = f.getParentDirectory();
            for (int fi = 0; fi < pluginFormats.getNumFormats() && found.isEmpty(); ++fi)
                pluginFormats.getFormat (fi)->findAllTypesForFile (found, f.getFullPathName());
            for (auto* fd : found) if (fd->name == d.name) { err = addPlugin (track, *fd); break; }
        }
        if (err.isNotEmpty()) { pluginsMissing.add (d.name + " (" + d.manufacturerName + ")"); continue; }   // not installed here: the song still opens
        auto* chain = pluginChain (track);
        auto& slot = chain->back();
        juce::MemoryBlock state;
        if (state.fromBase64Encoding (o["state"].toString())) slot->instance->setStateInformation (state.getData(), (int) state.getSize());
        slot->bypass = (bool) o.getProperty ("bypass", false);
    }
}

// ============================================================== devices

juce::String AudioEngine::autoSetup()
{
    auto& types = deviceManager.getAvailableDeviceTypes();

    // Preference: ASIO (lowest latency) -> Windows Audio (WASAPI) -> anything else
    auto rank = [] (const juce::String& typeName)
    {
        if (typeName.containsIgnoreCase ("ASIO")) return 0;
        if (typeName.containsIgnoreCase ("Windows Audio") && ! typeName.containsIgnoreCase ("Exclusive") && ! typeName.containsIgnoreCase ("Low")) return 1;
        if (typeName.containsIgnoreCase ("CoreAudio") || typeName.containsIgnoreCase ("ALSA")) return 1;
        return 2;
    };

    juce::String bestType, bestDevice;
    int bestScore = 1000;
    for (auto* type : types)
    {
        type->scanForDevices();
        const auto names = type->getDeviceNames (true);
        for (auto& name : names)
        {
            const bool focusrite = isFocusriteName (name);
            // a Scarlett shows up as several devices on Windows: we want the pair the mic and guitar are in
            int pair = 0;
            if (name.containsIgnoreCase ("Loopback")) pair = 8;                                   // the computer's own sound
            else if (name.containsIgnoreCase ("3 + 4") || name.containsIgnoreCase ("3+4")) pair = 3; // back-panel line inputs
            else if (name.containsIgnoreCase ("1 + 2") || name.containsIgnoreCase ("1+2")) pair = -1;
            const int score = rank (type->getTypeName()) * 2 + (focusrite ? pair : 20);
            if (score < bestScore) { bestScore = score; bestType = type->getTypeName(); bestDevice = name; }
        }
    }

    if (bestDevice.isEmpty())
        return "No audio input device found. Plug in your interface and press Auto Setup again.";

    // keep listening on Bluetooth headphones if that's what the user chose
    const auto previousOut = getOutputDeviceName();
    const bool keepHeadphones = isBluetoothName (previousOut) && ! previousOut.containsIgnoreCase ("hands-free");

    deviceManager.setCurrentAudioDeviceType (bestType, true);
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.inputDeviceName = bestDevice;

    // ASIO devices are duplex; for WASAPI pick the matching output if there is one
    setup.outputDeviceName = bestDevice;
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        const auto outs = type->getDeviceNames (false);
        if (! outs.contains (bestDevice))
            for (auto& o : outs)
                if (o.containsIgnoreCase ("Focusrite") || o.containsIgnoreCase ("Scarlett")) { setup.outputDeviceName = o; break; }
        if (! outs.contains (setup.outputDeviceName) && outs.size() > 0) setup.outputDeviceName = outs[0];
    }
    setup.useDefaultInputChannels = false;
    setup.useDefaultOutputChannels = true;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (0, 64, true);   // every input of the device (2 on a Scarlett 2i2, 4 on a 4i4, 8-18 on bigger ones)

    // Windows Audio (shared) only runs at the rate set in Windows' sound settings, so try our
    // preferred rate first and fall back to the device's own defaults
    bridge.close();
    setup.sampleRate = 48000.0;
    setup.bufferSize = 0;   // the driver's own buffer (ASIO: as set in the interface's panel - no reconfiguring)
    if (bestType.containsIgnoreCase ("ASIO")) setup.sampleRate = 0;
    auto err = deviceManager.setAudioDeviceSetup (setup, true);
    if (err.isNotEmpty())
    {
        setup.sampleRate = 0; setup.bufferSize = 0;
        err = deviceManager.setAudioDeviceSetup (setup, true);
    }
    if (err.isNotEmpty() && setup.outputDeviceName != setup.inputDeviceName)
    {
        // input and output disagree (e.g. different sample rates): record here, play through the bridge
        const auto out = setup.outputDeviceName;
        setup.outputDeviceName = {};
        err = deviceManager.setAudioDeviceSetup (setup, true);
        if (err.isEmpty() && out.isNotEmpty())
            if (auto* type = deviceManager.getCurrentDeviceTypeObject())
                bridge.open (*type, out, sampleRate);
    }
    if (err.isNotEmpty()) return "Could not open " + bestDevice + ": " + err;

    if (outputOnOtherClock()) setOutputDevice (deviceManager.getAudioDeviceSetup().outputDeviceName);   // one clock for the recording
    juce::String msg = "Connected: " + bestDevice;
    if (keepHeadphones && ! bestType.containsIgnoreCase ("ASIO"))
    {
        const auto e2 = setOutputDevice (previousOut);
        msg << (e2.isEmpty() ? "  |  listening on " + previousOut : "  |  " + e2);
    }
    return msg;
}

juce::String AudioEngine::switchToAsio()
{
    if (deviceManager.getCurrentAudioDeviceType().containsIgnoreCase ("ASIO")) return {};
    for (auto* type : deviceManager.getAvailableDeviceTypes())
    {
        if (! type->getTypeName().containsIgnoreCase ("ASIO")) continue;
        type->scanForDevices();
        juce::String dev;
        for (auto& n : type->getDeviceNames (true)) if (isFocusriteName (n)) { dev = n; break; }
        if (dev.isEmpty()) return "No Focusrite ASIO driver found.";
        const auto before = deviceManager.createStateXml();
        bridge.close();
        deviceManager.setCurrentAudioDeviceType (type->getTypeName(), true);
        auto setup = deviceManager.getAudioDeviceSetup();
        setup.inputDeviceName = dev;
        setup.outputDeviceName = dev;
        setup.useDefaultInputChannels = false;
        setup.inputChannels.clear();
        setup.inputChannels.setRange (0, 64, true);
        setup.useDefaultOutputChannels = true;
        // the driver's own rate and buffer (set in Focusrite's panel): asking it for others makes it reconfigure
        // (and the Focusrite driver pops its settings window up when that happens)
        setup.sampleRate = 0;
        setup.bufferSize = 0;
        auto err = deviceManager.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty()) { setup.sampleRate = 0; setup.bufferSize = 0; err = deviceManager.setAudioDeviceSetup (setup, true); }
        if (err.isNotEmpty())
        {
            deviceManager.initialise (64, 2, before.get(), true);   // back to how it was
            return "The ASIO driver didn't open: " + err;
        }
        sendChangeMessage();
        return {};
    }
    return "This SpasiX was built without ASIO.";
}

void AudioEngine::restoreDeviceState (const juce::XmlElement* savedState)
{
    if (savedState != nullptr)
        deviceManager.initialise (2, 2, savedState, true);
}

void AudioEngine::scanDevices (juce::AudioIODeviceType* type, double minGapMs)
{
    if (type == nullptr) return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    auto& last = lastScanMs[type];
    if (last > 0 && now - last < minGapMs) return;
    last = now;
    type->scanForDevices();
}

juce::StringArray AudioEngine::getAllInputDevices()
{
    juce::StringArray all;
    for (auto* type : deviceManager.getAvailableDeviceTypes())
    {
        scanDevices (type);
        for (auto& n : type->getDeviceNames (true)) all.add (n + "   [" + type->getTypeName() + "]");
    }
    return all;
}

bool AudioEngine::isFocusriteName (const juce::String& n)
{
    if (n.containsIgnoreCase ("Loopback")) return false;   // the Scarlett's loopback is the computer's own playback
    // with the Focusrite driver: "Analogue 1 + 2 (Focusrite USB Audio)" / "... (Scarlett 4i4 4th Gen)";
    // with Windows' own USB driver the name can be generic, e.g. "Analogue 1 + 2 (USB Audio)"
    return n.containsIgnoreCase ("Focusrite") || n.containsIgnoreCase ("Scarlett")
        || (n.containsIgnoreCase ("Analogue") && n.containsIgnoreCase ("USB"));
}

bool AudioEngine::isFocusriteConnected()
{
    for (auto& n : getAllInputDevices()) if (isFocusriteName (n)) return true;
    return false;
}

bool AudioEngine::isUsingFocusrite() const
{
    return isFocusriteName (deviceManager.getAudioDeviceSetup().inputDeviceName);
}

bool AudioEngine::isFeedbackRisk() const
{
    const auto setup = deviceManager.getAudioDeviceSetup();
    const auto in = setup.inputDeviceName.toLowerCase(), out = getOutputDeviceName().toLowerCase();
    const bool builtInMic = in.contains ("microphone array") || in.contains ("realtek") || in.contains ("conexant")
                         || in.contains ("internal") || in.contains ("built-in") || in.contains ("webcam") || in.contains ("camera");
    const bool speakers = out.contains ("speaker") && ! out.contains ("headphone");
    return builtInMic && speakers;
}

juce::StringArray AudioEngine::getInputDeviceNames()
{
    if (auto* t = deviceManager.getCurrentDeviceTypeObject())
    {
        scanDevices (t);
        return t->getDeviceNames (true);
    }
    return {};
}

juce::String AudioEngine::setInputDevice (const juce::String& name)
{
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.inputDeviceName = name;
    if (deviceManager.getCurrentAudioDeviceType().containsIgnoreCase ("ASIO")) setup.outputDeviceName = name;   // ASIO: one device
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    setup.inputChannels.setRange (0, 64, true);   // every input of the device (2 on a Scarlett 2i2, 4 on a 4i4, 8-18 on bigger ones); tracks pick from them
    monitorOn = false;                           // new mic: stay silent until the user asks to hear it
    if (bridge.isOpen()) setup.outputDeviceName = {};
    setup.sampleRate = 0;                        // shared-mode devices choose their own rate
    auto err = deviceManager.setAudioDeviceSetup (setup, true);
    if (err.isNotEmpty() && setup.outputDeviceName.isNotEmpty())
    {
        // the output can't run at the new input's rate: bridge it
        const auto out = setup.outputDeviceName;
        setup.outputDeviceName = {};
        err = deviceManager.setAudioDeviceSetup (setup, true);
        if (err.isEmpty())
            if (auto* type = deviceManager.getCurrentDeviceTypeObject())
                err = bridge.open (*type, out, sampleRate);
    }
    else if (err.isEmpty() && bridge.isOpen())
    {
        const auto out = bridge.getDeviceName();
        if (auto* type = deviceManager.getCurrentDeviceTypeObject()) err = bridge.open (*type, out, sampleRate);
    }
    if (err.isEmpty() && outputOnOtherClock()) err = setOutputDevice (setup.outputDeviceName);   // one clock for the recording
    return err;
}

bool AudioEngine::isHeadsetMicName (const juce::String& n)
{
    const auto l = n.toLowerCase();
    return l.contains ("headset") || l.contains ("hands-free") || l.contains ("handsfree")
        || (isBluetoothName (n) && ! l.contains ("focusrite") && ! l.contains ("scarlett"));
}

juce::String AudioEngine::describeInputDevice (const juce::String& n)
{
    const auto l = n.toLowerCase();
    if (l.contains ("focusrite") || l.contains ("scarlett") || l.contains ("analogue") || l.contains ("asio"))
        return "Audio interface - best quality";
    if (isHeadsetMicName (n))
        return "Headset mic - phone-call quality, avoid for recording";
    if (l.contains ("microphone array") || l.contains ("realtek") || l.contains ("conexant") || l.contains ("internal")
        || l.contains ("built-in") || l.contains ("webcam") || l.contains ("camera"))
        return "Laptop mic - fine for quick ideas";
    if (l.contains ("usb")) return "USB microphone / interface";
    return "Microphone";
}

bool AudioEngine::isBluetoothName (const juce::String& n)
{
    const auto l = n.toLowerCase();
    return l.contains ("bluetooth") || l.contains ("wh-") || l.contains ("wf-") || l.contains ("sony") || l.contains ("airpods")
        || l.contains ("hands-free") || l.contains ("buds") || l.contains ("jbl") || l.contains ("bose") || l.contains ("beats");
}

bool AudioEngine::isHandsFreeName (const juce::String& n)
{
    const auto l = n.toLowerCase();
    return l.contains ("hands-free") || l.contains ("hands free") || l.contains ("handsfree") || (l.startsWith ("headset (") && isBluetoothName (n));
}

juce::StringArray AudioEngine::getOutputDeviceNames()
{
    for (auto* type : deviceManager.getAvailableDeviceTypes())
        if (type->getTypeName() == "Windows Audio" || type->getTypeName() == "ALSA" || type->getTypeName() == "CoreAudio")
        {
            scanDevices (type);
            return type->getDeviceNames (false);
        }
    if (auto* t = deviceManager.getCurrentDeviceTypeObject()) return t->getDeviceNames (false);
    return {};
}

juce::String AudioEngine::getOutputDeviceName() const
{
    return bridge.isOpen() ? bridge.getDeviceName() : deviceManager.getAudioDeviceSetup().outputDeviceName;
}

juce::String AudioEngine::setOutputDevice (const juce::String& name)
{
    if (isFocusriteName (name) && ! isBluetoothName (name) && switchToAsio().isEmpty()) return {};
    auto setup = deviceManager.getAudioDeviceSetup();

    // ASIO drives one device only - Bluetooth or laptop outputs need Windows Audio (WASAPI)
    if (deviceManager.getCurrentAudioDeviceType().containsIgnoreCase ("ASIO"))
    {
        for (auto* type : deviceManager.getAvailableDeviceTypes())
            if (type->getTypeName() == "Windows Audio")
            {
                type->scanForDevices();
                const auto ins = type->getDeviceNames (true);
                juce::String input = ins.isEmpty() ? juce::String() : ins[0];
                for (auto& i : ins) if (i.containsIgnoreCase ("Focusrite") || i.containsIgnoreCase ("Scarlett")) { input = i; break; }
                deviceManager.setCurrentAudioDeviceType ("Windows Audio", true);
                setup = deviceManager.getAudioDeviceSetup();
                setup.inputDeviceName = input;
                break;
            }
    }

    // 1) the simple case: input and output on ONE piece of hardware (one clock), e.g. the Scarlett's inputs + its
    //    headphone out. Two different devices (Scarlett in + Bluetooth / laptop out) run on two clocks that drift
    //    apart: opened as one pair, Windows drops or repeats a sample every few seconds - IN THE RECORDING (a small
    //    crack every ~5 s). Those always go through the bridge: the recording stays on the Scarlett's own clock.
    bridge.close();
    juce::String err = "two clocks";
    if (sameHardware (setup.inputDeviceName, name) || setup.inputDeviceName.isEmpty())
    {
        setup.outputDeviceName = name;
        setup.useDefaultOutputChannels = true;
        setup.sampleRate = 0;
        err = deviceManager.setAudioDeviceSetup (setup, true);
    }

    // 2) different clocks / sample rates (Scarlett at 48 kHz + Bluetooth at 44.1 kHz): keep recording
    //    from the input device and play through a resampling bridge on the output device
    if (err.isNotEmpty())
    {
        setup.outputDeviceName = {};
        err = deviceManager.setAudioDeviceSetup (setup, true);
        if (err.isEmpty())
            if (auto* type = deviceManager.getCurrentDeviceTypeObject())
                err = bridge.open (*type, name, sampleRate);
    }
    sendChangeMessage();
    return err;
}

void AudioEngine::startLatencyTest (int clicks, double intervalSec)
{
    if (state != State::Stopped) stop();
    const juce::ScopedLock sl (lock);
    taps.clear();
    delayCheck = false;
    testClicks = clicks;
    testInterval = (long long) (intervalSec * sampleRate);
    testStart = (long long) (1.0 * sampleRate);
    position = 0;
    state = State::Calibrating;
    sendChangeMessage();
}

bool AudioEngine::sameHardware (const juce::String& a, const juce::String& b)
{
    // Windows names both ends of one interface "Analogue 1 + 2 (Focusrite USB Audio)" / "Speakers (Focusrite USB Audio)"
    auto box = [] (const juce::String& n) { return n.containsChar ('(') ? n.fromLastOccurrenceOf ("(", false, false).upToLastOccurrenceOf (")", false, false).trim() : n.trim(); };
    if (a == b) return true;
    const auto x = box (a), y = box (b);
    return x.isNotEmpty() && x.equalsIgnoreCase (y);
}

bool AudioEngine::outputOnOtherClock() const
{
    if (bridge.isOpen()) return false;
    if (deviceManager.getCurrentAudioDeviceType().containsIgnoreCase ("ASIO")) return false;
    const auto setup = deviceManager.getAudioDeviceSetup();
    return setup.inputDeviceName.isNotEmpty() && setup.outputDeviceName.isNotEmpty() && ! sameHardware (setup.inputDeviceName, setup.outputDeviceName);
}

juce::String AudioEngine::deviceKey() const
{
    auto* d = deviceManager.getCurrentAudioDevice();
    if (d == nullptr) return {};
    const auto setup = deviceManager.getAudioDeviceSetup();
    return d->getTypeName() + "|" + setup.inputDeviceName + "|" + setup.outputDeviceName + "|"
         + juce::String (d->getCurrentSampleRate(), 0) + "|" + juce::String (d->getCurrentBufferSizeSamples());
}

bool AudioEngine::delayIsUncertain() const
{
    auto* d = deviceManager.getCurrentAudioDevice();
    return d != nullptr && ! d->getTypeName().containsIgnoreCase ("ASIO") && ! isBluetoothOutput();
}

void AudioEngine::startDelayCheck()
{
    if (state != State::Stopped) stop();
    const juce::ScopedLock sl (lock);
    delaySignal = spasix::delayTestSignal (sampleRate);
    delayHeard.assign (activeInputs.size(), std::vector<float> (delaySignal.size() + (size_t) (sampleRate * 0.9), 0.0f));
    delayCheckResultMs = -1.0f;
    delayCheckInput = {};
    testClicks = 0; testInterval = 0; testStart = 0;
    position = 0;
    delayCheck = true;
    state = State::Calibrating;
    sendChangeMessage();
}

void AudioEngine::finishDelayCheck()
{
    std::vector<std::vector<float>> heard;
    std::vector<float> sent;
    {
        const juce::ScopedLock sl (lock);
        heard = std::move (delayHeard); delayHeard.clear();
        sent = delaySignal;
        delayCheck = false;
    }
    // the input that heard it best (a mic near the headphones, or Loopback)
    spasix::SyncResult best; int bestIn = -1;
    for (size_t c = 0; c < heard.size(); ++c)
    {
        const auto r = spasix::findRoundTrip (sent.data(), (int) sent.size(), heard[c].data(), (int) heard[c].size(), sampleRate);
        if (r.found && r.confidence > best.confidence) { best = r; bestIn = (int) c; }
    }
    if (bestIn >= 0 && best.lagMs > 0.5)
    {
        delayCheckResultMs = (float) best.lagMs;
        auto* d = deviceManager.getCurrentAudioDevice();
        const auto names = d != nullptr ? d->getInputChannelNames() : juce::StringArray();
        const int phys = bestIn < (int) activeInputs.size() ? activeInputs[(size_t) bestIn] : -1;
        delayCheckInput = phys >= 0 && phys < names.size() ? "Input " + juce::String (phys + 1) + ": " + names[phys] : juce::String();
        roundTripMs = (float) best.lagMs;
        roundTripKey = deviceKey();
        learnedSyncMs = 0.0f;   // measured now - the guesses learned before don't apply any more
    }
    else delayCheckResultMs = -2.0f;
    sendChangeMessage();
}

void AudioEngine::registerTap()
{
    if (state != State::Calibrating) return;
    // the audio position right now = last callback position + time since that callback
    const double since = juce::Time::getMillisecondCounterHiRes() - lastCallbackMs.load();
    const long long pos = position.load() + (long long) (juce::jlimit (0.0, 200.0, since) * 0.001 * sampleRate);
    const juce::ScopedLock sl (lock);
    taps.push_back (pos);
}

int AudioEngine::getLatencyTestClicksPlayed() const
{
    if (state != State::Calibrating || testInterval <= 0) return 0;
    return (int) juce::jlimit (0LL, (long long) testClicks, (position.load() - testStart) / testInterval + 1);
}

void AudioEngine::finishLatencyTest()
{
    std::vector<double> delays;
    {
        const juce::ScopedLock sl (lock);
        const double intervalMs = (double) juce::jmax (1LL, testInterval) * 1000.0 / sampleRate;
        for (auto t : taps)
        {
            if (t < testStart) continue;
            const long long k = (t - testStart) / juce::jmax (1LL, testInterval);
            double ms = (double) (t - (testStart + k * testInterval)) * 1000.0 / sampleRate;
            if (ms > intervalMs - 120.0) ms -= intervalMs;   // a slightly early tap belongs to the next click
            if (ms > -80.0 && ms < 650.0) delays.push_back (juce::jmax (0.0, ms));
        }
    }
    if (delays.size() >= 3)
    {
        std::sort (delays.begin(), delays.end());
        testResultMs = (float) delays[delays.size() / 2];
    }
    else testResultMs = -2.0f;   // too few taps - the previous delay stays in use
    sendChangeMessage();
}

juce::AudioBuffer<float> AudioEngine::loadResampled (const juce::File& f, double targetRate)
{
    juce::AudioBuffer<float> out;
    std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) };
    if (r == nullptr || r->lengthInSamples <= 0) return out;

    juce::AudioBuffer<float> src (2, (int) r->lengthInSamples);
    r->read (&src, 0, (int) r->lengthInSamples, 0, true, true);
    if (r->numChannels == 1) src.copyFrom (1, 0, src, 0, 0, src.getNumSamples());

    const double ratio = r->sampleRate / targetRate;
    if (std::abs (ratio - 1.0) < 1.0e-6) return src;

    const int outLen = (int) ((double) src.getNumSamples() / ratio);
    out.setSize (2, outLen);
    for (int c = 0; c < 2; ++c)
    {
        juce::LagrangeInterpolator interp;
        interp.process (ratio, src.getReadPointer (c), out.getWritePointer (c), outLen);
    }
    return out;
}

juce::String AudioEngine::loadBackingTrack (const juce::File& f)
{
    if (! f.existsAsFile()) return "File not found: " + f.getFullPathName();
    auto buf = loadResampled (f, sampleRate);
    if (buf.getNumSamples() == 0) return "Can't read " + f.getFileName() + ". Use WAV, MP3, FLAC, AIFF or OGG.";

    const juce::ScopedLock sl (lock);
    backing = std::move (buf);
    backingFile = f;
    session.backingTrack = f.getFullPathName().toStdString();
    backingGain = juce::Decibels::decibelsToGain (session.backingGainDb);
    if (loadedLength < backing.getNumSamples() && selectedTake < 0) loadedLength = backing.getNumSamples();
    sendChangeMessage();
    return {};
}

void AudioEngine::clearBackingTrack()
{
    const juce::ScopedLock sl (lock);
    backing.setSize (0, 0);
    backingFile = juce::File();
    session.backingTrack.clear();
    sendChangeMessage();
}

void AudioEngine::addBacking (float* l, float* r, int n, long long pos)
{
    const int len = backing.getNumSamples();
    if (len == 0 || pos >= len || pos < 0) return;
    const int avail = (int) juce::jmin ((long long) n, (long long) len - pos);
    const float g = backingGain.load();
    juce::FloatVectorOperations::addWithMultiply (l, backing.getReadPointer (0) + pos, g, avail);
    juce::FloatVectorOperations::addWithMultiply (r, backing.getReadPointer (1) + pos, g, avail);
}

juce::String AudioEngine::getDeviceSummary() const
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
    {
        const double latencyMs = (d->getInputLatencyInSamples() + d->getOutputLatencyInSamples() + d->getCurrentBufferSizeSamples())
                                 * 1000.0 / juce::jmax (1.0, d->getCurrentSampleRate());
        juce::String s = d->getName() + "  |  " + juce::String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz  |  "
                       + juce::String (d->getCurrentBufferSizeSamples()) + " samples  |  ~" + juce::String (latencyMs, 1) + " ms";
        if (bridge.isOpen()) s << "  ->  " << bridge.getDeviceName() << " (" << juce::String (bridge.getDeviceRate() / 1000.0, 1) << " kHz)";
        if (isHandsFreeName (getOutputDeviceName())) s = "PHONE-CALL MODE (bad sound) - in Setup pick 'Headphones ... Stereo'   |   " + s;
        return s;
    }
    return "No audio device";
}

juce::StringArray AudioEngine::getInputChannelNames() const
{
    if (auto* d = deviceManager.getCurrentAudioDevice())
        return d->getInputChannelNames();
    return {};
}

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const juce::ScopedLock sl (lock);
    const double previousRate = sampleRate;
    sampleRate = device->getCurrentSampleRate();
    blockSize = juce::jmax (device->getCurrentBufferSizeSamples(), 64);

    // takes and stems are resampled to the device rate when loaded: if the rate changed
    // (e.g. Scarlett 48 kHz -> Bluetooth headphones 44.1 kHz) reload them, or they'd play slow and low
    if (std::abs (previousRate - sampleRate) > 0.5 && selectedTake >= 0)
    {
        const int take = selectedTake;
        juce::MessageManager::callAsync ([this, take]
        {
            if (state != State::Stopped) stop();
            if (take < takes.size()) selectTake (take);
        });
    }

    activeInputs.clear();
    const auto active = device->getActiveInputChannels();
    for (int i = 0; i <= active.getHighestBit(); ++i)
        if (active[i]) activeInputs.push_back (i);

    prepareProcessors();

    if (bridge.isOpen() && std::abs (bridge.getDeviceRate() - sampleRate) > 0.5)
    {
        const auto out = bridge.getDeviceName();
        juce::MessageManager::callAsync ([this, out]
        {
            if (auto* type = deviceManager.getCurrentDeviceTypeObject()) bridge.open (*type, out, sampleRate);
        });
    }

    if (backingFile.existsAsFile() && backing.getNumSamples() > 0)
    {
        const auto f = backingFile;
        juce::MessageManager::callAsync ([this, f] { loadBackingTrack (f); });
    }
}

void AudioEngine::audioDeviceStopped() {}

void AudioEngine::prepareProcessors()
{
    // device callbacks can deliver more than the nominal block size, so leave room
    const int maxBlock = blockSize * 4;
    sharedRoom.prepare (sampleRate, maxBlock);
    sharedRoom.set (roomSettings);
    for (int g = 0; g < spasix::numGroups; ++g) { groupBus[(size_t) g].prepare (sampleRate); groupBus[(size_t) g].set (groupSettings[(size_t) g]); }
    groupBuf.setSize (2 * spasix::numGroups, maxBlock, false, true, true);
    for (int t = 0; t < maxTracks; ++t)
    {
        strips[(size_t) t].prepare (sampleRate, maxBlock);
        strips[(size_t) t].setRoomBus (sharedRoom.sendBuffer());
        monitorStrips[(size_t) t].prepare (sampleRate, maxBlock);
        strips[(size_t) t].setSettings (settings[(size_t) t]);
        strips[(size_t) t].setBpm (session.bpm);
    }
    applyStripBypass();
    bleed.prepare (sampleRate);
    bleed2.prepare (sampleRate);
    master.prepare (sampleRate, maxBlock);
    preparePlugins (sampleRate, maxBlock);
    safety.prepare (sampleRate, 2, 1.5f);
    for (auto& r : liveRing) r.assign ((size_t) (sampleRate * 2.0), 0.0f);
    ringPos = 0;
    balancer.prepare (sampleRate);
    safety.setCeilingDb (-1.0f);
    safety.setReleaseMs (80.0f);
    stemTmpL.assign ((size_t) juce::jmax (8192, maxBlock), 0.0f);
    stemTmpR.assign ((size_t) juce::jmax (8192, maxBlock), 0.0f);
    for (auto& ls : loadedStems) if (ls->hasChain) ls->chain.set (ls->info.rack, sampleRate, juce::jmax (8192, maxBlock));
    master.setSettings (masterSettings);
    meterLufs.prepare (sampleRate);
    scratch.setSize (maxTracks, maxBlock, false, true, true);
    instBuf.setSize (2, maxBlock, false, true, true);
    synth.prepare (sampleRate);
    midiCollector.reset (sampleRate);
    inputBuf.setSize (maxTracks, maxBlock, false, true, true);
    mixBuffer.setSize (2, maxBlock, false, true, true);
    missedInput.setSize (16, (int) (sampleRate * 2.0), false, true, true);   // up to 2 s of busy moments
    missedLen = 0;
}

int AudioEngine::activeIndexFor (int physical) const
{
    for (size_t i = 0; i < activeInputs.size(); ++i)
        if (activeInputs[i] == physical) return (int) i;
    return -1;
}

// ============================================================== session

void AudioEngine::setSession (const SessionSetup& s, bool keepTrackSettings)
{
    const juce::ScopedLock sl (lock);
    const bool modeChanged = s.mode != session.mode || s.tracks.size() != session.tracks.size();
    std::vector<SourceType> oldSources;
    for (auto& t : session.tracks) oldSources.push_back (t.source);
    const auto keepBacking = session.backingTrack;
    session = s;
    session.backingTrack = keepBacking;   // the backing track is managed by load/clearBackingTrack

    for (int t = 0; t < maxTracks && t < (int) session.tracks.size(); ++t)
    {
        const bool sourceChanged = (size_t) t >= oldSources.size() || oldSources[(size_t) t] != session.tracks[(size_t) t].source;
        if ((modeChanged || sourceChanged) && ! keepTrackSettings)
        {
            // recordings start clean: what the mic heard, no effects until you add them
            ChannelSettings clean;
            clean.hpfOn = false;
            clean.compOn = false;
            settings[(size_t) t] = clean;
            strips[(size_t) t].setSettings (settings[(size_t) t]);
            strips[(size_t) t].reset();
        }
    }
    for (auto& st : strips) st.setBpm (session.bpm);
    bleed.reset();
    mixDirty = true;
    sendChangeMessage();
}

void AudioEngine::setSongName (const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name.trim());
    if (legal == songName && ! takes.isEmpty()) return;
    sessionTakes.clear();
    if (mixDirty) saveMix();
    songName = legal.isEmpty() ? "My Song" : legal;
    artist = artistOf (getSongFolder());   // each song remembers its artist
    scanTakesOnDisk();
    loadMix();
}

juce::File AudioEngine::getSongFolder() const
{
    if (colabFolder != juce::File()) return colabFolder;   // a Colab song: the shared folder itself
    // songs live in SpasiX Studio / Songs; a song from before (straight in SpasiX Studio) keeps working where it is
    const auto inSongs = Library::songsRoot().getChildFile (songName);
    const auto legacy = Library::root().getChildFile (songName);
    if (! inSongs.exists() && legacy.isDirectory() && Library::isSongFolder (legacy)) return legacy;
    return inSongs;
}

void AudioEngine::setTrackSettings (int track, const ChannelSettings& s)
{
    if (track < 0 || track >= maxTracks) return;
    // new effects are built HERE, outside the audio lock (that takes time); the swap under the lock is instant -
    // the sound never drops out and a recording never loses a block while you change a preset
    auto prepared = strips[(size_t) track].prepareChains (s);
    const juce::ScopedLock sl (lock);
    settings[(size_t) track] = s;
    strips[(size_t) track].applySettings (s, std::move (prepared));
    mixDirty = true;
}

ChannelSettings AudioEngine::getTrackSettings (int track) const
{
    const juce::ScopedLock sl (lock);
    return settings[(size_t) juce::jlimit (0, maxTracks - 1, track)];
}

void AudioEngine::setMasterSettings (const MasterSettings& s)
{
    const juce::ScopedLock sl (lock);
    masterSettings = s;
    master.setSettings (s);
    mixDirty = true;
    if (masterPreview) updatePreviewLoudness();
}

juce::String AudioEngine::setCompareFile (int slot, const juce::File& f, const juce::String& name)
{
    if (slot < 0 || slot >= compareSlots) return "No free slot.";
    auto buf = loadResampled (f, sampleRate);
    if (buf.getNumSamples() == 0) return "Can't read " + f.getFileName();
    if (buf.getNumChannels() == 1) { buf.setSize (2, buf.getNumSamples(), true); buf.copyFrom (1, 0, buf, 0, 0, buf.getNumSamples()); }
    // level match: every version plays at the same loudness, so you judge the sound, not the volume
    double p = 0; long long cnt = 0;
    const int block = juce::jmax (1, (int) (sampleRate * 0.4));
    std::vector<double> blocks;
    for (int s = 0; s + block <= buf.getNumSamples(); s += block)
    {
        double e = 0;
        for (int c = 0; c < 2; ++c) { const float* x = buf.getReadPointer (c) + s; for (int i = 0; i < block; ++i) e += (double) x[i] * x[i]; }
        blocks.push_back (e / (2.0 * block));
    }
    const double mx = blocks.empty() ? 0.0 : *std::max_element (blocks.begin(), blocks.end());
    for (auto e : blocks) if (e > mx * 0.01) { p += e; ++cnt; }
    const float rmsDb = cnt > 0 ? (float) (10.0 * std::log10 (p / (double) cnt + 1e-12)) : -30.0f;
    const float gain = juce::Decibels::decibelsToGain (juce::jlimit (-24.0f, 12.0f, -16.0f - rmsDb));
    const juce::ScopedLock sl (lock);
    compareBuf[(size_t) slot] = std::move (buf);
    compareNames[(size_t) slot] = name;
    compareGain[(size_t) slot] = gain;
    return {};
}

void AudioEngine::clearCompare (int slot)
{
    if (slot < 0 || slot >= compareSlots) return;
    const juce::ScopedLock sl (lock);
    compareBuf[(size_t) slot].setSize (0, 0);
    compareNames[(size_t) slot].clear();
}

juce::String AudioEngine::previewFile (const juce::File& f)
{
    previewPlaying = false;
    auto buf = loadResampled (f, sampleRate);
    if (buf.getNumSamples() == 0) return "Can't play " + f.getFileName();
    if (buf.getNumChannels() == 1) { buf.setSize (2, buf.getNumSamples(), true); buf.copyFrom (1, 0, buf, 0, 0, buf.getNumSamples()); }
    const juce::ScopedLock sl (lock);
    previewBuf = std::move (buf);
    previewName = f.getFileNameWithoutExtension();
    previewLen = previewBuf.getNumSamples();
    previewPos = 0;
    return {};
}

void AudioEngine::playPreview (bool on)
{
    if (on)
    {
        if (state != State::Stopped) pause();
        comparePlaying = false;
        if (previewPos.load() >= previewLen.load()) previewPos = 0;
    }
    previewPlaying = on && previewLen.load() > 0;
    sendChangeMessage();
}

void AudioEngine::copyRecentInput (int track, std::vector<float>& out, int n) const
{
    out.assign ((size_t) juce::jmax (0, n), 0.0f);
    if (track < 0 || track >= ringTracks || liveRing[(size_t) track].empty()) return;
    const auto& ring = liveRing[(size_t) track];
    const int size = (int) ring.size();
    n = juce::jmin (n, size);
    int p = ringPos.load() - n;
    while (p < 0) p += size;
    for (int i = 0; i < n; ++i) { out[(size_t) i] = ring[(size_t) p]; if (++p >= size) p = 0; }
}

void AudioEngine::playCompare (bool on)
{
    if (on) previewPlaying = false;
    if (on && state != State::Stopped) stop();
    comparePlaying = on;
}

double AudioEngine::getCompareLengthSec() const
{
    int n = 0;
    for (auto& b : compareBuf) n = juce::jmax (n, b.getNumSamples());
    return (double) n / sampleRate;
}

void AudioEngine::updatePreviewLoudness()
{
    const int ti = selectedTake;
    if (ti < 0 || ti >= takes.size()) return;
    const int gen = ++previewGen;
    previewPool.addJob ([this, ti, gen]
    {
        juce::Thread::sleep (300);                        // let knob turns settle
        if (gen != previewGen.load()) return;
        auto mix = renderMix (ti);
        if (mix.getNumSamples() == 0 || gen != previewGen.load()) return;
        std::vector<float> l (mix.getReadPointer (0), mix.getReadPointer (0) + mix.getNumSamples());
        std::vector<float> r (mix.getReadPointer (1), mix.getReadPointer (1) + mix.getNumSamples());
        const auto res = masterOffline (l, r, sampleRate, getMasterSettings());
        if (gen != previewGen.load()) return;
        const juce::ScopedLock sl (lock);
        master.setInputGainDb (res.gainAppliedDb);
    });
}

// ============================================================== transport

bool AudioEngine::startRecording()
{
    comparePlaying = false;
    previewPlaying = false;
    if (state != State::Stopped) stop();
    clickPreview = false;   // the click preview stops: the real count-in / click takes over
    droppedBlocks = 0;
    rescuedBlocks = 0;

    const juce::ScopedLock sl (lock);
    auto folder = getSongFolder();

    // layering onto the selected take: its tracks keep playing, the new parts go into its folder
    overdubTake = -1;
    overdubBase = 0;
    if (layerMode.load() && selectedTake >= 0 && selectedTake < takes.size() && ! takes[selectedTake].trackFiles.isEmpty()
        && takes[selectedTake].trackFiles.size() + (int) session.tracks.size() <= maxTracks)
    {
        overdubTake = selectedTake;
        overdubBase = takes[selectedTake].trackFiles.size();
    }

    int number = 1;
    juce::File takeFolder;
    if (overdubTake >= 0)
    {
        number = takes[overdubTake].number;
        takeFolder = takes[overdubTake].folder;
    }
    else
    {
        while (folder.getChildFile ("Take " + juce::String (number)).exists()) ++number;
        takeFolder = folder.getChildFile ("Take " + juce::String (number));
        if (! takeFolder.createDirectory()) return false;
    }

    pendingTake = Take();
    pendingTake.number = number;
    pendingTake.folder = takeFolder;
    pendingTake.bpm = session.bpm;
    pendingTake.clickUsed = clickOn.load();
    pendingTake.recorded = juce::Time::getCurrentTime();

    juce::WavAudioFormat wav;
    for (int t = 0; t < maxTracks; ++t)
    {
        writers[(size_t) t].reset();
        if (t >= (int) session.tracks.size()) continue;
        const auto& tr = session.tracks[(size_t) t];
        if (! tr.armed) continue;   // a line switched off: nothing is recorded on it
        // in a Colab every recorded track carries who recorded it: "Ana - Bass"
        // every line says what it is: "Guitar - mic", "Guitar - pickup" (two lines of one guitar can't be told apart later otherwise)
        juce::String baseName (tr.name);
        {
            const auto l = baseName.toLowerCase();
            const bool hasRole = l.contains ("mic") || l.contains ("pickup") || l.contains ("cable") || l.contains (" di") || l.contains ("amp");
            if (! hasRole)
            {
                if (tr.source == SourceType::AcousticGuitarMic || tr.source == SourceType::ElectricGuitarMic) baseName << " - mic";
                else if (tr.source == SourceType::AcousticGuitarDI) baseName << " - pickup";
                else if (tr.source == SourceType::ElectricGuitarDI) baseName << " - cable";
            }
        }
        const juce::String trName = colabFolder != juce::File() && colabPerson.isNotEmpty() && ! baseName.startsWith (colabPerson + " - ")
                                        ? colabPerson + " - " + baseName : baseName;
        auto file = takeFolder.getChildFile (juce::File::createLegalFileName (trName) + ".wav");
        if (overdubTake >= 0)   // never over an existing part: "Bass.wav", "Bass 2.wav"...
            for (int k = 2; file.exists(); ++k)
                file = takeFolder.getChildFile (juce::File::createLegalFileName (trName + " " + juce::String (k)) + ".wav");
        auto writer = makeWriter (wav, file, sampleRate, 1, 24);
        if (writer == nullptr) return false;
        writers[(size_t) t] = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), writerThread, 1 << 20);   // ~22 s of slack if the disk stalls (antivirus, cloud sync)
        pendingTake.trackNames.add (trName);
        pendingTake.trackFiles.add (file);
    }

    // a small JSON sidecar keeps the take's context
    pendingTake.mode = juce::String (toString (session.mode));
    pendingTake.artist = artist;
    pendingTake.session = sessionName.isNotEmpty() ? sessionName : "Session " + juce::Time::getCurrentTime().formatted ("%d %b %Y");
    for (auto& tr : session.tracks) if (tr.armed) { pendingTake.sources.add ((int) tr.source); pendingTake.colours.add ((int) tr.colour); pendingTake.inputs.add (tr.inputChannel); }
    if (pendingTake.trackFiles.isEmpty()) { if (overdubTake < 0) takeFolder.deleteRecursively(); return false; }   // every line is switched off
    pendingTake.backing = backingFile;
    pendingTake.backingGainDb = session.backingGainDb;
    if (overdubTake < 0) writeTakeMeta (pendingTake);
    else
    {
        // the new parts start clean on their own strips, after the take's existing tracks
        for (int k = 0; k < pendingTake.trackFiles.size() && overdubBase + k < maxTracks; ++k)
        {
            ChannelSettings clean;
            clean.hpfOn = false;
            clean.compOn = false;
            settings[(size_t) (overdubBase + k)] = clean;
            strips[(size_t) (overdubBase + k)].setSettings (clean);
            strips[(size_t) (overdubBase + k)].reset();
        }
    }

    // karaoke over YouTube: the computer's sound is recorded next to the mic
    recordStartWallMs = 0.0;
    captureRaw = juce::File();
    if (captureComputer.load())
    {
        captureRaw = takeFolder.getChildFile ("computer sound (raw).wav");
        const auto err = computerCapture.start (captureRaw);
        if (err.isNotEmpty()) { captureNote = "The computer's sound isn't being recorded: " + err; captureRaw = juce::File(); }
    }

    // punch in: a layered part can start where the playhead is (the file gets silence up to there, so it stays in sync)
    recordStart = 0;
    if (overdubTake >= 0 && punchFromPlayhead.load())
        recordStart = juce::jlimit (0LL, juce::jmax (0LL, loadedLength - (long long) sampleRate), position.load());
    if (recordStart > 0)
    {
        juce::AudioBuffer<float> zeros (1, 8192);
        zeros.clear();
        for (int t = 0; t < maxTracks; ++t)
            if (writers[(size_t) t] != nullptr)
                for (long long done = 0; done < recordStart; done += 8192)
                {
                    const float* chans[1] = { zeros.getReadPointer (0) };
                    const int n = (int) juce::jmin ((long long) 8192, recordStart - done);
                    while (! writers[(size_t) t]->write (chans, n)) juce::Thread::sleep (1);
                }
    }
    position = recordStart;
    recordedSamples = 0;
    timingHits = 0;
    timingAvgMs = 0.0f;
    for (auto& v : onsetFast) v = 0.0f;
    for (auto& v : onsetSlow) v = 0.0f;
    for (auto& v : lastOnset) v = -1000000;
    clickPhaseSample = 0;
    bleed.reset();
    balancer.reset();
    for (auto& s : strips) s.reset();

    // what you hear comes out after the output latency and your performance reaches us after the
    // input latency: skip that many samples so the take lines up with the click / backing track
    recordSkip = 0;
    if (auto* d = deviceManager.getCurrentAudioDevice())
    {
        // a measured headphone delay (Bluetooth!) beats what the driver reports
        // the tapped headphone delay is for Bluetooth headphones only: on a wired interface (your Scarlett) a tap test
        // measures your reaction time, not the computer - using it put wired recordings ~100 ms in the wrong place
        const float measured = isBluetoothOutput() ? measuredLatencyMs.load() : -1.0f;
        const long long out = measured > 0 ? (long long) (measured * 0.001 * sampleRate)
                                           : d->getOutputLatencyInSamples() + (long long) (bridge.getLatencyMs() * 0.001 * sampleRate);
        recordSkip = d->getInputLatencyInSamples() + out;
        // the delay test measured this exact setup (out + in, for real): that beats the driver's numbers
        if (! isBluetoothOutput() && getRoundTripMs() > 0) recordSkip = (long long) std::llround (getRoundTripMs() * 0.001 * sampleRate);
    }
    // what the automatic sync learned about this computer (the driver's own numbers are often 10-40 ms off)
    recordSkip = juce::jmax (0LL, recordSkip + (long long) std::llround (learnedSyncMs.load() * 0.001 * sampleRate));
    {
        // for 'Timing log.txt': how this recording's delay was worked out
        auto* d = deviceManager.getCurrentAudioDevice();
        auto ms = [this] (long long n) { return juce::String (1000.0 * (double) n / sampleRate, 1) + " ms"; };
        timingInfo = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S") + (overdubTake >= 0 ? "  RECORD OVER (layer)" : "  NEW TAKE")
                   + "\n  driver: " + (d != nullptr ? d->getTypeName() + ", buffer " + juce::String (d->getCurrentBufferSizeSamples()) : juce::String ("none"))
                   + "\n  reported delay: in " + (d != nullptr ? ms (d->getInputLatencyInSamples()) : juce::String ("-"))
                   + ", out " + (d != nullptr ? ms (d->getOutputLatencyInSamples()) : juce::String ("-"))
                   + " | measured (delay test): " + juce::String (getRoundTripMs(), 1) + " ms | learned sync: " + juce::String (learnedSyncMs.load(), 1) + " ms"
                   + " | bluetooth: " + (isBluetoothOutput() ? "yes, tapped " + juce::String (measuredLatencyMs.load(), 1) + " ms" : juce::String ("no"))
                   + "\n  compensation used: " + ms (recordSkip)
                   + "\n  start " + juce::String ((double) recordStart / sampleRate, 3) + " s, tempo " + juce::String (session.bpm, 2) + " bpm, "
                   + juce::String (session.beatsPerBar) + "/4, click " + (clickOn ? "on" : "off") + ", count-in " + (countInOn ? "on" : "off");
    }

    // the recording log: every glitch with its exact time in the take
    {
        auto* dev = deviceManager.getCurrentAudioDevice();
        const auto setup = deviceManager.getAudioDeviceSetup();
        const juce::String info = dev == nullptr ? juce::String ("none")
            : dev->getTypeName() + " - " + setup.inputDeviceName + ", " + juce::String (sampleRate, 0) + " Hz, buffer "
              + juce::String (dev->getCurrentBufferSizeSamples()) + " samples (" + juce::String (1000.0 * dev->getCurrentBufferSizeSamples() / sampleRate, 1) + " ms)";
        recLog.start (sampleRate, info, dev != nullptr ? dev->getXRunCount() : 0);
        lastClipPos.fill (-(1LL << 40));
    }

    if (countInOn && session.bpm > 0)
    {
        countInTotal = (long long) (countInBars.load() * session.beatsPerBar * 60.0 / session.bpm * sampleRate);
        // whole audio blocks: the count-in ends exactly where a block ends, so the song carries on on the beat
        // (a part-block left over used to restart the song up to one block late, and could double the first click)
        if (auto* dev = deviceManager.getCurrentAudioDevice())
        {
            const long long blk = juce::jmax (1, dev->getCurrentBufferSizeSamples());
            countInTotal = (countInTotal + blk - 1) / blk * blk;
        }
        countInSamples = countInTotal;
        state = State::CountIn;
    }
    else state = State::Recording;

    sendChangeMessage();
    return true;
}

void AudioEngine::pollRecordingLog()
{
    if (! recLog.isActive()) return;
    auto* dev = deviceManager.getCurrentAudioDevice();
    recLog.poll (dev != nullptr ? dev->getXRunCount() : 0, position.load());
}

void AudioEngine::startPlayback()
{
    comparePlaying = false;
    previewPlaying = false;
    if (state == State::Recording || state == State::CountIn) stop();
    const juce::ScopedLock sl (lock);
    if (loadedLength <= 0) return;
    if (position >= loadedLength) position = 0;
    for (auto& s : strips) s.reset();
    bleed.reset();
    master.reset();
    clickPhaseSample = position;
    state = State::Playing;
    sendChangeMessage();
}

void AudioEngine::stop()
{
    comparePlaying = false;
    previewPlaying = false;
    const auto prev = state.load();
    state = State::Stopped;

    if (prev == State::Recording || prev == State::CountIn)
        finishRecording();
    else
    {
        const juce::ScopedLock sl (lock);
        position = 0;   // Stop = back to the start (Pause keeps the place)
    }
    sendChangeMessage();
}

void AudioEngine::pause()
{
    comparePlaying = false;
    if (state == State::Recording || state == State::CountIn) { stop(); return; }
    if (state == State::Playing) { state = State::Stopped; sendChangeMessage(); }
}

void AudioEngine::finishRecording()
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& w : writers) w.reset();   // flushes and closes the files
    }
    pendingTake.lengthSec = (double) (recordStart + recordedSamples.load()) / sampleRate;
    if (recLog.isActive() && pendingTake.lengthSec >= 0.5)
        recordingCheck = recLog.finish (pendingTake.folder.isDirectory() ? pendingTake.folder : pendingTake.trackFiles.isEmpty() ? juce::File()
                                                                                              : pendingTake.trackFiles[0].getParentDirectory(),
                                        pendingTake.trackFiles, pendingTake.trackNames, recordStart);
    position = 0;

    if (overdubTake >= 0)
    {
        // layering: the new parts join the take (a very short press keeps nothing)
        const int ti = overdubTake;
        overdubTake = -1;
        computerCapture.stop();
        if (ti >= takes.size()) return;
        if (pendingTake.lengthSec < 0.5)
        {
            for (auto& f : pendingTake.trackFiles) f.deleteFile();
            return;
        }
        auto t = takes[ti];
        while (t.colours.size() < t.trackFiles.size()) t.colours.add (0);
        for (int k = 0; k < pendingTake.trackFiles.size(); ++k)
        {
            t.colours.add (k < pendingTake.colours.size() ? pendingTake.colours[k] : 0);
            t.trackNames.add (k < pendingTake.trackNames.size() ? pendingTake.trackNames[k] : pendingTake.trackFiles[k].getFileNameWithoutExtension());
            t.trackFiles.add (pendingTake.trackFiles[k]);
            t.sources.add (k < pendingTake.sources.size() ? pendingTake.sources[k] : (int) SourceType::Generic);
            while (t.inputs.size() < t.trackFiles.size() - 1) t.inputs.add (-1);
            t.inputs.add (k < pendingTake.inputs.size() ? pendingTake.inputs[k] : -1);
        }
        t.lengthSec = juce::jmax (t.lengthSec, pendingTake.lengthSec);
        writeTakeMeta (t);
        // automatic sync: the new part against the tracks you heard while you played it
        {
            juce::Array<juce::File> heard;
            for (int k = 0; k < t.trackFiles.size() - pendingTake.trackFiles.size(); ++k) heard.add (t.trackFiles[k]);
            syncNote = lineUp (pendingTake.trackFiles, heard, {}, 0.0, recordStart);
        }
        t.folder.getChildFile ("Timing log.txt").appendText (timingInfo + "\n  parts: " + pendingTake.trackNames.joinIntoString (", ")
                                                              + "\n  " + lastSyncInfo + "\n\n");
        const int number = t.number;
        scanTakesOnDisk();
        for (int i = 0; i < takes.size(); ++i) if (takes[i].number == number) { selectTake (i); break; }
        ++finishedTakes;
        return;
    }

    if (pendingTake.lengthSec < 0.5)
    {
        computerCapture.stop();
        pendingTake.folder.deleteRecursively();
        return;
    }
    pendingTake.reports.resize ((size_t) pendingTake.trackFiles.size());
    // automatic sync of a first take: against the backing track, or the click you played to
    if (pendingTake.backing.existsAsFile() || (pendingTake.clickUsed && pendingTake.bpm > 0))
    {
        lastSyncInfo = "sync: no click or backing - nothing to line up with";
        syncNote = lineUp (pendingTake.trackFiles, {}, pendingTake.backing, pendingTake.clickUsed ? pendingTake.bpm : 0.0, 0);
    }
    else lastSyncInfo = "sync: no click or backing - nothing to line up with";
    pendingTake.folder.getChildFile ("Timing log.txt").appendText (timingInfo + "\n  parts: " + pendingTake.trackNames.joinIntoString (", ")
                                                                  + "\n  " + lastSyncInfo + "\n\n");
    takes.add (pendingTake);
    sessionTakes.addIfNotAlreadyThere (pendingTake.number);
    selectTake (takes.size() - 1);
    syncDryFolder();
    ++finishedTakes;
    finishComputerCapture (takes.size() - 1);

    // which inputs actually got sound? (a guitar in the vocal input leaves the other track silent)
    InputCheck c;
    c.take = takes.size() - 1;
    for (int t = 0; t < juce::jmin (maxTracks, pendingTake.trackFiles.size()); ++t)
    {
        const auto& b = loaded[(size_t) t];
        const float pk = b.getNumSamples() > 0 ? b.getMagnitude (0, 0, b.getNumSamples()) : 0.0f;
        (pk < juce::Decibels::decibelsToGain (-45.0f) ? c.silent : c.active).push_back (t);
    }
    // does a vocal sound like a phone? (no lows and no highs: INST pressed on the mic input, a headset mic,
    // the wrong input, or the gain so low the voice is buried) - or is it simply recorded too quietly?
    for (int t : c.active)
    {
        if (t >= (int) session.tracks.size() || session.tracks[(size_t) t].source != SourceType::Vocal) continue;
        const auto& b = loaded[(size_t) t];
        const float pk = b.getMagnitude (0, 0, b.getNumSamples());
        if (pk < juce::Decibels::decibelsToGain (-26.0f)) { c.quiet.push_back (t); continue; }
        juce::IIRFilter lp1, lp2, hp1, hp2;
        lp1.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, 220.0));  lp2.setCoefficients (juce::IIRCoefficients::makeLowPass (sampleRate, 220.0));
        hp1.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, 4500.0)); hp2.setCoefficients (juce::IIRCoefficients::makeHighPass (sampleRate, 4500.0));
        double all = 0, lo = 0, hi = 0;
        const float* x = b.getReadPointer (0);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float l = lp2.processSingleSampleRaw (lp1.processSingleSampleRaw (x[i]));
            const float h = hp2.processSingleSampleRaw (hp1.processSingleSampleRaw (x[i]));
            all += (double) x[i] * x[i]; lo += (double) l * l; hi += (double) h * h;
        }
        const double loS = all > 0 ? lo / all : 1.0, hiS = all > 0 ? hi / all : 1.0;
        if (all > 0 && (loS < 0.004 || hiS < 0.0005 || (loS < 0.012 && hiS < 0.002))) c.thin.push_back (t);
    }
    c.pending = (! c.silent.empty() && ! c.active.empty()) || ! c.thin.empty() || ! c.quiet.empty();
    if (c.pending) inputCheck = c;
}

void AudioEngine::finishComputerCapture (int takeIndex)
{
    if (! computerCapture.isCapturing() && captureRaw == juce::File()) return;
    const double capStart = computerCapture.getStartWallMs();
    computerCapture.stop();
    const auto raw = captureRaw;
    captureRaw = juce::File();
    if (! raw.existsAsFile() || takeIndex < 0 || takeIndex >= takes.size()) return;

    const auto& t = takes.getReference (takeIndex);
    double fs = sampleRate;
    if (! t.trackFiles.isEmpty())
        if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (t.trackFiles[0]) }) fs = r->sampleRate;
    auto buf = loadResampled (raw, fs);
    raw.deleteFile();
    if (buf.getNumSamples() == 0 || buf.getMagnitude (0, buf.getNumSamples()) < juce::Decibels::decibelsToGain (-60.0f))
    {
        captureNote = "No sound came from the computer during this take (was YouTube playing?). Only your vocal was recorded.";
        return;
    }
    // line it up: the capture started a little before (or after) the take's first sample
    const long long offset = recordStartWallMs.load() > 0 && capStart > 0 ? (long long) ((recordStartWallMs.load() - capStart) * 0.001 * fs) : 0;
    const int len = (int) (t.lengthSec * fs);
    StemAudio sa;
    sa.name = "YouTube / computer sound";
    sa.left.assign ((size_t) len, 0.0f);
    sa.right.assign ((size_t) len, 0.0f);
    for (int i = 0; i < len; ++i)
    {
        const long long src = i + offset;
        if (src < 0 || src >= buf.getNumSamples()) continue;
        sa.left[(size_t) i] = buf.getSample (0, (int) src);
        sa.right[(size_t) i] = buf.getSample (buf.getNumChannels() > 1 ? 1 : 0, (int) src);
    }
    {
        // a YouTube song is mastered loud: sit it just under the vocal's standard level (-18 dB)
        double p = 0; long long cnt = 0;
        const int block = juce::jmax (1, (int) (fs * 0.4));
        std::vector<double> blocks;
        for (int s = 0; s + block <= len; s += block)
        {
            double e = 0;
            for (int i = 0; i < block; ++i) e += (double) sa.left[(size_t) (s + i)] * sa.left[(size_t) (s + i)] + (double) sa.right[(size_t) (s + i)] * sa.right[(size_t) (s + i)];
            blocks.push_back (e / (2.0 * block));
        }
        const double mx = blocks.empty() ? 0.0 : *std::max_element (blocks.begin(), blocks.end());
        for (auto e : blocks) if (e > mx * 0.01) { p += e; ++cnt; }
        const float rmsDb = cnt > 0 ? (float) (10.0 * std::log10 (p / (double) cnt + 1e-12)) : -22.0f;
        sa.gainDb = std::round (juce::jlimit (-24.0f, 6.0f, -22.0f - rmsDb) * 2.0f) / 2.0f;
    }
    const auto err = addStems (takeIndex, { sa }, "karaoke");
    captureNote = err.isNotEmpty() ? "Couldn't save the computer's sound: " + err
                : juce::String ("The YouTube / computer sound was recorded as its own track under your vocal - set its volume on the Mix tab.");
}

void AudioEngine::deleteTrack (int takeIndex, int track)
{
    if (state != State::Stopped) stop();
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto t = takes[takeIndex];
    if (track < 0 || track >= t.trackFiles.size()) return;
    if (t.trackFiles.size() == 1 && t.stems.empty()) { deleteTake (takeIndex); return; }
    // never really deleted: it moves to "Recently deleted" and Ctrl+Z (Undo) brings it back
    {
        Deleted d;
        d.from = t.trackFiles[track];
        d.to = trashFolder().getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + " - Take " + juce::String (t.number) + " - " + d.from.getFileName());
        trashFolder().createDirectory();
        if (! d.from.moveFileTo (d.to)) return;   // could not keep it safe: nothing happens
        d.takeNumber = t.number; d.track = track;
        d.name = track < t.trackNames.size() ? t.trackNames[track] : d.from.getFileNameWithoutExtension();
        d.source = track < t.sources.size() ? t.sources[track] : 0;
        d.atMs = juce::Time::getMillisecondCounterHiRes();
        trash.push_back (d);
    }
    t.trackFiles.remove (track);
    if (track < t.trackNames.size()) t.trackNames.remove (track);
    if (track < t.sources.size()) t.sources.remove (track);
    if (track < t.colours.size()) t.colours.remove (track);
    if (track < t.notes.size()) t.notes.remove (track);
    if (track < t.inputs.size()) t.inputs.remove (track);
    writeTakeMeta (t);
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == t.number) { selectTake (i); break; }
}

juce::File AudioEngine::trashFolder() const { return getSongFolder().getChildFile (".Recently deleted"); }

void AudioEngine::deleteTake (int takeIndex)
{
    if (state != State::Stopped) stop();
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    const auto t = takes[takeIndex];
    Deleted d;
    d.wholeTake = true;
    d.from = t.folder;
    d.to = trashFolder().getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + " - " + t.folder.getFileName());
    trashFolder().createDirectory();
    if (! t.folder.moveFileTo (d.to)) return;
    d.takeNumber = t.number;
    d.atMs = juce::Time::getMillisecondCounterHiRes();
    trash.push_back (d);
    scanTakesOnDisk();
    if (takes.size() > 0) selectTake (takes.size() - 1); else deselectTake();
}

bool AudioEngine::undoDelete()
{
    if (trash.empty()) return false;
    if (state != State::Stopped) stop();
    const auto d = trash.back();
    trash.pop_back();
    if (d.wholeTake)
    {
        auto back = d.from;
        int n = d.takeNumber;
        while (back.exists()) back = getSongFolder().getChildFile ("Take " + juce::String (++n));   // its number was used meanwhile
        if (! d.to.moveFileTo (back)) return false;
        scanTakesOnDisk();
        for (int i = 0; i < takes.size(); ++i) if (takes[i].folder == back) { selectTake (i); break; }
        return true;
    }
    if (! d.to.moveFileTo (d.from)) return false;
    for (int i = 0; i < takes.size(); ++i)
        if (takes[i].number == d.takeNumber)
        {
            auto t = takes[i];
            const int at = juce::jlimit (0, t.trackFiles.size(), d.track);
            t.trackFiles.insert (at, d.from);
            t.trackNames.insert (juce::jmin (at, t.trackNames.size()), d.name);
            t.sources.insert (juce::jmin (at, t.sources.size()), d.source);
            writeTakeMeta (t);
            scanTakesOnDisk();
            for (int k = 0; k < takes.size(); ++k) if (takes[k].number == d.takeNumber) { selectTake (k); break; }
            return true;
        }
    scanTakesOnDisk();
    return true;
}

bool AudioEngine::undoLast()
{
    // Ctrl+Z: whatever you did last - a deleted recording, or an edit on the timeline
    const bool del = ! trash.empty() && trash.back().atMs >= lastEditMs;
    if (del) return undoDelete();
    if (canUndoEdit()) { undoEdit(); return true; }
    return undoDelete();
}

void AudioEngine::deleteStem (int takeIndex, int stem)
{
    if (state != State::Stopped) stop();
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto t = takes[takeIndex];
    // the loaded list skips retired band parts: find the stem by file
    const auto shown = getStems();
    if (stem < 0 || stem >= (int) shown.size()) return;
    const auto file = shown[(size_t) stem].file;
    for (size_t i = 0; i < t.stems.size(); ++i)
        if (t.stems[i].file == file) { t.stems.erase (t.stems.begin() + (long) i); break; }
    if (t.trackFiles.isEmpty() && t.stems.size() <= 1) { deleteTake (takeIndex); return; }
    {
        trashFolder().createDirectory();
        file.moveFileTo (trashFolder().getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S") + " - Take " + juce::String (t.number) + " - " + file.getFileName()));
    }
    writeTakeMeta (t);
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == t.number) { selectTake (i); break; }
}

int AudioEngine::swapVocalGuitar (int takeIndex)
{
    if (state != State::Stopped) stop();
    if (takeIndex < 0 || takeIndex >= takes.size()) return -1;
    auto t = takes[takeIndex];
    auto isGtr = [] (SourceType s) { return s == SourceType::AcousticGuitarMic || s == SourceType::AcousticGuitarDI || s == SourceType::ElectricGuitarDI; };
    int v = -1, g = -1;
    for (int i = 0; i < t.sources.size() && i < t.trackNames.size(); ++i)
    {
        if ((SourceType) t.sources[i] == SourceType::Vocal && v < 0) v = i;
        else if (isGtr ((SourceType) t.sources[i]) && g < 0) g = i;
    }
    if (v < 0 || g < 0) return -1;
    t.trackNames.getReference (v).swapWith (t.trackNames.getReference (g));
    t.sources.swap (v, g);
    writeTakeMeta (t);
    {
        const juce::ScopedLock sl (lock);
        if (v < maxTracks && g < maxTracks)
        {
            std::swap (settings[(size_t) v], settings[(size_t) g]);
            strips[(size_t) v].setSettings (settings[(size_t) v]);
            strips[(size_t) g].setSettings (settings[(size_t) g]);
        }
    }
    // the next takes: the vocal is in the input the guitar track was recorded from
    auto s = session;
    int vocalIn = -1;
    if (v < (int) s.tracks.size() && g < (int) s.tracks.size())
    {
        std::swap (s.tracks[(size_t) v].inputChannel, s.tracks[(size_t) g].inputChannel);
        for (auto& tr : s.tracks) if (tr.source == SourceType::Vocal) vocalIn = tr.inputChannel;
        session.tracks = s.tracks;   // same sources, so the chains are kept
    }
    mixDirty = true;
    const int number = t.number;
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == number) { selectTake (i); break; }
    sendChangeMessage();
    return vocalIn;
}

void AudioEngine::keepOnlyTrack (int takeIndex, int track, SourceType source, const juce::String& name)
{
    if (state != State::Stopped) stop();
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto t = takes[takeIndex];
    if (track < 0 || track >= t.trackFiles.size()) return;
    const auto keep = t.trackFiles[track];
    for (int i = 0; i < t.trackFiles.size(); ++i) if (i != track) t.trackFiles[i].deleteFile();
    const auto renamed = t.folder.getChildFile (juce::File::createLegalFileName (name) + ".wav");
    if (renamed != keep) { renamed.deleteFile(); keep.moveFileTo (renamed); }
    t.sources.clear();
    t.sources.add ((int) source);
    writeTakeMeta (t);

    // next takes record the same way: this input, this kind of source
    auto s = session;
    TrackSetup tr;
    tr.name = name.toStdString();
    tr.source = source;
    tr.inputChannel = track < (int) session.tracks.size() ? session.tracks[(size_t) track].inputChannel : track;
    s.tracks = { tr };
    s.mode = source == SourceType::Vocal ? RecordingMode::VocalOnly : RecordingMode::GuitarOnly;
    s.bleedCancel = false;
    setSession (s);

    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == t.number) { selectTake (i); break; }
}

double AudioEngine::getPositionSec() const { return (double) position.load() / sampleRate; }

double AudioEngine::getCountInRemainingBeats() const
{
    if (state != State::CountIn || session.bpm <= 0) return 0;
    return (double) countInSamples.load() / (60.0 / session.bpm * sampleRate);
}

void AudioEngine::startSoundCheck (double seconds)
{
    if (state != State::Stopped) stop();
    const juce::ScopedLock sl (lock);
    checkTarget = (long long) (seconds * sampleRate);
    for (auto& b : checkBuffers) b.assign ((size_t) checkTarget, 0.0f);
    checkFill = 0;
    soundCheckReady = false;
    scanning = false;
    state = State::SoundCheck;
    sendChangeMessage();
}

void AudioEngine::startInputScan (double seconds)
{
    if (state != State::Stopped) stop();
    const juce::ScopedLock sl (lock);
    checkTarget = (long long) (seconds * sampleRate);
    for (auto& b : checkBuffers) b.assign ((size_t) checkTarget, 0.0f);
    scanBuffers.assign (activeInputs.size(), std::vector<float> ((size_t) checkTarget, 0.0f));
    scanResults.clear();
    checkFill = 0;
    scanReady = false;
    scanning = true;
    state = State::SoundCheck;
    sendChangeMessage();
}

std::vector<TakeReport> AudioEngine::getSoundCheckResults() const
{
    const juce::ScopedLock sl (lock);
    return checkResults;
}

// ============================================================== takes

void AudioEngine::deselectTake()
{
    if (state != State::Stopped) stop();
    {
        const juce::ScopedLock sl (lock);
        for (auto& b : loaded) b.setSize (0, 0);
        loadedTracks = 0;
        loadedStems.clear();
        selectedTake = -1;
        position = 0;
        loadedLength = backing.getNumSamples();
    }
    sendChangeMessage();
}

void AudioEngine::scanTakesOnDisk()
{
    if (state != State::Stopped) return;
    const juce::ScopedLock sl (lock);
    takes.clear();
    selectedTake = -1;
    loadedLength = 0;
    for (auto& b : loaded) b.setSize (0, 0);

    auto folder = getSongFolder();
    auto dirs = folder.findChildFiles (juce::File::findDirectories, false, "Take *");
    std::sort (dirs.begin(), dirs.end(), [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().fromFirstOccurrenceOf (" ", false, false).getIntValue()
                      < b.getFileName().fromFirstOccurrenceOf (" ", false, false).getIntValue(); });

    for (auto& d : dirs)
    {
        Take t;
        t.folder = d;
        t.number = d.getFileName().fromFirstOccurrenceOf (" ", false, false).getIntValue();
        t.recorded = d.getCreationTime();
        const auto meta = juce::JSON::parse (d.getChildFile ("take.json"));
        {
            const auto ed = juce::JSON::parse (d.getChildFile ("edits.json"));
            if (auto* arr = ed.getArray())
                for (auto& v : *arr)
                {
                    TimelineEdit e;
                    e.type = (TimelineEdit::Type) (int) v.getProperty ("type", 0);
                    e.start = (double) v.getProperty ("start", 0.0);
                    e.end = (double) v.getProperty ("end", 0.0);
                    e.track = (int) v.getProperty ("track", -1);
                    e.shift = (double) v.getProperty ("shift", 0.0);
                    t.edits.push_back (e);
                }
        }
        t.bpm = (double) meta.getProperty ("bpm", 0.0);
        t.clickUsed = (bool) meta.getProperty ("click", false);
        t.backing = juce::File (meta.getProperty ("backing", juce::String()).toString());
        t.backingGainDb = (float) (double) meta.getProperty ("backingGainDb", -6.0);
        if (const auto v = meta.getProperty ("video", juce::String()).toString(); juce::File::isAbsolutePath (v)) t.video = juce::File (v);
        t.mode = meta.getProperty ("mode", juce::String()).toString();
        if (auto* src = meta["sources"].getArray()) for (auto& v : *src) t.sources.add ((int) v);
        if (auto* cl = meta["colours"].getArray()) for (auto& v : *cl) t.colours.add ((int) v);
        if (auto* nl = meta["notes"].getArray()) for (auto& v : *nl) t.notes.add (v.toString());
        if (auto* il = meta["inputs"].getArray()) for (auto& v : *il) t.inputs.add ((int) v);
        t.songNotes = meta["songNotes"].toString();
        t.title = meta["title"].toString(); t.session = meta["session"].toString(); t.artist = meta["artist"].toString();
        t.chainApplied = (bool) meta.getProperty ("chainApplied", false);
        t.bandDone = (bool) meta.getProperty ("bandDone", false);
        t.exported = (bool) meta.getProperty ("exported", false);
        if (auto* st = meta["stems"].getArray())
            for (auto& v : *st)
            {
                Stem stem;
                stem.name = v["name"].toString();
                stem.file = d.getChildFile (v["file"].toString());
                stem.group = v["group"].toString();
                stem.gainDb = (float) (double) v.getProperty ("gainDb", 0.0);
                stem.pan = (float) (double) v.getProperty ("pan", 0.0);
                stem.mute = (bool) v.getProperty ("mute", false);
                stem.isVocal = (bool) v.getProperty ("isVocal", false);
                if (auto* rk = v["rack"].getArray()) for (auto& m : *rk) stem.rack.push_back (SettingsIO::moduleFromVar (m));
                stem.rackName = v.getProperty ("rackName", juce::String()).toString();
                if (stem.file.existsAsFile()) t.stems.push_back (stem);
            }

        // a recording that should be here but isn't (a replace that failed half-way in an older version): it comes back
        // from the copy kept next to it - the finished temp file, 'Before sync' or 'Original recordings'
        if (auto* order = meta["tracks"].getArray())
            for (auto& v : *order)
            {
                const auto f = d.getChildFile (v.toString());
                if (f.existsAsFile() || v.toString().isEmpty()) continue;
                const auto base = f.getFileNameWithoutExtension();
                for (auto& c : { d.getChildFile (base + ".clean.tmp"), d.getChildFile (base + ".bleed.tmp"), d.getChildFile (base + ".sync.tmp"),
                                 d.getChildFile (base + ".align.tmp"), d.getChildFile ("Before sync").getChildFile (f.getFileName()),
                                 d.getChildFile ("Original recordings").getChildFile (f.getFileName()) })
                    if (c.existsAsFile() && c.getSize() > 1000)
                    {
                        const bool isTemp = c.getFileExtension() == ".tmp";
                        if (isTemp ? c.moveFileTo (f) : c.copyFileTo (f)) break;
                    }
            }
        auto files = d.findChildFiles (juce::File::findFiles, false, "*.wav");
        files.sort();
        // keep the take's own track order (vocal, guitar, bass...) so each file meets its own kind and chain
        juce::Array<juce::File> ordered;
        if (auto* order = meta["tracks"].getArray())
            for (auto& v : *order)
                for (auto& f : files)
                    if (f.getFileName() == v.toString() && ! ordered.contains (f)) ordered.add (f);
        if (ordered.isEmpty())
          for (auto& tr : session.tracks)
            for (auto& f : files)
                if (f.getFileNameWithoutExtension() == juce::File::createLegalFileName (juce::String (tr.name)) && ! ordered.contains (f))
                    ordered.add (f);
        for (auto& f : files) if (! ordered.contains (f)) ordered.add (f);
        files = ordered;
        for (auto& f : files)
        {
            t.trackFiles.add (f);
            t.trackNames.add (f.getFileNameWithoutExtension());
            if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) })
                t.lengthSec = juce::jmax (t.lengthSec, (double) r->lengthInSamples / r->sampleRate);
        }
        if (auto* nm = meta["names"].getArray())
            if (nm->size() == t.trackNames.size())
                for (int k = 0; k < nm->size(); ++k) if ((*nm)[k].toString().isNotEmpty()) t.trackNames.set (k, (*nm)[k].toString());
        for (auto& st : t.stems)
            if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (st.file) })
                t.lengthSec = juce::jmax (t.lengthSec, (double) r->lengthInSamples / r->sampleRate);
        if (t.trackFiles.isEmpty() && t.stems.empty()) continue;
        t.reports.resize ((size_t) t.trackFiles.size());
        takes.add (t);
    }
    syncDryFolder();
    sendChangeMessage();
}

juce::File AudioEngine::getDryFolder() const
{
    // a Colab keeps its dry recordings inside the shared song: Colab song / Dry Original recordings
    // the safety copy of every recording (kept even if a take or song is deleted) lives out of the way, in
    // SpasiX Studio / Backup of recordings - Exports only holds files you exported yourself (no duplicates there)
    return colabFolder != juce::File() ? colabFolder.getChildFile ("Dry Original recordings") : Library::root().getChildFile ("Backup of recordings");
}

void AudioEngine::setColab (const juce::File& sharedSongFolder, const juce::String& person)
{
    stop();
    if (mixDirty) saveMix();
    if (colabFolder == juce::File()) soloSongName = songName;
    colabFolder = sharedSongFolder;
    colabPerson = person.trim();
    songName = juce::String();   // force a fresh load
    setSongName (sharedSongFolder.getFileName());
}

void AudioEngine::leaveColab()
{
    if (colabFolder == juce::File()) return;
    stop();
    if (mixDirty) saveMix();
    colabFolder = juce::File();
    colabPerson.clear();
    songName = juce::String();
    setSongName (soloSongName.isNotEmpty() ? soloSongName : juce::String ("My Song"));
}

void AudioEngine::syncDryFolder()
{
    // every recorded take, exactly as recorded, in the backup folder:
    // "Song - Take 3 - Lead Vocal - 2026-12-01.wav" (the day it was recorded). Kept for good - deleting a take or a song
    // never deletes these. Hard links on NTFS: the same file under a second name, so it costs no extra disk space.
    std::vector<std::pair<juce::File, juce::File>> todo;
    const auto dry = getDryFolder();
    const auto song = juce::File::createLegalFileName (songName);
    if (Library::isUnnamed (songName)) return;   // an unnamed song is not filed yet - it is, once you name it
    for (int i = 0; i < takes.size(); ++i)
    {
        const auto& t = takes.getReference (i);
        const auto when = Library::dateStamp (t.folder.getCreationTime());
        for (auto& f : dryOriginals (i))
            if (f.existsAsFile())
                todo.push_back ({ f, dry.getChildFile (juce::File::createLegalFileName (song + " - Take " + juce::String (t.number) + " - "
                                                                                       + f.getFileNameWithoutExtension() + " - " + when) + f.getFileExtension()) });
    }
    juce::Thread::launch ([todo, dry]
    {
        if (! todo.empty()) dry.createDirectory();
        for (auto& [src, dst] : todo)
        {
            if (dst.existsAsFile()) continue;   // already filed (and never replaced)
            linkOrCopy (src, dst);
        }
    });
}

juce::File AudioEngine::writeClaudePack (int takeIndex, juce::String& info)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) { info = "Pick a take first."; return {}; }
    const auto t = takes[takeIndex];
    const auto dir = Library::exportsRoot().getChildFile ("For Claude");
    dir.createDirectory();
    const auto zipFile = dir.getChildFile (juce::File::createLegalFileName (songName + " - Take " + juce::String (t.number) + " - for Claude - "
                                                                           + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M")) + ".zip");
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix-claude-" + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
    tmp.createDirectory();
    juce::ZipFile::Builder zip;
    auto addText = [&] (const juce::String& name, const juce::String& text)
    {
        const auto f = tmp.getChildFile (name);
        f.replaceWithText (text);
        zip.addFile (f, 9, name);
    };
    // audio: FLAC 24-bit (lossless, about half the size of WAV)
    auto addAudio = [&] (const juce::File& src, const juce::String& name)
    {
        std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (src) };
        if (r == nullptr || r->lengthInSamples <= 0) return;
        const auto f = tmp.getChildFile (name + ".flac");
        f.getParentDirectory().createDirectory();
        juce::FlacAudioFormat flac;
        auto w = makeWriter (flac, f, r->sampleRate, (int) r->numChannels, 24);
        if (w == nullptr || ! w->writeFromAudioReader (*r, 0, r->lengthInSamples)) return;
        w.reset();
        zip.addFile (f, 0, name + ".flac");
    };

    juce::String report;
   #ifdef SPASIX_BUILD_NUMBER
    report << "SpasiX Studio v0.3." << (int) SPASIX_BUILD_NUMBER << " - report for Claude\n";
   #else
    report << "SpasiX Studio - report for Claude\n";
   #endif
    report << "Made " << juce::Time::getCurrentTime().toString (true, true) << "\n\n"
           << "SONG: " << songName << "   TAKE " << t.number << "  (" << juce::String (t.lengthSec, 1) << " s, recorded " << t.recorded.toString (true, true) << ")\n"
           << "take tempo " << juce::String (t.bpm, 2) << " bpm, recorded to the click: " << (t.clickUsed ? "yes" : "no") << ", mode " << t.mode << "\n"
           << "tracks:\n";
    for (int i = 0; i < t.trackFiles.size(); ++i)
    {
        std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (t.trackFiles[i]) };
        juce::Range<float> lv[2];
        if (r != nullptr) r->readMaxLevels (0, r->lengthInSamples, lv, (int) juce::jmin (2u, r->numChannels));
        const float pk = juce::jmax (std::abs (lv[0].getStart()), std::abs (lv[0].getEnd()));
        report << "  " << (i + 1) << ". " << (i < t.trackNames.size() ? t.trackNames[i] : t.trackFiles[i].getFileName())
               << "  peak " << juce::String (juce::Decibels::gainToDecibels (pk, -120.0f), 1) << " dBFS" << (pk < 0.001f ? "  (SILENT - nothing on its input)" : "") << "\n";
        if (i < t.notes.size() && t.notes[i].isNotEmpty()) report << "     notes: " << t.notes[i].replace ("\n", "\n            ") << "\n";
    }
    if (t.songNotes.isNotEmpty()) report << "NOTES ON THE TAKE: " << t.songNotes << "\n";
    report << "edits on the timeline: " << (int) t.edits.size() << "\n\n";
    {
        auto* d = deviceManager.getCurrentAudioDevice();
        const auto setup = deviceManager.getAudioDeviceSetup();
        report << "AUDIO SETUP NOW\n";
        if (d != nullptr)
            report << "  driver " << d->getTypeName() << " | in: " << setup.inputDeviceName << " | out: " << setup.outputDeviceName << "\n"
                   << "  " << juce::String (d->getCurrentSampleRate(), 0) << " Hz, buffer " << d->getCurrentBufferSizeSamples()
                   << " | reported delay in " << juce::String (1000.0 * d->getInputLatencyInSamples() / sampleRate, 1) << " ms, out "
                   << juce::String (1000.0 * d->getOutputLatencyInSamples() / sampleRate, 1) << " ms\n"
                   << "  xruns " << d->getXRunCount() << "\n";
        report << "  bluetooth " << (isBluetoothOutput() ? "yes" : "no") << ", tapped headphone delay " << juce::String (measuredLatencyMs.load(), 1) << " ms\n"
               << "  measured recording delay " << juce::String (getRoundTripMs(), 1) << " ms (stored " << juce::String (roundTripMs.load(), 1)
               << " ms for " << roundTripKey << ")\n"
               << "  learned sync " << juce::String (learnedSyncMs.load(), 1) << " ms\n\n";
        report << "SESSION (the REC lines now)\n  tempo " << juce::String (session.bpm, 2) << " bpm, " << session.beatsPerBar << "/4, click "
               << (clickOn ? "on" : "off") << ", count-in " << (countInOn ? "on" : "off") << "\n";
        const auto names = d != nullptr ? d->getInputChannelNames() : juce::StringArray();
        for (auto& tr : session.tracks)
            report << "  - " << tr.name << " | input " << (tr.inputChannel + 1) << (tr.inputChannel >= 0 && tr.inputChannel < names.size() ? " (" + names[tr.inputChannel] + ")" : juce::String())
                   << " | " << (tr.armed ? "ON" : "OFF") << "\n";
    }
    addText ("Report.txt", report);
    for (auto* n : { "Timing log.txt", "Recording log.txt", "take.json", "exports.json" })
        if (t.folder.getChildFile (n).existsAsFile()) zip.addFile (t.folder.getChildFile (n), 9, n);
    for (auto& f : t.folder.findChildFiles (juce::File::findFiles, false, "*.json;*.txt;*.xml"))
        if (! f.getFileName().equalsIgnoreCase ("take.json") && ! f.getFileName().equalsIgnoreCase ("exports.json")
            && ! f.getFileName().endsWith ("log.txt")) zip.addFile (f, 9, "take files/" + f.getFileName());
    for (int i = 0; i < t.trackFiles.size(); ++i)
        addAudio (t.trackFiles[i], "tracks/" + juce::String (i + 1) + " - " + juce::File::createLegalFileName (i < t.trackNames.size() ? t.trackNames[i] : t.trackFiles[i].getFileNameWithoutExtension()));
    for (auto* sub : { "Before sync", "Original recordings" })
        for (auto& f : t.folder.getChildFile (sub).findChildFiles (juce::File::findFiles, false, "*.wav"))
            addAudio (f, juce::String (sub) + "/" + f.getFileNameWithoutExtension());
    {
        juce::FileOutputStream out (zipFile);
        if (! out.openedOk() || (out.truncate(), ! zip.writeToStream (out, nullptr))) { tmp.deleteRecursively(); info = "Couldn't write " + zipFile.getFullPathName(); return {}; }
    }
    tmp.deleteRecursively();
    info = zipFile.getFileName() + "  (" + juce::File::descriptionOfSizeInBytes (zipFile.getSize()) + ")";
    return zipFile;
}

bool AudioEngine::selectTake (int index)
{
    if (index < 0 || index >= takes.size()) return false;
    if (index != selectedTake) { redoEdits.clear(); autoUndo.clear(); autoRedo.clear(); }

    std::array<juce::AudioBuffer<float>, maxTracks> fresh;
    long long len = 0;
    const auto& t = takes.getReference (index);
    for (int i = 0; i < juce::jmin (maxTracks, t.trackFiles.size()); ++i)
    {
        // imported takes may use another sample rate than the device: resample on load
        auto b = loadResampled (t.trackFiles[i], sampleRate);
        if (b.getNumSamples() == 0) continue;
        applyEdits (b, sampleRate, t.edits, i);
        fresh[(size_t) i].setSize (1, b.getNumSamples());
        fresh[(size_t) i].copyFrom (0, 0, b, 0, 0, b.getNumSamples());
        len = juce::jmax (len, (long long) b.getNumSamples());
    }

    if (t.backing.existsAsFile() && t.backing != backingFile)
    {
        session.backingGainDb = t.backingGainDb;
        loadBackingTrack (t.backing);
    }

    loadStemsForTake (t);

    const juce::ScopedLock sl (lock);
    for (int i = 0; i < maxTracks; ++i) loaded[(size_t) i] = std::move (fresh[(size_t) i]);
    loadedTracks = juce::jmin (maxTracks, t.trackFiles.size());
    loadedLength = juce::jmax (len, (long long) backing.getNumSamples());
    for (auto& st : loadedStems) loadedLength = juce::jmax (loadedLength, (long long) st->buffer.getNumSamples());
    selectedTake = index;
    liveRoles = rolesFor (takes[index]);
    liveGroups = groupsFor (takes[index], settings);
    {
        auto lanes = loadAutomation (takes[index]);
        const juce::ScopedLock sl (lock);
        autoLanes = std::move (lanes);
    }
    liveGuitarMic = false;
    for (int i = 0; i < maxTracks && i < takes[index].sources.size(); ++i)
        if (liveRoles[(size_t) i] == Balancer::Guitar && (SourceType) takes[index].sources[i] == SourceType::AcousticGuitarMic) liveGuitarMic = true;
    bleed.reset(); bleed2.reset();
    balancer.reset();
    position = 0;
    sendChangeMessage();
    return true;
}

const juce::AudioBuffer<float>* AudioEngine::getLoadedTrack (int track) const
{
    if (track < 0 || track >= maxTracks || loaded[(size_t) track].getNumSamples() == 0) return nullptr;
    return &loaded[(size_t) track];
}

// ============================================================== offline rendering

// ============================================================== versions

juce::String AudioEngine::describeCurrentSound() const
{
    juce::StringArray parts;
    const int sel = selectedTake;
    const int n = sel >= 0 && sel < takes.size() ? juce::jmin ((int) maxTracks, takes[sel].trackFiles.size()) : 0;
    for (int t = 0; t < n; ++t)
    {
        const auto& s = settings[(size_t) t];
        const auto rack = s.inserts.empty() ? toRack (s).inserts : s.inserts;
        const bool fx = std::any_of (rack.begin(), rack.end(), [] (const ModuleSettings& m) { return ! m.bypass; });
        parts.add (fx ? (s.chainName.empty() ? juce::String ("custom") : juce::String (s.chainName)) : juce::String ("dry"));
    }
    bool anyFx = false;
    for (auto& p : parts) anyFx |= p != "dry";
    if (parts.isEmpty()) return "My sound";
    return anyFx ? parts.joinIntoString (" + ") : juce::String ("No presets (dry mix)");
}

juce::File AudioEngine::saveVersion (int takeIndex, const juce::String& name, bool autoName)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return {};
    const auto dir = takes[takeIndex].folder.getChildFile ("Versions");
    dir.createDirectory();
    auto o = SettingsIO::obj();
    juce::Array<juce::var> tr;
    {
        const juce::ScopedLock sl (lock);
        for (auto& st : settings) tr.add (SettingsIO::toVar (st));
    }
    SettingsIO::set (o, "name", name);
    SettingsIO::set (o, "auto", autoName);
    SettingsIO::set (o, "saved", juce::Time::getCurrentTime().toISO8601 (true));
    SettingsIO::set (o, "tracks", tr);
    SettingsIO::set (o, "master", SettingsIO::toVar (masterSettings));
    SettingsIO::set (o, "balance", balanceOn.load());
    SettingsIO::set (o, "bleed", session.bleedCancel);
    // an automatic version with the same sound is updated, not duplicated
    juce::File f;
    if (autoName)
        for (auto& v : getVersions (takeIndex))
            if (! v.original && v.name == name) { f = v.file; SettingsIO::set (o, "favourite", v.favourite); break; }
    if (f == juce::File()) f = dir.getNonexistentChildFile ("version", ".json", false);
    f.replaceWithText (juce::JSON::toString (o));
    return f;
}

std::vector<AudioEngine::Version> AudioEngine::getVersions (int takeIndex) const
{
    std::vector<Version> out;
    if (takeIndex < 0 || takeIndex >= takes.size()) return out;
    Version orig;
    orig.name = "Original - as recorded (dry)";
    orig.saved = takes[takeIndex].recorded;
    orig.original = true;
    out.push_back (orig);
    std::vector<Version> rest;
    for (auto& f : takes[takeIndex].folder.getChildFile ("Versions").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        const auto o = juce::JSON::parse (f);
        if (! o.isObject()) continue;
        Version v;
        v.file = f;
        v.name = o["name"].toString();
        v.saved = juce::Time::fromISO8601 (o["saved"].toString());
        v.favourite = (bool) o["favourite"];
        rest.push_back (v);
    }
    std::sort (rest.begin(), rest.end(), [] (const Version& a, const Version& b)
    {
        if (a.favourite != b.favourite) return a.favourite;
        return a.saved > b.saved;
    });
    out.insert (out.end(), rest.begin(), rest.end());
    return out;
}

std::array<ChannelSettings, AudioEngine::maxTracks> AudioEngine::settingsOfVersion (const Version& v) const
{
    std::array<ChannelSettings, maxTracks> out;
    for (auto& s : out) { s.hpfOn = false; s.compOn = false; }   // the original: clean
    if (v.original) { for (int t = 0; t < maxTracks; ++t) { out[(size_t) t].faderDb = settings[(size_t) t].faderDb; } return out; }
    const auto o = juce::JSON::parse (v.file);
    if (auto* arr = o["tracks"].getArray())
        for (int i = 0; i < juce::jmin ((int) maxTracks, arr->size()); ++i) out[(size_t) i] = SettingsIO::channelFromVar (arr->getReference (i));
    return out;
}

bool AudioEngine::loadVersion (int takeIndex, const Version& v)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return false;
    const auto all = settingsOfVersion (v);
    for (int t = 0; t < maxTracks; ++t) setTrackSettings (t, all[(size_t) t]);
    if (! v.original)
    {
        const auto o = juce::JSON::parse (v.file);
        if (o.hasProperty ("master")) setMasterSettings (SettingsIO::masterFromVar (o["master"]));
        if (o.hasProperty ("balance")) balanceOn = (bool) o["balance"];
    }
    mixDirty = true;
    sendChangeMessage();
    return true;
}

void AudioEngine::renameVersion (const Version& v, const juce::String& name)
{
    if (v.original || ! v.file.existsAsFile()) return;
    auto o = juce::JSON::parse (v.file);
    if (auto* d = o.getDynamicObject()) { d->setProperty ("name", name); d->setProperty ("auto", false); v.file.replaceWithText (juce::JSON::toString (o)); }
}

void AudioEngine::setVersionFavourite (const Version& v, bool fav)
{
    if (v.original || ! v.file.existsAsFile()) return;
    auto o = juce::JSON::parse (v.file);
    if (auto* d = o.getDynamicObject()) { d->setProperty ("favourite", fav); v.file.replaceWithText (juce::JSON::toString (o)); }
}

std::array<int, AudioEngine::maxTracks> AudioEngine::rolesFor (const Take& t) const
{
    std::array<int, maxTracks> roles {};
    for (int i = 0; i < maxTracks; ++i)
    {
        const auto src = i < t.sources.size() ? (SourceType) t.sources[i]
                       : i < (int) session.tracks.size() ? session.tracks[(size_t) i].source : SourceType::Generic;
        roles[(size_t) i] = src == SourceType::Vocal ? Balancer::Vocal
                          : (src == SourceType::AcousticGuitarDI || src == SourceType::AcousticGuitarMic || src == SourceType::ElectricGuitarDI) ? Balancer::Guitar
                          : Balancer::Other;
    }
    return roles;
}

juce::AudioBuffer<float> AudioEngine::renderMix (int takeIndex, std::function<bool (float)> progress, const std::array<ChannelSettings, maxTracks>* trackSettings,
                                                bool raw, int onlyTrack, bool withPlugins)
{
    juce::AudioBuffer<float> out;
    if (takeIndex < 0 || takeIndex >= takes.size()) return out;
    const auto t = takes[takeIndex];

    std::vector<juce::AudioBuffer<float>> tracks;
    double fs = sampleRate;
    int len = 0;
    // the dry sound is the recording EXACTLY as recorded: the originals, never the AI's cleaned copies
    const auto sourceFiles = raw ? dryOriginals (takeIndex) : t.trackFiles;
    for (auto& f : sourceFiles)
    {
        std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) };
        juce::AudioBuffer<float> b;
        if (r != nullptr)
        {
            b.setSize (1, (int) r->lengthInSamples);
            r->read (&b, 0, (int) r->lengthInSamples, 0, true, false);
            fs = r->sampleRate;
        }
        applyEdits (b, fs, t.edits, (int) tracks.size());
        len = juce::jmax (len, b.getNumSamples());
        tracks.push_back (std::move (b));
    }

    std::vector<juce::AudioBuffer<float>> stemAudio;
    for (const auto& st : t.stems)
    {
        stemAudio.push_back (loadResampled (st.file, fs));
        applyEdits (stemAudio.back(), fs, t.edits, -1);
        len = juce::jmax (len, stemAudio.back().getNumSamples());
    }
    juce::AudioBuffer<float> backingAudio;
    if (t.backing.existsAsFile())
    {
        backingAudio = loadResampled (t.backing, fs);
        applyEdits (backingAudio, fs, t.edits, -1);
        len = juce::jmax (len, backingAudio.getNumSamples());
    }

    // tail for reverb/delay
    const int tail = (int) (fs * 3.0);
    out.setSize (2, len + tail);
    out.clear();

    const int block = 1024;
    std::array<ChannelStrip, maxTracks> offline;
    BleedCanceller offlineBleed;
    offlineBleed.prepare (fs);
    SessionSetup s;
    {
        const juce::ScopedLock sl (lock);
        s = session;
        for (int i = 0; i < maxTracks; ++i)
        {
            auto cs = trackSettings != nullptr ? (*trackSettings)[(size_t) i] : settings[(size_t) i];
            if (raw)
            {
                // the recording as it is: no effects at all, only its volume, pan and mute
                // (one track on its own - the dry track files for a producer - not even that: as recorded, centred)
                ChannelSettings clean;
                clean.hpfOn = false; clean.compOn = false;
                clean.faderDb = onlyTrack >= 0 ? 0.0f : cs.faderDb; clean.pan = onlyTrack >= 0 ? 0.0f : cs.pan; clean.mute = cs.mute;
                cs = clean;
            }
            if (withPlugins && ! raw && pluginSound.load() && ! trackPlugins[(size_t) i].empty())
            {
                ChannelSettings clean;   // plugin sound: the dry track goes to its plugins
                clean.hpfOn = false; clean.compOn = false;
                clean.faderDb = cs.faderDb; clean.pan = cs.pan; clean.mute = cs.mute;
                cs = clean;
            }
            if (onlyTrack >= 0) cs.mute = (i != onlyTrack);
            offline[(size_t) i].prepare (fs, block);
            offline[(size_t) i].setSettings (cs);
        }
    }

    // bleed cleaning follows what each track of THIS take is (not the current setup)
    const auto roles = rolesFor (t);
    int refTrack = -1, micTrack = -1;
    if (s.bleedCancel && ! raw)
        for (int i = 0; i < (int) tracks.size() && i < maxTracks; ++i)
        {
            if (roles[(size_t) i] == Balancer::Guitar && refTrack < 0) refTrack = i;
            else if (roles[(size_t) i] == Balancer::Vocal && micTrack < 0) micTrack = i;
        }
    const bool guitarMic = refTrack >= 0 && refTrack < t.sources.size() && (SourceType) t.sources[refTrack] == SourceType::AcousticGuitarMic;
    BleedCanceller vocalOutOfGuitar;
    vocalOutOfGuitar.prepare (fs);
    std::vector<float> guitarRaw ((size_t) block, 0.0f);

    bool anySolo = false;
    for (int i = 0; i < maxTracks; ++i) anySolo |= trackSolo[(size_t) i].load();
    for (auto& st : t.stems) anySolo |= st.solo;

    const bool balance = balanceOn.load() && ! raw;
    Balancer offlineBalancer;
    offlineBalancer.prepare (fs);
    const int numT = juce::jmin ((int) tracks.size(), (int) maxTracks);
    std::vector<std::vector<float>> works ((size_t) numT, std::vector<float> ((size_t) block, 0.0f));
    // exports: the tracks' plugins render too (the live sound skips them meanwhile)
    std::unique_ptr<juce::ScopedLock> pluginHold;
    bool anyPlugins = false;
    if (withPlugins && ! raw && pluginSound.load())
    {
        pluginHold = std::make_unique<juce::ScopedLock> (pluginLock);
        for (int i = 0; i < numT; ++i) anyPlugins |= ! trackPlugins[(size_t) i].empty();
        if (anyPlugins)
        {
            pluginsOffline = true;
            for (int i = 0; i < numT; ++i)
                for (auto& s2 : trackPlugins[(size_t) i]) if (s2->instance) { s2->instance->prepareToPlay (fs, block); s2->instance->reset(); }
        }
    }
    // groups and the shared room (not for the dry / raw sound or a single track's render)
    const bool offGroups = ! raw && onlyTrack < 0;
    std::array<spasix::GroupBus, spasix::numGroups> offBus;
    std::array<spasix::GroupSettings, spasix::numGroups> offGs;
    spasix::SharedRoom offRoom;
    std::array<int, maxTracks> offGroupOf {};
    bool offAnyGroupSolo = false;
    {
        const juce::ScopedLock sl (lock);
        offGs = groupSettings;
        offRoom.prepare (fs, block);
        offRoom.set (roomSettings);
        offGroupOf = groupsFor (t, trackSettings != nullptr ? *trackSettings : settings);
    }
    for (int g = 0; g < spasix::numGroups; ++g) { offBus[(size_t) g].prepare (fs); offBus[(size_t) g].set (offGs[(size_t) g]); offAnyGroupSolo |= offGs[(size_t) g].solo; }
    juce::AudioBuffer<float> offGroupBuf (2 * spasix::numGroups, block);
    if (offGroups) for (int i = 0; i < numT; ++i) offline[(size_t) i].setRoomBus (offRoom.isOn() ? offRoom.sendBuffer() : nullptr);
    // automation of THIS take (the dry / raw sound and single-track renders don't move)
    const bool offAuto = ! raw && onlyTrack < 0 && automationOn.load();
    AutoLanes offLanes;
    if (offAuto)
    {
        if (takeIndex == selectedTake) { const juce::ScopedLock sl (lock); offLanes = autoLanes; }
        else offLanes = loadAutomation (t);
    }
    std::vector<float> plL ((size_t) block), plR ((size_t) block);
    juce::MidiBuffer plMidi;
    juce::AudioBuffer<float> plWork (8, block);
    for (int pos = 0; pos < len + tail; pos += block)
    {
        const int n = juce::jmin (block, len + tail - pos);
        std::array<float*, maxTracks> ins {};
        for (int i = 0; i < numT; ++i)
        {
            auto& w = works[(size_t) i];
            std::fill (w.begin(), w.end(), 0.0f);
            const auto& b = tracks[(size_t) i];
            const int avail = juce::jlimit (0, n, b.getNumSamples() - pos);
            if (avail > 0) std::copy (b.getReadPointer (0) + pos, b.getReadPointer (0) + pos + avail, w.begin());
            ins[(size_t) i] = w.data();
        }
        if (micTrack >= 0 && refTrack >= 0 && micTrack < numT && refTrack < numT)
        {
            // guitar out of the vocal mic (the guitar line is the reference) ...
            std::copy (works[(size_t) refTrack].begin(), works[(size_t) refTrack].begin() + n, guitarRaw.begin());
            offlineBleed.process (works[(size_t) micTrack].data(), guitarRaw.data(), n);
            // ... and, for a mic'd guitar, the voice out of the guitar mic (the cleaned vocal is the reference)
            if (guitarMic) vocalOutOfGuitar.process (works[(size_t) refTrack].data(), works[(size_t) micTrack].data(), n);
        }
        if (balance) offlineBalancer.process (ins.data(), roles.data(), numT, n);
        if (offAuto) applyAutomation (offline, offLanes, numT, (double) (pos + n / 2) / fs);
        std::array<bool, spasix::numGroups> used {};
        if (offGroups) { offGroupBuf.clear(); if (offRoom.isOn()) offRoom.clearSend (n); }
        for (int i = 0; i < numT; ++i)
        {
            if (anySolo && ! trackSolo[(size_t) i].load() && onlyTrack < 0) continue;
            if (onlyTrack >= 0 && i != onlyTrack) continue;
            const int grp = juce::jlimit (0, spasix::numGroups - 1, offGroupOf[(size_t) i]);
            if (offGroups && offAnyGroupSolo && ! offGs[(size_t) grp].solo) continue;
            float* dstL = offGroups ? offGroupBuf.getWritePointer (2 * grp) : out.getWritePointer (0, pos);
            float* dstR = offGroups ? offGroupBuf.getWritePointer (2 * grp + 1) : out.getWritePointer (1, pos);
            used[(size_t) grp] = true;
            auto& work = works[(size_t) i];
            if (anyPlugins && ! trackPlugins[(size_t) i].empty())
            {
                std::fill (plL.begin(), plL.end(), 0.0f);
                std::fill (plR.begin(), plR.end(), 0.0f);
                offline[(size_t) i].process (work.data(), plL.data(), plR.data(), n);
                runPlugins (trackPlugins[(size_t) i], plL.data(), plR.data(), n, plMidi, plWork);
                juce::FloatVectorOperations::add (dstL, plL.data(), n);
                juce::FloatVectorOperations::add (dstR, plR.data(), n);
            }
            else
                offline[(size_t) i].process (work.data(), dstL, dstR, n);
        }
        if (offGroups)
        {
            for (int g = 0; g < spasix::numGroups; ++g)
            {
                if (! used[(size_t) g]) continue;
                offBus[(size_t) g].process (offGroupBuf.getWritePointer (2 * g), offGroupBuf.getWritePointer (2 * g + 1), n);
                juce::FloatVectorOperations::add (out.getWritePointer (0, pos), offGroupBuf.getReadPointer (2 * g), n);
                juce::FloatVectorOperations::add (out.getWritePointer (1, pos), offGroupBuf.getReadPointer (2 * g + 1), n);
            }
            if (offRoom.isOn()) offRoom.process (out.getWritePointer (0, pos), out.getWritePointer (1, pos), n);
        }
        if (progress && ! progress ((float) pos / (float) (len + tail)))
        {
            if (anyPlugins) { preparePluginsLive(); pluginsOffline = false; }
            return {};
        }
    }
    if (anyPlugins) { preparePluginsLive(); pluginsOffline = false; }

    // stems: AI backing vocals through their own chain, instruments / beats straight in
    for (size_t si = 0; si < t.stems.size() && onlyTrack < 0; ++si)
    {
        const auto& st = t.stems[si];
        if (st.mute || st.group == "band" || (anySolo && ! st.solo)) continue;
        const auto& b = stemAudio[si];
        const int n = juce::jmin (b.getNumSamples(), out.getNumSamples());
        if (n <= 0) continue;
        if (st.isVocal && ! raw)
        {
            ChannelStrip strip;
            strip.prepare (fs, block);
            strip.setSettings (backingVocalSettings (st.gainDb, st.pan));
            for (int pos = 0; pos < n; pos += block)
                strip.process (b.getReadPointer (0) + pos, out.getWritePointer (0, pos), out.getWritePointer (1, pos), juce::jmin (block, n - pos));
        }
        else
        {
            const float g = juce::Decibels::decibelsToGain (st.gainDb);
            const float ang = (juce::jlimit (-1.0f, 1.0f, st.pan) + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
            juce::AudioBuffer<float> fx (2, out.getNumSamples());
            fx.clear();
            fx.copyFrom (0, 0, b, 0, 0, n);
            fx.copyFrom (1, 0, b, b.getNumChannels() > 1 ? 1 : 0, 0, n);
            if (! st.rack.empty() && ! raw)
            {
                // the song's effects chain, with room for its reverb tail
                FxChain chain;
                chain.set (st.rack, fs, block);
                for (int pos = 0; pos < fx.getNumSamples(); pos += block)
                    chain.process (fx.getWritePointer (0, pos), fx.getWritePointer (1, pos), juce::jmin (block, fx.getNumSamples() - pos), s.bpm);
            }
            out.addFrom (0, 0, fx, 0, 0, out.getNumSamples(), g * std::cos (ang) * 1.414f);
            out.addFrom (1, 0, fx, 1, 0, out.getNumSamples(), g * std::sin (ang) * 1.414f);
        }
    }

    // backing track, at the gain used when the take was recorded (or the current one)
    if (backingAudio.getNumSamples() > 0 && onlyTrack < 0)
    {
        const auto& b = backingAudio;
        const float g = juce::Decibels::decibelsToGain (t.backing == backingFile ? session.backingGainDb : t.backingGainDb);
        const int n = juce::jmin (b.getNumSamples(), out.getNumSamples());
        for (int c = 0; c < 2; ++c) out.addFrom (c, 0, b, c, 0, n, g);
    }

    // trim silent tail
    int end = out.getNumSamples();
    while (end > len && std::abs (out.getSample (0, end - 1)) < 1.0e-5f && std::abs (out.getSample (1, end - 1)) < 1.0e-5f) --end;
    out.setSize (2, end, true);
    return out;
}

juce::String AudioEngine::repairTake (int takeIndex, float strength, std::function<bool (float, const juce::String&)> progress, bool removeGuitarBleed)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return "Pick a take first.";
    if (state != State::Stopped) stop();
    const auto t = takes[takeIndex];
    if (t.trackFiles.isEmpty()) return "This take has no recorded tracks.";
    const auto backup = t.folder.getChildFile ("Original recordings");
    backup.createDirectory();
    juce::StringArray lines;
    // first: the moments the computer lost audio on EVERY input at once (a note you stop is on one track only)
    std::vector<std::pair<long, long>> shared;
    {
        std::vector<std::vector<std::pair<long, long>>> per;
        double rate = 48000.0;
        for (auto& f : t.trackFiles)
        {
            const auto o = backup.getChildFile (f.getFileName());
            std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (o.existsAsFile() ? o : f) };
            if (rd == nullptr) continue;
            rate = rd->sampleRate;
            juce::AudioBuffer<float> b (1, (int) rd->lengthInSamples);
            rd->read (&b, 0, b.getNumSamples(), 0, true, false);
            per.push_back (spasix::findDropoutCandidates (std::vector<float> (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples()), rate));
        }
        if (per.size() >= 2) shared = spasix::sharedDropouts (per, rate);
    }
    for (int i = 0; i < t.trackFiles.size(); ++i)
    {
        const auto f = t.trackFiles[i];
        const auto name = f.getFileNameWithoutExtension();
        if (progress && ! progress ((float) i / (float) t.trackFiles.size(), "Cleaning " + name + ": clicks, dropouts, background hiss...")) return "Stopped - nothing was changed.";
        // always clean from the untouched original
        const auto orig = backup.getChildFile (f.getFileName());
        if (! orig.existsAsFile() && ! f.copyFileTo (orig)) return "Couldn't keep a copy of " + f.getFileName() + " - nothing was changed.";
        std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (orig) };
        if (rd == nullptr) continue;
        juce::AudioBuffer<float> b ((int) rd->numChannels, (int) rd->lengthInSamples);
        rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
        const double fs = rd->sampleRate;
        const int ch = (int) rd->numChannels;
        rd.reset();
        spasix::RepairReport total;
        for (int c = 0; c < ch; ++c)
        {
            std::vector<float> x (b.getReadPointer (c), b.getReadPointer (c) + b.getNumSamples());
            const auto r = spasix::repairTrack (x, fs, strength, &shared);
            total.clicksFixed += r.clicksFixed; total.gapsFixed += r.gapsFixed; total.holesFixed += r.holesFixed; total.noiseReducedDb = juce::jmax (total.noiseReducedDb, r.noiseReducedDb);
            b.copyFrom (c, 0, x.data(), (int) x.size());
        }
        juce::WavAudioFormat wav;
        {
            const auto tmp = f.getSiblingFile (f.getFileNameWithoutExtension() + ".clean.tmp");
            auto w = makeWriter (wav, tmp, fs, ch, 24);
            if (w == nullptr || ! w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples())) { w.reset(); tmp.deleteFile(); return "Couldn't write " + f.getFileName() + " - it stays as it was."; }
            w.reset();
            if (! safeReplace (tmp, f)) return "Couldn't replace " + f.getFileName() + " (another program holds it) - it stays as it was.";
        }
        juce::String l = name + ": ";
        juce::StringArray parts;
        if (total.clicksFixed > 0) parts.add (juce::String (total.clicksFixed) + " clicks smoothed");
        if (total.holesFixed > 0) parts.add (juce::String (total.holesFixed) + " audio holes from the computer filled");
        if (total.gapsFixed > 0) parts.add (juce::String (total.gapsFixed) + " dropouts filled");
        if (total.noiseReducedDb > 0.5f) parts.add ("background noise -" + juce::String (total.noiseReducedDb, 1) + " dB");
        lines.add (l + (parts.isEmpty() ? juce::String ("already clean - nothing to fix") : parts.joinIntoString (", ")));
    }

    // ---- the guitar out of the vocal mic: the guitar's own track is the reference (only when both were recorded, and only if you ask:
    //      the guitar in the vocal mic is part of a natural live sound - taking it out can make the voice thin)
    if (removeGuitarBleed)
    {
        using S = spasix::SourceType;
        auto isVoice = [] (int s) { return s == (int) S::Vocal || s == (int) S::BackingVocal; };
        auto isGuitar = [] (int s) { return s == (int) S::AcousticGuitarDI || s == (int) S::AcousticGuitarMic || s == (int) S::ElectricGuitarDI || s == (int) S::ElectricGuitarMic; };
        int guitar = -1;
        for (int i = 0; i < t.trackFiles.size() && i < t.sources.size(); ++i) if (isGuitar (t.sources[i])) { guitar = i; break; }
        auto readMono = [this] (const juce::File& f, double& fs, int& ch, juce::AudioBuffer<float>& b)
        {
            std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (f) };
            if (rd == nullptr) return std::vector<float>();
            fs = rd->sampleRate; ch = (int) rd->numChannels;
            b.setSize (ch, (int) rd->lengthInSamples);
            rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
            std::vector<float> x ((size_t) b.getNumSamples(), 0.0f);
            for (int c = 0; c < ch; ++c) for (int i = 0; i < b.getNumSamples(); ++i) x[(size_t) i] += b.getSample (c, i) / (float) ch;
            return x;
        };
        if (guitar >= 0)
        {
            double gfs = 0; int gch = 0; juce::AudioBuffer<float> gb;
            const auto g = readMono (t.trackFiles[guitar], gfs, gch, gb);
            gb.setSize (0, 0);
            for (int i = 0; i < t.trackFiles.size() && i < t.sources.size() && ! g.empty(); ++i)
            {
                if (! isVoice (t.sources[i])) continue;
                const auto f = t.trackFiles[i];
                if (progress && ! progress (0.95f, "Taking the guitar out of the " + f.getFileNameWithoutExtension() + " mic...")) return "Stopped - your originals are kept.";
                double fs = 0; int ch = 0; juce::AudioBuffer<float> b;
                auto v = readMono (f, fs, ch, b);
                if (v.empty() || fs != gfs) continue;
                std::vector<float> before;
                if (ch > 1) before = v;   // a stereo vocal file: the same change goes onto both sides
                const auto r = spasix::removeGuitarBleed (v, g, fs);
                if (! r.applied || r.betweenPhrasesDb > -1.0f) continue;   // the vocal mic hardly heard the guitar: leave it
                if (ch == 1) b.copyFrom (0, 0, v.data(), b.getNumSamples());
                else
                    for (int c = 0; c < ch; ++c)
                        for (int s = 0; s < b.getNumSamples(); ++s)
                            b.setSample (c, s, b.getSample (c, s) + v[(size_t) s] - before[(size_t) s]);
                juce::WavAudioFormat wav;
                {
                    const auto tmp = f.getSiblingFile (f.getFileNameWithoutExtension() + ".bleed.tmp");
                    auto w = makeWriter (wav, tmp, fs, ch, 24);
                    if (w == nullptr || ! w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples())) { w.reset(); tmp.deleteFile(); return "Couldn't write " + f.getFileName() + " - it stays as it was."; }
                    w.reset();
                    if (! safeReplace (tmp, f)) return "Couldn't replace " + f.getFileName() + " - it stays as it was.";
                }
                lines.add (f.getFileNameWithoutExtension() + ": guitar taken out of the vocal mic (" + juce::String (r.betweenPhrasesDb, 1)
                           + " dB where you don't sing, your voice unchanged)");
            }
        }
    }
    return lines.joinIntoString ("\n") + "\nYour untouched originals are kept - 'Restore original' puts them back.";
}

juce::String AudioEngine::lineUp (const juce::Array<juce::File>& parts, const juce::Array<juce::File>& heard, const juce::File& backing,
                                  double clickBpm, long long startSample)
{
    lastSyncInfo = "sync: nothing to compare with";
    if (parts.isEmpty()) return {};
    const double fs = sampleRate;
    auto readMono = [this] (const juce::File& f, std::vector<float>& out, int& channels)
    {
        std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) };
        if (r == nullptr || r->lengthInSamples <= 0) return false;
        channels = (int) r->numChannels;
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        out.assign ((size_t) b.getNumSamples(), 0.0f);
        for (int c = 0; c < b.getNumChannels(); ++c)
            for (int i = 0; i < b.getNumSamples(); ++i) out[(size_t) i] += b.getSample (c, i) / (float) b.getNumChannels();
        return true;
    };
    // what you played (all new tracks together) and what you heard
    std::vector<float> part, ref, tmp;
    int ch = 1;
    for (auto& f : parts) if (readMono (f, tmp, ch)) { if (part.size() < tmp.size()) part.resize (tmp.size(), 0.0f); for (size_t i = 0; i < tmp.size(); ++i) part[i] += tmp[i]; }
    for (auto& f : heard) if (readMono (f, tmp, ch)) { if (ref.size() < tmp.size()) ref.resize (tmp.size(), 0.0f); for (size_t i = 0; i < tmp.size(); ++i) ref[i] += tmp[i]; }
    if (ref.empty() && backing.existsAsFile())
    {
        const auto b = loadResampled (backing, fs);
        ref.assign ((size_t) b.getNumSamples(), 0.0f);
        for (int c = 0; c < b.getNumChannels(); ++c) for (int i = 0; i < b.getNumSamples(); ++i) ref[(size_t) i] += b.getSample (c, i);
    }
    if (ref.empty() && clickBpm > 0) ref = spasix::clickReference ((int) part.size(), fs, clickBpm, 0);
    if (part.empty() || ref.empty()) return {};
    // only where you were actually recording (a punch-in starts later)
    const auto from = (size_t) juce::jlimit (0LL, (long long) part.size(), startSample);
    const int len = (int) juce::jmin (part.size() - from, ref.size() > from ? ref.size() - from : (size_t) 0);
    if (len < (int) (fs * 3)) { lastSyncInfo = "sync: under 3 s - not checked"; return {}; }
    const auto r = spasix::findLateness (part.data() + from, len, ref.data() + from, len, fs);
    lastSyncInfo = "sync against " + juce::String (heard.isEmpty() ? (backing.existsAsFile() ? "the backing" : "the click") : "the other tracks")
                 + ": " + juce::String (r.lagMs, 1) + " ms " + (r.lagMs >= 0 ? "late" : "early") + ", confidence " + juce::String (r.confidence, 1)
                 + (r.found ? (std::abs (r.lagMs) < 2.0 ? " - on time" : " - moved into place") : " - not sure enough, left as recorded");
    if (! r.found || std::abs (r.lagMs) < 2.0) return {};
    // move it into place - the file as it was recorded stays in "Before sync"
    const long long lag = std::llround (r.lagMs * 0.001 * fs);
    int moved = 0;
    for (auto& f : parts)
    {
        std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (f) };
        if (rd == nullptr) continue;
        const int chans = (int) rd->numChannels, n = (int) rd->lengthInSamples;
        juce::AudioBuffer<float> b (chans, n);
        rd->read (&b, 0, n, 0, true, true);
        rd.reset();
        const auto keep = f.getParentDirectory().getChildFile ("Before sync").getChildFile (f.getFileName());
        keep.getParentDirectory().createDirectory();
        if (! keep.existsAsFile() && ! f.copyFileTo (keep)) continue;   // never change it without its original kept
        for (int c = 0; c < chans; ++c)
        {
            std::vector<float> x (b.getReadPointer (c), b.getReadPointer (c) + n);
            spasix::shiftEarlier (x, lag);
            b.copyFrom (c, 0, x.data(), n);
        }
        juce::WavAudioFormat wav;
        const auto tmpFile = f.getSiblingFile (f.getFileNameWithoutExtension() + ".sync.tmp");
        {
            auto w = makeWriter (wav, tmpFile, fs, chans, 24);
            if (w == nullptr || ! w->writeFromAudioSampleBuffer (b, 0, n)) { tmpFile.deleteFile(); continue; }
        }
        if (safeReplace (tmpFile, f)) ++moved;   // (on failure the recording stays as it was - never deleted)
    }
    if (moved == 0) return {};
    // learn this computer's real delay, so the next recordings come in on time - only from parts played over other
    // tracks (against the click, how you feel the beat counts too), and in half steps so one odd take can't throw it
    if (! heard.isEmpty() && std::abs (r.lagMs) >= 4.0)
        learnedSyncMs = (float) juce::jlimit (-60.0, 250.0, (double) learnedSyncMs.load() + 0.5 * r.lagMs);
    return juce::String ("Sync: your new part was ") + juce::String (juce::roundToInt (std::abs (r.lagMs))) + " ms " + (r.lagMs > 0 ? "late" : "early")
         + " - lined up with " + (heard.isEmpty() ? (backing.existsAsFile() ? "the backing track" : "the click") : "the other tracks")
         + (heard.isEmpty() ? juce::String (". (The file as recorded is kept in 'Before sync'.)")
                                       : juce::String (". SpasiX is learning your computer's delay, so the next takes come in on time. (The file as recorded is kept in 'Before sync'.)"));
}

void AudioEngine::reloadTake (int number)
{
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == number) { selectTake (i); break; }
}

bool AudioEngine::hasOriginalsBackup (int takeIndex) const
{
    return takeIndex >= 0 && takeIndex < takes.size()
        && takes[takeIndex].folder.getChildFile ("Original recordings").getNumberOfChildFiles (juce::File::findFiles, "*.wav") > 0;
}

void AudioEngine::restoreOriginals (int takeIndex)
{
    if (! hasOriginalsBackup (takeIndex)) return;
    if (state != State::Stopped) stop();
    const auto t = takes[takeIndex];
    const auto backup = t.folder.getChildFile ("Original recordings");
    for (auto& f : backup.findChildFiles (juce::File::findFiles, false, "*.wav"))
        f.copyFileTo (t.folder.getChildFile (f.getFileName()));
    backup.deleteRecursively();
    const int number = t.number;
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i) if (takes[i].number == number) { selectTake (i); break; }
}

juce::Array<juce::File> AudioEngine::dryOriginals (int takeIndex) const
{
    juce::Array<juce::File> out;
    if (takeIndex < 0 || takeIndex >= takes.size()) return out;
    const auto& t = takes.getReference (takeIndex);
    const auto backup = t.folder.getChildFile ("Original recordings");
    for (auto& f : t.trackFiles)
    {
        const auto o = backup.getChildFile (f.getFileName());
        out.add (o.existsAsFile() ? o : f);
    }
    return out;
}

juce::String AudioEngine::exportKey (int takeIndex, const ExportOptions& o) const
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return {};
    juce::String k;
    k << takes[takeIndex].folder.getFileName() << "|" << (int) o.what << "|" << (int) o.wav << (int) o.flac << (int) o.mp3 << "|" << o.name.trim() << "|";
    // the sound: every track's chain and level, the AI parts, the master
    if (o.what != ExportOptions::What::Dry && o.what != ExportOptions::What::TracksDry)
    {
        for (auto& st : settings) k << juce::JSON::toString (SettingsIO::toVar (st), true);
        k << juce::JSON::toString (SettingsIO::toVar (masterSettings), true) << (int) balanceOn.load() << (int) session.bleedCancel;
    }
    else for (auto& st : settings) k << st.faderDb << st.pan << (int) st.mute;
    for (auto& st : takes.getReference (takeIndex).stems) k << st.file.getFileName() << st.gainDb << st.pan << (int) st.mute << st.rack.size();
    return juce::String::toHexString (k.hashCode64());
}

bool AudioEngine::alreadyExported (int takeIndex, const ExportOptions& o) const
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return false;
    const auto f = takes[takeIndex].folder.getChildFile ("exports.json");
    if (! f.existsAsFile()) return false;
    const auto key = exportKey (takeIndex, o);
    const auto parsed = juce::JSON::parse (f);   // keep the parsed list alive while reading it
    if (auto* arr = parsed.getArray())
        for (auto& v : *arr) if (v.toString() == key) return true;
    return false;
}

AudioEngine::ExportResult AudioEngine::exportTake (int takeIndex, const ExportOptions& o, std::function<bool (float, const juce::String&)> progress)
{
    ExportResult res;
    if (takeIndex < 0 || takeIndex >= takes.size()) { res.message = "Pick a take first (Pool or Record tab)."; return res; }
    if (! o.wav && ! o.flac && ! o.mp3) { res.message = "Tick at least one format: WAV, FLAC or MP3."; return res; }
    const auto t = takes[takeIndex];
    using W = ExportOptions::What;
    auto step = [&] (float p, const juce::String& what) { return ! progress || progress (p, what); };

    double fs = sampleRate;
    if (! t.trackFiles.isEmpty())
        if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (t.trackFiles[0]) }) fs = r->sampleRate;

    // "Song - Take 2" (or your own name), always starting with the song's name so the Pool finds it
    juce::String base = juce::File::createLegalFileName (o.name.trim());
    if (base.isEmpty())
    {
        base = songName + " - Take " + juce::String (t.number);
        for (auto& st : t.stems) if (t.trackFiles.isEmpty() && (st.group == "song" || st.group == "import")) { base = st.name; break; }
    }
    if (! base.startsWithIgnoreCase (songName)) base = songName + " - " + base;
    // two folders for everything: the dry originals, and the finished (mastered) songs
    const bool dryKind = o.what == W::Dry || o.what == W::TracksDry;
    auto exports = dryKind ? Library::dryDir() : Library::masteredDir();
    exports.createDirectory();
    const auto dateEnd = " - " + Library::dateStamp();

    bool skipWav = false;   // the dry original is filed as WAV already
    juce::String sameNameAs;   // ...and its MP3 / FLAC get its very name
    // writes one stereo buffer in every chosen format; false = couldn't
    auto writeAll = [&] (const juce::AudioBuffer<float>& buf, const juce::String& fileBase, float p0, float p1) -> bool
    {
        const float* chans[2] = { buf.getReadPointer (0), buf.getReadPointer (buf.getNumChannels() > 1 ? 1 : 0) };
        // the same export on the same day replaces the old file - never "(2)", "(3)"... copies
        const auto legal = sameNameAs.isNotEmpty() ? sameNameAs : (juce::File::createLegalFileName (fileBase + (pluginSound.load() && o.what != W::Dry && o.what != W::TracksDry ? " - Plugin sound" : "") + dateEnd));
        const auto wavFile = exports.getChildFile (legal + ".wav");
        const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("spasix-export-" + juce::String (juce::Random::getSystemRandom().nextInt()) + ".wav");
        const auto wavTarget = (o.wav && ! skipWav) ? wavFile : tmpWav;
        if ((o.wav && ! skipWav) || o.mp3)
        {
            juce::WavAudioFormat wav;
            auto w = makeWriter (wav, wavTarget, fs, 2, 24);
            if (w == nullptr || ! w->writeFromFloatArrays (chans, 2, buf.getNumSamples())) { res.message = "Could not write " + wavTarget.getFullPathName(); return false; }
            if ((o.wav && ! skipWav)) { res.files.add (wavFile); res.wav = wavFile; }
        }
        if (! step (p0 + (p1 - p0) * 0.4f, "Writing " + legal + "...")) return false;
        if (o.flac)
        {
            juce::FlacAudioFormat flac;
            const auto f = exports.getChildFile (legal + ".flac");
            auto w = makeWriter (flac, f, fs, 2, 24);
            if (w != nullptr && w->writeFromFloatArrays (chans, 2, buf.getNumSamples())) { res.files.add (f); res.flac = f; }
        }
        if (! step (p0 + (p1 - p0) * 0.7f, "Writing " + legal + "...")) return false;
        if (o.mp3)
        {
            const auto mp3 = exports.getChildFile (legal + ".mp3");
            const auto err = VideoTools::encodeMp3 (wavTarget, mp3);
            if (err.isEmpty()) res.files.add (mp3);
            else res.message << "MP3 not written: " << err << "\n";
        }
        tmpWav.deleteFile();
        return true;
    };
    // a mix that would clip is brought down to -1 dBFS (only the mastered export is pushed loud)
    auto safePeak = [] (juce::AudioBuffer<float>& b)
    {
        const float pk = b.getMagnitude (0, b.getNumSamples());
        if (pk > 0.891f) b.applyGain (0.891f / pk);
    };
    auto renderStep = [&] (float p0, float p1, const juce::String& what) { return [&, p0, p1, what] (float p) { return step (p0 + (p1 - p0) * p, what); }; };

    if (o.what == W::TracksDry || o.what == W::TracksFx)
    {
        const bool dry = o.what == W::TracksDry;
        const int n = juce::jmin ((int) maxTracks, t.trackFiles.size());
        if (n == 0) { res.message = "This take has no recorded tracks."; return res; }
        for (int i = 0; i < n; ++i)
        {
            const float p0 = (float) i / (float) n, p1 = (float) (i + 1) / (float) n;
            // the track's name says what it is and where it came from: "Guitar - mic (input 2)"
            const auto name = (i < t.trackNames.size() ? t.trackNames[i] : "Track " + juce::String (i + 1))
                            + (i < t.inputs.size() && t.inputs[i] >= 0 && t.inputs[i] != instrumentInput ? " (input " + juce::String (t.inputs[i] + 1) + ")" : juce::String());
            auto mix = renderMix (takeIndex, renderStep (p0, p0 + (p1 - p0) * 0.6f, (dry ? "Dry " : "Effects on ") + name + "..."), nullptr, dry, i, true);
            if (mix.getNumSamples() == 0) { res.message = "Stopped."; return res; }
            // a line that recorded nothing (no instrument on its input) isn't exported
            if (mix.getMagnitude (0, mix.getNumSamples()) < 0.001f) { res.message << name << ": silent - not exported.\n"; continue; }
            safePeak (mix);
            if (dry && t.edits.empty())
            {
                // the dry originals are already filed here as WAV ("Song - Take 2 - Bass - date.wav"): no second copy,
                // other formats get the very same name
                const auto filed = exports.getChildFile (juce::File::createLegalFileName (base + " - " + name + " - " + Library::dateStamp (t.folder.getCreationTime())) + ".wav");
                if (filed.existsAsFile())
                {
                    res.files.add (filed); res.wav = filed;
                    if (! o.mp3 && ! o.flac) continue;
                    skipWav = true; sameNameAs = filed.getFileNameWithoutExtension();
                    const bool ok = writeAll (mix, base + " - " + name, p0 + (p1 - p0) * 0.6f, p1);
                    skipWav = false; sameNameAs = {};
                    if (! ok) { if (res.message.isEmpty()) res.message = "Stopped."; return res; }
                    continue;
                }
            }
            if (! writeAll (mix, base + " - " + name + (dry ? "" : " (with effects)"), p0 + (p1 - p0) * 0.6f, p1)) { if (res.message.isEmpty()) res.message = "Stopped."; return res; }
        }
    }
    else
    {
        const bool raw = o.what == W::Dry;
        auto mix = renderMix (takeIndex, renderStep (0.0f, 0.5f, raw ? "Mixing the dry original..." : "Mixing your tracks with their presets..."), nullptr, raw, -1, true);
        if (mix.getNumSamples() == 0) { res.message = "Stopped."; return res; }
        juce::String suffix = raw ? " (dry original)" : " (mix, no mastering)";
        if (o.what == W::Master)
        {
            if (! step (0.55f, "Mastering: tone, glue, width, loudness for " + juce::String (toString (masterSettings.target)) + "...")) { res.message = "Stopped."; return res; }
            std::vector<float> l (mix.getReadPointer (0), mix.getReadPointer (0) + mix.getNumSamples());
            std::vector<float> r (mix.getReadPointer (1), mix.getReadPointer (1) + mix.getNumSamples());
            if (pluginSound.load() && ! masterPlugins.empty()) masterPluginsOffline (l, r, fs);   // your master plugins instead of SpasiX's
            else res.master = masterOffline (l, r, fs, getMasterSettings());
            res.mastered = true;
            mix.setSize (2, (int) l.size(), false, false, true);
            mix.copyFrom (0, 0, l.data(), (int) l.size());
            mix.copyFrom (1, 0, r.data(), (int) r.size());
            suffix = " (master)";
        }
        else safePeak (mix);
        if (! writeAll (mix, base + suffix, 0.8f, 1.0f)) { if (res.message.isEmpty()) res.message = "Stopped."; return res; }
    }

    // remember it, so the same export isn't made twice
    {
        const auto f = t.folder.getChildFile ("exports.json");
        juce::Array<juce::var> keys;
        const auto parsed = juce::JSON::parse (f);
        if (auto* arr = parsed.getArray()) keys = *arr;
        keys.addIfNotAlreadyThere (exportKey (takeIndex, o));
        f.replaceWithText (juce::JSON::toString (juce::var (keys)));
    }
    if (o.what == W::Master) markTake (takeIndex, takes[takeIndex].chainApplied, takes[takeIndex].bandDone, true);
    res.ok = true;
    LastExport::set (res.files.isEmpty() ? exports : res.files.getFirst().getParentDirectory());
    res.message << "Saved in " << exports.getFullPathName();
    return res;
}

AudioEngine::ExportResult AudioEngine::masterAndExport (int takeIndex, std::function<bool (float)> progress, const juce::String& fileName)
{
    ExportResult res;
    if (takeIndex < 0 || takeIndex >= takes.size()) { res.message = "Select a take first."; return res; }

    auto mix = renderMix (takeIndex, [&] (float p) { return ! progress || progress (p * 0.6f); }, nullptr, false, -1, true);
    if (mix.getNumSamples() == 0) { res.message = "Nothing to export."; return res; }

    std::vector<float> l (mix.getReadPointer (0), mix.getReadPointer (0) + mix.getNumSamples());
    std::vector<float> r (mix.getReadPointer (1), mix.getReadPointer (1) + mix.getNumSamples());
    const double fs = takes[takeIndex].trackFiles.isEmpty() ? sampleRate : [&]
    {
        std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (takes[takeIndex].trackFiles[0]) };
        return rd != nullptr ? rd->sampleRate : sampleRate;
    }();

    juce::String base = songName + " - Take " + juce::String (takes[takeIndex].number) + " - Master";
    for (auto& st : takes.getReference (takeIndex).stems)
        if (takes[takeIndex].trackFiles.isEmpty() && (st.group == "song" || st.group == "import")) { base = st.name + " - SpasiX Master"; break; }
    if (juce::File::createLegalFileName (fileName.trim()).isNotEmpty()) base = juce::File::createLegalFileName (fileName.trim());
    res = writeMaster (l, r, fs, base, progress);
    if (res.ok) markTake (takeIndex, takes[takeIndex].chainApplied, takes[takeIndex].bandDone, true);
    return res;
}

AudioEngine::ExportResult AudioEngine::writeMaster (std::vector<float>& l, std::vector<float>& r, double fs, const juce::String& baseName,
                                                    std::function<bool (float)> progress)
{
    ExportResult res;
    if (progress) progress (0.65f);
    if (pluginSound.load() && ! masterPlugins.empty()) masterPluginsOffline (l, r, fs);
    else res.master = masterOffline (l, r, fs, getMasterSettings());
    if (progress) progress (0.9f);

    auto exports = Library::masteredDir();
    exports.createDirectory();
    // the same master on the same day replaces the old one (no "(2)" copies)
    const auto uniqueBase = juce::File::createLegalFileName ((baseName.startsWithIgnoreCase (songName) ? baseName : songName + " - " + baseName)
                                                             + (pluginSound.load() ? " - Plugin sound" : "") + " - " + Library::dateStamp());
    res.wav  = exports.getChildFile (uniqueBase + ".wav");
    res.flac = exports.getChildFile (uniqueBase + ".flac");

    const float* chans[2] = { l.data(), r.data() };
    {
        juce::WavAudioFormat wav;
        auto w = makeWriter (wav, res.wav, fs, 2, 24);
        if (w == nullptr || ! w->writeFromFloatArrays (chans, 2, (int) l.size())) { res.message = "Could not write " + res.wav.getFullPathName(); return res; }
    }
    {
        juce::FlacAudioFormat flac;
        auto w = makeWriter (flac, res.flac, fs, 2, 24);
        if (w != nullptr) w->writeFromFloatArrays (chans, 2, (int) l.size());
    }
    if (progress) progress (1.0f);

    res.ok = true;
    LastExport::set (res.wav.getParentDirectory());
    res.message = "Exported to " + exports.getFullPathName();
    return res;
}

AudioEngine::ExportResult AudioEngine::masterExternalFile (const juce::File& file, std::function<bool (float)> progress)
{
    ExportResult res;
    std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (file) };
    if (rd == nullptr) { res.message = "Can't read " + file.getFileName(); return res; }
    juce::AudioBuffer<float> b ((int) juce::jmax (2u, rd->numChannels), (int) rd->lengthInSamples);
    rd->read (&b, 0, (int) rd->lengthInSamples, 0, true, true);
    if (rd->numChannels == 1) b.copyFrom (1, 0, b, 0, 0, b.getNumSamples());
    std::vector<float> l (b.getReadPointer (0), b.getReadPointer (0) + b.getNumSamples());
    std::vector<float> r (b.getReadPointer (1), b.getReadPointer (1) + b.getNumSamples());
    if (progress) progress (0.3f);
    return writeMaster (l, r, rd->sampleRate, file.getFileNameWithoutExtension() + " - SpasiX Master", progress);
}

// ============================================================== stems

ChannelSettings AudioEngine::backingVocalSettings (float gainDb, float pan)
{
    // backing vocals sit behind the lead: thinner, brighter, more compressed, further back
    ChannelSettings s;
    s.hpfOn = true; s.hpfHz = 180.0f;
    s.lowDb = -2.0f; s.mudDb = -3.0f; s.presenceDb = 1.0f; s.airDb = 4.0f;
    s.deEssOn = true; s.deEss = { 6500.0f, -34.0f, 10.0f };
    s.compOn = true; s.comp = { -26.0f, 4.0f, 6.0f, 5.0f, 80.0f, 4.0f };
    s.reverbSend = 0.32f; s.reverb.roomSize = 0.78f; s.reverb.preDelayMs = 30.0f;
    s.delaySend = 0.06f;
    s.faderDb = gainDb; s.pan = pan;
    return s;
}

void AudioEngine::loadStemsForTake (const Take& t)
{
    std::vector<std::unique_ptr<LoadedStem>> fresh;
    for (const auto& st : t.stems)
    {
        if (st.group == "band") continue;   // the AI band is retired: old band parts stay on disk but don't play
        auto ls = std::make_unique<LoadedStem>();
        ls->info = st;
        auto b = loadResampled (st.file, sampleRate);
        if (b.getNumSamples() == 0) continue;
        applyEdits (b, sampleRate, t.edits, -1);
        if (st.isVocal)
        {
            ls->buffer.setSize (1, b.getNumSamples());
            ls->buffer.copyFrom (0, 0, b, 0, 0, b.getNumSamples());
            ls->strip = std::make_unique<ChannelStrip>();
            ls->strip->prepare (sampleRate, blockSize * 4);
            ls->strip->setSettings (backingVocalSettings (st.gainDb, st.pan));
            ls->strip->setBypassed (fxBypass.load());
        }
        else
        {
            ls->buffer = std::move (b);
            ls->hasChain = ! st.rack.empty();
            if (ls->hasChain) ls->chain.set (st.rack, sampleRate, juce::jmax (8192, blockSize * 4));
        }
        fresh.push_back (std::move (ls));
    }
    const juce::ScopedLock sl (lock);
    loadedStems = std::move (fresh);
}

std::vector<Stem> AudioEngine::getStems() const
{
    std::vector<Stem> out;
    const juce::ScopedLock sl (lock);
    for (auto& st : loadedStems) out.push_back (st->info);
    return out;
}

const juce::AudioBuffer<float>* AudioEngine::getLoadedStem (int i) const
{
    return i >= 0 && i < (int) loadedStems.size() ? &loadedStems[(size_t) i]->buffer : nullptr;
}

void AudioEngine::setStem (int i, const Stem& s)
{
    {
        const juce::ScopedLock sl (lock);
        if (i < 0 || i >= (int) loadedStems.size()) return;
        auto& ls = *loadedStems[(size_t) i];
        ls.info = s;
        if (ls.strip != nullptr) ls.strip->setSettings (backingVocalSettings (s.gainDb, s.pan));
        else
        {
            ls.hasChain = ! s.rack.empty();
            ls.chain.set (s.rack, sampleRate, juce::jmax (8192, blockSize * 4));
        }
    }
    if (selectedTake >= 0)
    {
        auto& t = takes.getReference (selectedTake);
        for (auto& st : t.stems)
            if (st.file == s.file) st = s;
        saveTakeMeta (selectedTake);
    }
}

juce::String AudioEngine::addStems (int takeIndex, const std::vector<StemAudio>& stems, const juce::String& group)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return "Select a take first.";
    removeStems (takeIndex, group);
    auto& t = takes.getReference (takeIndex);
    auto dir = t.folder.getChildFile ("Stems");
    dir.createDirectory();

    double fs = sampleRate;
    if (! t.trackFiles.isEmpty())
        if (std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (t.trackFiles[0]) }) fs = r->sampleRate;

    juce::WavAudioFormat wav;
    for (const auto& sa : stems)
    {
        const bool stereo = ! sa.right.empty();
        auto file = dir.getChildFile (juce::File::createLegalFileName (group + " - " + sa.name) + ".wav");
        auto w = makeWriter (wav, file, fs, stereo ? 2 : 1, 24);
        if (w == nullptr) return "Could not write " + file.getFullPathName();
        const float* chans[2] = { sa.left.data(), stereo ? sa.right.data() : nullptr };
        w->writeFromFloatArrays (chans, stereo ? 2 : 1, (int) sa.left.size());
        w.reset();

        Stem st;
        st.name = sa.name; st.file = file; st.group = group;
        st.gainDb = sa.gainDb; st.pan = sa.pan; st.isVocal = sa.isVocal;
        t.stems.push_back (st);
    }
    if (group == "band" || group == "vocals") t.bandDone = true;
    saveTakeMeta (takeIndex);
    if (takeIndex == selectedTake) selectTake (takeIndex);
    sendChangeMessage();
    return {};
}

void AudioEngine::removeStems (int takeIndex, const juce::String& group)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto& t = takes.getReference (takeIndex);
    std::vector<Stem> keep;
    for (auto& st : t.stems)
    {
        if (st.group == group) st.file.deleteFile();
        else keep.push_back (st);
    }
    t.stems = keep;
    saveTakeMeta (takeIndex);
}

void AudioEngine::markTake (int takeIndex, bool chainApplied, bool bandDone, bool exported)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto& t = takes.getReference (takeIndex);
    t.chainApplied = chainApplied; t.bandDone = bandDone; t.exported = exported;
    saveTakeMeta (takeIndex);
    sendChangeMessage();
}

void AudioEngine::saveTakeMeta (int takeIndex)
{
    if (takeIndex >= 0 && takeIndex < takes.size()) writeTakeMeta (takes.getReference (takeIndex));
}

void AudioEngine::writeTakeMeta (const Take& t)
{
    juce::DynamicObject::Ptr meta = new juce::DynamicObject();
    meta->setProperty ("bpm", t.bpm);
    meta->setProperty ("click", t.clickUsed);
    meta->setProperty ("mode", t.mode);
    juce::Array<juce::var> srcs;
    for (int v : t.sources) srcs.add (v);
    meta->setProperty ("sources", srcs);
    juce::Array<juce::var> order;   // the tracks' order, so each file keeps its kind and its chain
    for (auto& f : t.trackFiles) order.add (f.getFileName());
    meta->setProperty ("tracks", order);
    juce::Array<juce::var> cols;
    for (int c : t.colours) cols.add (c);
    meta->setProperty ("colours", cols);
    juce::Array<juce::var> notes;
    for (auto& n : t.notes) notes.add (n);
    meta->setProperty ("notes", notes);
    juce::Array<juce::var> ins;
    for (int i : t.inputs) ins.add (i);
    meta->setProperty ("inputs", ins);
    meta->setProperty ("songNotes", t.songNotes);
    meta->setProperty ("title", t.title);
    meta->setProperty ("session", t.session);
    meta->setProperty ("artist", t.artist);
    juce::Array<juce::var> names;   // the names you gave the tracks (the files keep theirs)
    for (auto& n : t.trackNames) names.add (n);
    meta->setProperty ("names", names);
    meta->setProperty ("backing", t.backing.getFullPathName());
    meta->setProperty ("backingGainDb", t.backingGainDb);
    meta->setProperty ("video", t.video.getFullPathName());
    meta->setProperty ("chainApplied", t.chainApplied);
    meta->setProperty ("bandDone", t.bandDone);
    meta->setProperty ("exported", t.exported);
    juce::Array<juce::var> stems;
    for (auto& st : t.stems)
    {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("name", st.name);
        o->setProperty ("file", st.file.getRelativePathFrom (t.folder));
        o->setProperty ("group", st.group);
        o->setProperty ("gainDb", st.gainDb);
        o->setProperty ("pan", st.pan);
        o->setProperty ("mute", st.mute);
        o->setProperty ("isVocal", st.isVocal);
        if (! st.rack.empty())
        {
            juce::Array<juce::var> rk;
            for (auto& m : st.rack) rk.add (SettingsIO::toVar (m));
            o->setProperty ("rack", rk);
            o->setProperty ("rackName", st.rackName);
        }
        stems.add (juce::var (o.get()));
    }
    meta->setProperty ("stems", stems);
    t.folder.getChildFile ("take.json").replaceWithText (juce::JSON::toString (juce::var (meta.get())));
}

// ============================================================== transport helpers

void AudioEngine::setPositionSec (double sec)
{
    if (state == State::Recording || state == State::CountIn) return;
    const juce::ScopedLock sl (lock);
    position = juce::jlimit (0LL, juce::jmax (0LL, loadedLength), (long long) (sec * sampleRate));
    for (auto& s : strips) s.reset();
    sendChangeMessage();
}

void AudioEngine::setFxBypass (bool b)
{
    fxBypass = b;
    const juce::ScopedLock sl (lock);
    applyStripBypass();
    for (auto& st : loadedStems) if (st->strip != nullptr) st->strip->setBypassed (b);
    sendChangeMessage();
}

// ============================================================== import + song persistence

juce::String AudioEngine::importAudioAsTake (const juce::Array<juce::File>& filesIn, const juce::StringArray& rolesIn, int preferNumber)
{
    // studio order, like a console: lead vocal, backing vocals, guitars, keys, horns, other, bass, drums
    juce::Array<juce::File> files;
    juce::StringArray roles;
    {
        static const juce::StringArray order { "Lead Vocal", "Backing Vocal", "Guitar", "Electric Guitar", "Keys", "Horns", "Instrument", "Bass", "Drums" };
        std::vector<int> idx ((size_t) filesIn.size());
        for (int i = 0; i < filesIn.size(); ++i) idx[(size_t) i] = i;
        auto rank = [&] (int i) { const int r = order.indexOf (i < rolesIn.size() ? rolesIn[i] : juce::String ("Instrument")); return r < 0 ? 100 : r; };
        std::stable_sort (idx.begin(), idx.end(), [&] (int a, int b) { return rank (a) < rank (b); });
        for (int i : idx) { files.add (filesIn[i]); roles.add (i < rolesIn.size() ? rolesIn[i] : juce::String ("Instrument")); }
    }
    if (files.isEmpty()) return "No files chosen.";
    if (state != State::Stopped) stop();

    auto folder = getSongFolder();
    int number = preferNumber > 0 && ! folder.getChildFile ("Take " + juce::String (preferNumber)).exists() ? preferNumber : 1;   // keep its own number when free
    while (folder.getChildFile ("Take " + juce::String (number)).exists()) ++number;
    auto takeFolder = folder.getChildFile ("Take " + juce::String (number));
    if (! takeFolder.createDirectory()) return "Could not create " + takeFolder.getFullPathName();

    const double fs = 48000.0;
    SessionSetup s;
    Take t;
    t.number = number; t.folder = takeFolder; t.recorded = juce::Time::getCurrentTime();
    juce::WavAudioFormat wav;
    int vocals = 0, guitars = 0, others = 0;
    int bv = 0, eg = 0, bs = 0, dr = 0, ky = 0, hr = 0;

    for (int i = 0; i < files.size(); ++i)
    {
        const auto role = i < roles.size() ? roles[i] : juce::String ("Instrument");
        juce::AudioBuffer<float> b;
        if (VideoTools::isVideo (files[i]))
        {
            // take the sound out of the video; the picture stays where it is and gets the new sound on export
            auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("SpasiX video " + juce::String (juce::Random::getSystemRandom().nextInt()) + ".wav");
            const auto err = VideoTools::extractAudio (files[i], tmp);
            if (err.isNotEmpty()) { takeFolder.deleteRecursively(); return err; }
            b = loadResampled (tmp, fs);
            tmp.deleteFile();
            if (t.video == juce::File()) t.video = files[i];
        }
        else b = loadResampled (files[i], fs);
        if (b.getNumSamples() == 0) { takeFolder.deleteRecursively(); return "Can't read " + files[i].getFileName(); }

        if (role.startsWith ("Backing /") || role.startsWith ("Full song") || (int) s.tracks.size() >= maxTracks)
        {
            auto dir = takeFolder.getChildFile ("Stems");
            dir.createDirectory();
            auto f = dir.getChildFile (juce::File::createLegalFileName ("import - " + files[i].getFileNameWithoutExtension()) + ".wav");
            auto w = makeWriter (wav, f, fs, 2, 24);
            if (w == nullptr) return "Could not write " + f.getFullPathName();
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            Stem st; st.name = files[i].getFileNameWithoutExtension(); st.file = f; st.group = role.startsWith ("Full song") ? "song" : "import"; st.gainDb = 0;
            t.stems.push_back (st);
            continue;
        }

        TrackSetup tr;
        // every kind of part: it gets its own group, presets and room
        auto named = [&] (const char* base, int& count) { return count++ == 0 ? std::string (base) : std::string (base) + " " + std::to_string (count); };
        if (role == "Lead Vocal")            { tr.source = SourceType::Vocal; tr.name = vocals++ == 0 ? "Lead Vocal" : "Vocal " + std::to_string (vocals); }
        else if (role == "Backing Vocal")    { tr.source = SourceType::BackingVocal; tr.name = named ("Backing Vocal", bv); ++vocals; }
        else if (role == "Guitar")           { tr.source = SourceType::AcousticGuitarMic; tr.name = guitars++ == 0 ? "Guitar" : "Guitar " + std::to_string (guitars); }
        else if (role == "Electric Guitar")  { tr.source = SourceType::ElectricGuitarMic; tr.name = named ("Electric Guitar", eg); ++guitars; }
        else if (role == "Bass")             { tr.source = SourceType::Bass; tr.name = named ("Bass", bs); ++others; }
        else if (role == "Drums")            { tr.source = SourceType::Drums; tr.name = named ("Drums", dr); ++others; }
        else if (role == "Keys")             { tr.source = SourceType::Keys; tr.name = named ("Keys", ky); ++others; }
        else if (role == "Horns")            { tr.source = SourceType::Horns; tr.name = named ("Horns", hr); ++others; }
        else                                 { tr.source = SourceType::Generic; tr.name = "Instrument " + std::to_string (++others); }
        tr.inputChannel = (int) s.tracks.size();
        s.tracks.push_back (tr);

        // tracks are mono: fold stereo files to the centre
        juce::AudioBuffer<float> mono (1, b.getNumSamples());
        mono.clear();
        mono.addFrom (0, 0, b, 0, 0, b.getNumSamples(), 0.5f);
        mono.addFrom (0, 0, b, 1, 0, b.getNumSamples(), 0.5f);
        auto f = takeFolder.getChildFile (juce::File::createLegalFileName (juce::String (tr.name)) + ".wav");
        auto w = makeWriter (wav, f, fs, 1, 24);
        if (w == nullptr) return "Could not write " + f.getFullPathName();
        w->writeFromAudioSampleBuffer (mono, 0, mono.getNumSamples());
        t.trackFiles.add (f);
        t.trackNames.add (juce::String (tr.name));
        t.sources.add ((int) tr.source);
        t.lengthSec = juce::jmax (t.lengthSec, b.getNumSamples() / fs);
    }

    if (s.tracks.empty())
    {
        // only a beat / backing: keep it as a stem over an empty vocal track for recording on top
        s = SessionSetup::defaultsFor (RecordingMode::VocalOnly);
    }
    else
    {
        s.mode = vocals > 0 && (guitars + others) > 0 ? RecordingMode::SplitRig
               : vocals > 0 ? RecordingMode::VocalOnly : RecordingMode::GuitarOnly;
        s.bleedCancel = false;
    }
    s.bpm = session.bpm;
    t.mode = juce::String (toString (s.mode));
    writeTakeMeta (t);
    setSession (s);
    sessionTakes.addIfNotAlreadyThere (number);
    scanTakesOnDisk();
    for (int i = 0; i < takes.size(); ++i)
        if (takes[i].number == number) { selectTake (i); break; }
    return {};
}

void AudioEngine::writeMix (const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.replaceWithText (mixJson());
}

bool AudioEngine::refreshUnsaved()
{
    // a real change is a mix that differs from the one last saved - opening a song or a tab is not
    unsavedChanges = mixJson() != savedMix;
    if (! unsavedChanges) mixDirty = false;
    return unsavedChanges;
}

juce::String AudioEngine::mixJson()
{
    auto o = SettingsIO::obj();
    SettingsIO::set (o, "session", SettingsIO::toVar (session));
    juce::Array<juce::var> tracks;
    {
        const juce::ScopedLock sl (lock);
        for (auto& st : settings) tracks.add (SettingsIO::toVar (st));
    }
    SettingsIO::set (o, "tracks", tracks);
    SettingsIO::set (o, "master", SettingsIO::toVar (masterSettings));
    SettingsIO::set (o, "cleanDefaults", true);
    SettingsIO::set (o, "bleedOptIn2", true);
    SettingsIO::set (o, "balance", balanceOn.load());
    SettingsIO::set (o, "plugins", pluginsToVar());
    SettingsIO::set (o, "pluginSound", pluginSound.load());
    {
        const juce::ScopedLock sl (lock);
        juce::Array<juce::var> groups;
        for (auto& g : groupSettings)
        {
            auto go = SettingsIO::obj();
            SettingsIO::set (go, "fader", g.faderDb); SettingsIO::set (go, "mute", g.mute); SettingsIO::set (go, "solo", g.solo); SettingsIO::set (go, "glue", g.glue);
            groups.add (go);
        }
        SettingsIO::set (o, "groups", groups);
        auto ro = SettingsIO::obj();
        SettingsIO::set (ro, "on", roomSettings.on); SettingsIO::set (ro, "level", roomSettings.levelDb);
        SettingsIO::set (ro, "size", roomSettings.params.roomSize); SettingsIO::set (ro, "dark", roomSettings.params.damping);
        SettingsIO::set (ro, "distance", roomSettings.params.distance);
        SettingsIO::set (o, "room", ro);
    }
    return juce::JSON::toString (o);
}

juce::String AudioEngine::mixFileName (bool autosave) const
{
    // in a Colab every person keeps their own mix next to the others' - nobody overwrites anybody
    const auto base = colabFolder != juce::File() && colabPerson.isNotEmpty() ? "mix - " + juce::File::createLegalFileName (colabPerson) : juce::String ("mix");
    return base + (autosave ? ".autosave.json" : ".json");
}

void AudioEngine::saveMix()
{
    savedMix = mixJson();
    writeMix (getSongFolder().getChildFile (mixFileName (false)));
    getSongFolder().getChildFile (mixFileName (true)).deleteFile();
    mixDirty = false;
    unsavedChanges = false;
}

void AudioEngine::autosaveMix()
{
    mixDirty = false;
    if (! refreshUnsaved()) { getSongFolder().getChildFile (mixFileName (true)).deleteFile(); return; }   // back to as saved
    writeMix (getSongFolder().getChildFile (mixFileName (true)));
}

void AudioEngine::discardUnsaved()
{
    getSongFolder().getChildFile (mixFileName (true)).deleteFile();
    mixDirty = false;
    unsavedChanges = false;
}

void AudioEngine::loadMix()
{
    // unsaved changes from last time (SpasiX closed without asking - crash, Windows update) come back
    const auto autosave = getSongFolder().getChildFile (mixFileName (true));
    unsavedChanges = autosave.existsAsFile();
    auto f = unsavedChanges ? autosave : getSongFolder().getChildFile (mixFileName (false));
    if (! f.existsAsFile() && colabFolder != juce::File()) f = getSongFolder().getChildFile ("mix.json");   // a new member starts from the owner's mix
    {
        // every song starts with neutral groups and no shared room until it says otherwise
        const juce::ScopedLock sl (lock);
        groupSettings = {};
        roomSettings = {};
        for (int g = 0; g < spasix::numGroups; ++g) groupBus[(size_t) g].set (groupSettings[(size_t) g]);
        sharedRoom.set (roomSettings);
    }
    if (! f.existsAsFile()) return;
    const auto o = juce::JSON::parse (f);
    if (! o.isObject()) return;

    auto s = SettingsIO::sessionFromVar (o["session"]);
    const auto backingPath = juce::String (s.backingTrack);
    {
        const juce::ScopedLock sl (lock);
        session = s;
        // the bleed cleaner used to be on by default and can make a voice thin; it's opt-in now
        // the bleed cleaner adapts all the time and could make songs swing between warm and thin: off once more for every song
        if (! o.hasProperty ("bleedOptIn2")) session.bleedCancel = false;
        balanceOn = o.hasProperty ("balance") ? (bool) o["balance"] : true;
        for (auto& st : settings) st = cleanSettings();   // tracks the song never saved start clean
        if (auto* arr = o["tracks"].getArray())
            for (int i = 0; i < juce::jmin (maxTracks, arr->size()); ++i)
            {
                settings[(size_t) i] = SettingsIO::channelFromVar (arr->getReference (i));
                // a slot older versions saved without ever using it (the plain default) starts clean too
                if (i >= (int) session.tracks.size()
                    && juce::JSON::toString (SettingsIO::toVar (settings[(size_t) i])) == juce::JSON::toString (SettingsIO::toVar (ChannelSettings())))
                    settings[(size_t) i] = cleanSettings();
                // older versions put an automatic chain on every new track; if it's still exactly that, start clean
                if (! o.hasProperty ("cleanDefaults") && i < (int) session.tracks.size())
                {
                    const auto def = defaultSettingsFor (session.tracks[(size_t) i].source);
                    auto same = [] (const ChannelSettings& a, const ChannelSettings& d)
                    {
                        auto va = SettingsIO::toVar (a), vd = SettingsIO::toVar (d);
                        for (auto* k : { "faderDb", "pan", "mute" }) { va.getDynamicObject()->removeProperty (k); vd.getDynamicObject()->removeProperty (k); }
                        return juce::JSON::toString (va) == juce::JSON::toString (vd);
                    };
                    if (same (settings[(size_t) i], def))
                    {
                        ChannelSettings clean;
                        clean.hpfOn = false;
                        clean.compOn = false;
                        clean.faderDb = settings[(size_t) i].faderDb; clean.pan = settings[(size_t) i].pan; clean.mute = settings[(size_t) i].mute;
                        settings[(size_t) i] = clean;
                    }
                }
            }
        for (int i = 0; i < maxTracks; ++i)
        {
            strips[(size_t) i].setSettings (settings[(size_t) i]);
            strips[(size_t) i].setBpm (session.bpm);
        }
        masterSettings = SettingsIO::masterFromVar (o["master"]);
        master.setSettings (masterSettings);
        if (auto* ga = o["groups"].getArray())
            for (int g = 0; g < juce::jmin (spasix::numGroups, ga->size()); ++g)
            {
                const auto& go = ga->getReference (g);
                auto& gs = groupSettings[(size_t) g];
                gs.faderDb = SettingsIO::f (go, "fader", 0); gs.mute = SettingsIO::b (go, "mute", false);
                gs.solo = SettingsIO::b (go, "solo", false); gs.glue = SettingsIO::f (go, "glue", 0);
                groupBus[(size_t) g].set (gs);
            }
        if (const auto ro = o["room"]; ro.isObject())
        {
            roomSettings.on = SettingsIO::b (ro, "on", false);
            roomSettings.levelDb = SettingsIO::f (ro, "level", 0);
            roomSettings.params.roomSize = SettingsIO::f (ro, "size", roomSettings.params.roomSize);
            roomSettings.params.damping = SettingsIO::f (ro, "dark", roomSettings.params.damping);
            roomSettings.params.distance = SettingsIO::f (ro, "distance", roomSettings.params.distance);
            sharedRoom.set (roomSettings);
        }
    }
    if (backingPath.isNotEmpty() && juce::File (backingPath).existsAsFile()) loadBackingTrack (juce::File (backingPath));
    pluginsFromVar (o["plugins"]);   // FabFilter, Ozone... back with their settings
    setPluginSound ((bool) o.getProperty ("pluginSound", false));
    mixDirty = false;
    // what "saved" means for this song: the mix as it is in mix.json (an autosave on top = real unsaved changes)
    if (! unsavedChanges) savedMix = mixJson();
    else
    {
        const auto mainFile = getSongFolder().getChildFile (mixFileName (false));
        savedMix = mainFile.existsAsFile() ? juce::JSON::toString (juce::JSON::parse (mainFile)) : juce::String();
        refreshUnsaved();
    }
    sendChangeMessage();
}

// ============================================================== audio callback

void AudioEngine::pushHistory (int track, float peak)
{
    auto& pos = historyPos[(size_t) track];
    const int p = pos.load();
    history[(size_t) track][(size_t) p].store (peak);
    pos.store ((p + 1) % historySize);
}

void AudioEngine::getInputHistory (int track, std::vector<float>& out) const
{
    out.resize (historySize);
    const int start = historyPos[(size_t) track].load();
    for (int i = 0; i < historySize; ++i)
        out[(size_t) i] = history[(size_t) track][(size_t) ((start + i) % historySize)].load();
}

void AudioEngine::writeClick (float* l, float* r, int n, long long startSample)
{
    if (session.bpm <= 0) return;
    const double beatLen = 60.0 / session.bpm * sampleRate;
    const int clickLen = (int) (0.04 * sampleRate);
    const float gain = clickGain.load();
    const int kind = clickSound.load();
    for (int i = 0; i < n; ++i)
    {
        const long long s = startSample + i;
        const long long beat = (long long) std::floor ((double) s / beatLen);
        const double into = (double) s - (double) beat * beatLen;
        if (into >= clickLen) continue;
        const long long bar = juce::jmax (1, session.beatsPerBar);
        const bool downbeat = ((beat % bar) + bar) % bar == 0;
        const double t = into / sampleRate;
        float v = 0.0f;
        switch (kind)
        {
            case 0:   // beep
                v = 0.25f * (float) std::exp (-t / 0.006) * (float) std::sin (2.0 * juce::MathConstants<double>::pi * (downbeat ? 1600.0 : 1100.0) * t);
                break;
            case 1:   // wood block: two inharmonic partials, very short
            {
                const double f = downbeat ? 1250.0 : 900.0;
                v = 0.32f * (float) std::exp (-t / 0.012)
                    * (float) (0.7 * std::sin (2.0 * juce::MathConstants<double>::pi * f * t) + 0.3 * std::sin (2.0 * juce::MathConstants<double>::pi * f * 2.76 * t));
                break;
            }
            case 2:   // hi-hat: bright noise burst, downbeat a little longer
                v = (downbeat ? 0.22f : 0.16f) * (float) std::exp (-t / (downbeat ? 0.02 : 0.01)) * (clickNoise.nextFloat() * 2.0f - 1.0f)
                    * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 7000.0 * t + 1.0);
                break;
            default:  // rim / side-stick: a knock with a woody body
                v = 0.3f * (float) std::exp (-t / 0.008)
                    * (float) (0.6 * std::sin (2.0 * juce::MathConstants<double>::pi * (downbeat ? 520.0 : 430.0) * t) + 0.4 * (clickNoise.nextFloat() * 2.0 - 1.0) * std::exp (-t / 0.002));
                break;
        }
        v *= gain;
        l[i] += v; if (r != nullptr) r[i] += v;
    }
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut,
                                                    int numSamples, const juce::AudioIODeviceCallbackContext&)
{
    // how long this block took: close to the block's own length = the computer almost missed it (a click / cut)
    struct SlowCheck
    {
        AudioEngine& e; int n; double t0 = juce::Time::getMillisecondCounterHiRes();
        ~SlowCheck()
        {
            if (e.state.load() != State::Recording || e.sampleRate <= 0) return;
            const double used = juce::Time::getMillisecondCounterHiRes() - t0, budget = 1000.0 * n / e.sampleRate;
            if (used > 0.8 * budget) e.recLog.push (RecordingLog::Kind::SlowBlock, e.position.load(), -1, (int) (100.0 * used / budget));
        }
    } slowCheck { *this, numSamples };

    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], numSamples);

    const juce::ScopedTryLock sl (lock);
    if (! sl.isLocked())
    {
        // the message thread is busy with the lock: never lose what you're recording - keep the inputs for the next block
        if (state.load() == State::Recording && missedInput.getNumChannels() > 0 && missedLen + numSamples <= missedInput.getNumSamples())
        {
            missedChannels = juce::jmin (numIn, missedInput.getNumChannels());
            for (int c = 0; c < missedChannels; ++c)
                if (in[c] != nullptr) missedInput.copyFrom (c, missedLen, in[c], numSamples);
                else missedInput.clear (c, missedLen, numSamples);
            missedLen += numSamples;
            ++rescuedBlocks;
            recLog.push (RecordingLog::Kind::BusyKept, position.load() + missedLen - numSamples);
        }
        else if (state.load() == State::Recording || state.load() == State::Playing)
        {
            ++droppedBlocks;
            if (state.load() == State::Recording) recLog.push (RecordingLog::Kind::InputLost, position.load());
        }
        return;
    }
    if (numSamples > scratch.getNumSamples()) return;
    if (missedLen > 0) writeMissedInput();

    float* outL = numOut > 0 ? out[0] : nullptr;
    float* outR = numOut > 1 ? out[1] : nullptr;
    mixBuffer.clear (0, numSamples);
    float* mixL = mixBuffer.getWritePointer (0);
    float* mixR = mixBuffer.getWritePointer (1);

    const auto st = state.load();
    const int numTracks = juce::jmin (maxTracks, (int) session.tracks.size());   // live inputs
    if (numSamples > inputBuf.getNumSamples()) return;
    renderInstrument (numSamples);

    // ---- gather the live inputs for each track
    for (int t = 0; t < maxTracks; ++t)
    {
        float* dst = inputBuf.getWritePointer (t);
        juce::FloatVectorOperations::clear (dst, numSamples);
        if (t >= numTracks) continue;
        if (session.tracks[(size_t) t].inputChannel == instrumentInput)
        {
            // the instrument you play in SpasiX is this track's input (recorded mono, centre)
            juce::FloatVectorOperations::copy (dst, instBuf.getReadPointer (0), numSamples);
            juce::FloatVectorOperations::add (dst, instBuf.getReadPointer (1), numSamples);
            juce::FloatVectorOperations::multiply (dst, 0.5f, numSamples);
        }
        else
        {
            const int idx = activeIndexFor (session.tracks[(size_t) t].inputChannel);
            if (idx >= 0 && idx < numIn && in[idx] != nullptr)
                juce::FloatVectorOperations::copy (dst, in[idx], numSamples);
        }

        const float pk = bufferPeak (dst, numSamples);
        inputPeak[(size_t) t].store (juce::jmax (pk, inputPeak[(size_t) t].load() * 0.92f));
        if (t < ringTracks && ! liveRing[(size_t) t].empty())
        {
            auto& ring = liveRing[(size_t) t];
            int p = ringPos.load();
            for (int i = 0; i < numSamples; ++i) { ring[(size_t) p] = dst[i]; if (++p >= (int) ring.size()) p = 0; }
            if (t == juce::jmin (numTracks, (int) ringTracks) - 1) ringPos = p;
        }
        historyAccum[(size_t) t] = juce::jmax (historyAccum[(size_t) t], pk);
    }
    if (++historyCounter >= juce::jmax (1, (int) (sampleRate * 0.02) / juce::jmax (1, numSamples)))
    {
        historyCounter = 0;
        for (int t = 0; t < maxTracks; ++t) { pushHistory (t, historyAccum[(size_t) t]); historyAccum[(size_t) t] = 0; }
    }

    lastCallbackMs = juce::Time::getMillisecondCounterHiRes();

    // ---- recording-delay test: bursts out, every input listening
    if (st == State::Calibrating && delayCheck.load())
    {
        const long long pos = position.load();
        const auto len = (long long) delaySignal.size();
        for (int i = 0; i < numSamples; ++i)
            if (pos + i < len) { mixL[i] += delaySignal[(size_t) (pos + i)]; mixR[i] += delaySignal[(size_t) (pos + i)]; }
        for (int c = 0; c < numIn && c < (int) delayHeard.size(); ++c)
            if (in[c] != nullptr)
            {
                auto& h = delayHeard[(size_t) c];
                const int n = (int) juce::jlimit (0LL, (long long) numSamples, (long long) h.size() - pos);
                if (n > 0) std::copy (in[c], in[c] + n, h.begin() + pos);
            }
        position += numSamples;
        if (! delayHeard.empty() && position.load() >= (long long) delayHeard[0].size())
        {
            state = State::Stopped;
            juce::MessageManager::callAsync ([this] { finishDelayCheck(); });
        }
    }
    else if (st == State::Calibrating)
    {
        const long long pos = position.load();
        const int clickLen = (int) (0.03 * sampleRate);
        for (int i = 0; i < numSamples; ++i)
        {
            const long long s = pos + i - testStart;
            if (s < 0 || testInterval <= 0) continue;
            const long long k = s / testInterval;
            const long long into = s - k * testInterval;
            if (k < testClicks && into < clickLen)
            {
                const float v = 0.35f * (float) std::exp (-(double) into / (0.006 * sampleRate))
                              * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1500.0 * (double) into / sampleRate);
                mixL[i] += v; mixR[i] += v;
            }
        }
        position += numSamples;
        if (position.load() > testStart + testClicks * testInterval + (long long) sampleRate)
        {
            state = State::Stopped;
            juce::MessageManager::callAsync ([this] { finishLatencyTest(); });
        }
    }

    // ---- record (dry, unprocessed: all processing stays non-destructive)
    if (st == State::CountIn)
    {
        writeClick (mixL, mixR, numSamples, recordStart - countInSamples.load());   // on the song's own beat grid
        countInSamples -= numSamples;
        if (countInSamples.load() <= 0) state = State::Recording;
    }
    else if (st == State::Recording)
    {
        const long long pos = position.load();
        if (pos == recordStart) recordStartWallMs = lastCallbackMs.load();   // the moment the take's first sample was played out
        // latency compensation: drop the first recordSkip samples of the input
        const int skip = (int) juce::jlimit (0LL, (long long) numSamples, recordSkip - (pos - recordStart));
        if (skip < numSamples)
            for (int t = 0; t < numTracks; ++t)
                if (writers[(size_t) t] != nullptr)
                {
                    const float* chans[1] = { inputBuf.getReadPointer (t) + skip };
                    if (! writers[(size_t) t]->write (chans, numSamples - skip))
                        recLog.push (RecordingLog::Kind::DiskBehind, pos, t, numSamples - skip);
                    // the input reached full scale: note it (at most twice a second per track)
                    if (pos - lastClipPos[(size_t) t] > (long long) (sampleRate * 0.5)
                        && inputBuf.getMagnitude (t, skip, numSamples - skip) >= 0.999f)
                    {
                        lastClipPos[(size_t) t] = pos;
                        recLog.push (RecordingLog::Kind::InputClip, pos, t);
                    }
                }
        recordedSamples += numSamples - skip;
        if (clickOn && session.bpm > 0) detectTiming (numTracks, numSamples, pos);
        if (clickOn) writeClick (mixL, mixR, numSamples, pos);
        addBacking (mixL, mixR, numSamples, pos);
        position += numSamples;
    }
    if (st == State::Stopped && tempoListen.load())
    {
        // "Find my tempo": every live input, mixed, kept for the tempo finder
        const long long fill = tempoFill.load();
        const int n = (int) juce::jlimit (0LL, (long long) numSamples, (long long) tempoAudio.size() - fill);
        for (int i = 0; i < n; ++i)
        {
            float v = 0.0f;
            for (int t = 0; t < numTracks; ++t) v += inputBuf.getSample (t, i);
            tempoAudio[(size_t) (fill + i)] = v;
        }
        tempoFill = fill + n;
    }
    else if (st == State::Stopped && clickPreview.load())
    {
        // "Listen to the click": the metronome on its own, at the song's tempo, before you record
        writeClick (mixL, mixR, numSamples, clickPreviewPos);
        clickPreviewPos += numSamples;
    }
    else if (st == State::SoundCheck)
    {
        const long long fill = checkFill.load();
        const int n = (int) juce::jmin ((long long) numSamples, checkTarget - fill);
        for (int t = 0; t < numTracks; ++t)
            std::copy (inputBuf.getReadPointer (t), inputBuf.getReadPointer (t) + n, checkBuffers[(size_t) t].begin() + fill);
        if (scanning)   // every input the interface has, not just the tracks
            for (int c = 0; c < numIn && c < (int) scanBuffers.size(); ++c)
                if (in[c] != nullptr) std::copy (in[c], in[c] + n, scanBuffers[(size_t) c].begin() + fill);
        checkFill = fill + n;
        if (checkFill.load() >= checkTarget)
        {
            state = State::Stopped;
            if (scanning)
            {
                juce::MessageManager::callAsync ([this]
                {
                    std::vector<std::vector<float>> bufs;
                    std::vector<int> chans;
                    double fs;
                    {
                        const juce::ScopedLock l2 (lock);
                        bufs = std::move (scanBuffers);
                        scanBuffers.clear();
                        chans = activeInputs;
                        fs = sampleRate;
                        scanning = false;
                    }
                    juce::Thread::launch ([this, bufs = std::move (bufs), chans, fs]
                    {
                        std::vector<std::pair<int, InputGuess>> out;
                        for (size_t c = 0; c < bufs.size(); ++c)
                            out.push_back ({ c < chans.size() ? chans[c] : (int) c, guessInstrument (bufs[c].data(), (int) bufs[c].size(), fs) });
                        juce::MessageManager::callAsync ([this, out]
                        {
                            { const juce::ScopedLock l3 (lock); scanResults = out; }
                            scanReady = true;
                            sendChangeMessage();
                        });
                    });
                });
            }
            else
            juce::MessageManager::callAsync ([this]
            {
                // copy under the lock, analyse on a background thread so audio never stalls
                std::vector<std::vector<float>> buffers;
                std::vector<SourceType> sources;
                double fs;
                {
                    const juce::ScopedLock l2 (lock);
                    for (int t = 0; t < (int) session.tracks.size() && t < maxTracks; ++t)
                    {
                        buffers.push_back (checkBuffers[(size_t) t]);
                        sources.push_back (session.tracks[(size_t) t].source);
                    }
                    fs = sampleRate;
                }
                juce::Thread::launch ([this, buffers = std::move (buffers), sources = std::move (sources), fs]
                {
                    std::vector<TakeReport> results;
                    for (size_t t = 0; t < buffers.size(); ++t)
                        results.push_back (analyzeTake (buffers[t].data(), (int) buffers[t].size(), fs, sources[t]));
                    juce::MessageManager::callAsync ([this, results = std::move (results)]() mutable
                    {
                        {
                            const juce::ScopedLock l3 (lock);
                            checkResults = std::move (results);
                        }
                        soundCheckReady = true;
                        sendChangeMessage();
                    });
                });
            });
        }
    }

    // ---- choose what goes through the strips: playback or live monitoring
    // layering: the take's own tracks play while the new parts record (the record branch already moved the position)
    const bool layering = st == State::Recording && overdubTake >= 0;
    const bool playing = st == State::Playing || layering;
    int numStrips = numTracks;
    double autoTime = -1.0;
    if (playing)
    {
        const long long pos = layering ? position.load() - numSamples : position.load();
        autoTime = (double) (pos + numSamples / 2) / sampleRate;
        for (int t = 0; t < maxTracks; ++t)
        {
            float* dst = scratch.getWritePointer (t);
            juce::FloatVectorOperations::clear (dst, numSamples);
            const auto& b = loaded[(size_t) t];
            const int avail = (int) juce::jlimit (0LL, (long long) numSamples, (long long) b.getNumSamples() - pos);
            if (avail > 0 && pos >= 0) juce::FloatVectorOperations::copy (dst, b.getReadPointer (0) + pos, avail);
        }
        numStrips = juce::jmin (maxTracks, loadedTracks);
        if (layering)
        {
            // hear yourself next to the take: the new parts go through their own (clean) strips
            for (int k = 0; k < numTracks && overdubBase + k < maxTracks; ++k)
                if (monitorOn && session.tracks[(size_t) k].inputChannel != instrumentInput)   // the instrument is heard directly already
                    juce::FloatVectorOperations::copy (scratch.getWritePointer (overdubBase + k), inputBuf.getReadPointer (k), numSamples);
            numStrips = juce::jmin (maxTracks, overdubBase + numTracks);
        }
        else
        {
            if (clickOn) writeClick (mixL, mixR, numSamples, pos);
            addBacking (mixL, mixR, numSamples, pos);
            position += numSamples;
            if (position.load() >= loadedLength + (long long) (sampleRate * 2.0))
            {
                state = State::Stopped;
                position = 0;
                juce::MessageManager::callAsync ([this] { sendChangeMessage(); });
            }
        }
    }

    const bool live = ! playing && monitorOn;
    if (live)
        for (int t = 0; t < numTracks; ++t)
        {
            if (session.tracks[(size_t) t].inputChannel == instrumentInput) juce::FloatVectorOperations::clear (scratch.getWritePointer (t), numSamples);
            else juce::FloatVectorOperations::copy (scratch.getWritePointer (t), inputBuf.getReadPointer (t), numSamples);
        }
    if (playing || live)
    {
        // Split Rig: subtract guitar bleed from the vocal mic using the guitar line as reference
        if (session.bleedCancel && numStrips >= 2 && (playing || monitorFx) && ! fxBypass.load())
        {
            // playback follows the take's own tracks; live monitoring follows the setup
            int ref = -1, mic = -1;
            for (int t = 0; t < numStrips; ++t)
            {
                const int role = playing ? liveRoles[(size_t) t]
                               : session.tracks[(size_t) t].source == SourceType::Vocal ? (int) Balancer::Vocal
                               : session.tracks[(size_t) t].isBleedReference ? (int) Balancer::Guitar : (int) Balancer::Other;
                if (role == Balancer::Guitar && ref < 0) ref = t;
                else if (role == Balancer::Vocal && mic < 0) mic = t;
            }
            if (ref >= 0 && mic >= 0 && numSamples <= (int) stemTmpL.size())
            {
                std::copy (scratch.getReadPointer (ref), scratch.getReadPointer (ref) + numSamples, stemTmpL.begin());
                bleed.process (scratch.getWritePointer (mic), stemTmpL.data(), numSamples);
                bleedReduction = bleed.getApproxReductionDb();
                if (playing && liveGuitarMic) bleed2.process (scratch.getWritePointer (ref), scratch.getReadPointer (mic), numSamples);
            }
        }
        // AI balance after the bleed cleaning (the cleaner needs the guitar line untouched)
        if (playing && balanceOn.load() && ! fxBypass.load())
        {
            std::array<float*, maxTracks> ins {};
            for (int t = 0; t < maxTracks; ++t) ins[(size_t) t] = scratch.getWritePointer (t);
            balancer.process (ins.data(), liveRoles.data(), maxTracks, numSamples);
        }

        bool anySolo = false;
        for (int t = 0; t < numStrips; ++t) anySolo |= trackSolo[(size_t) t].load();
        for (auto& ls : loadedStems) anySolo |= ls->info.solo;
        // automation: each track's volume / pan / room at this moment of the song
        if (playing && autoTime >= 0.0 && automationOn.load() && ! fxBypass.load()) applyAutomation (strips, autoLanes, numStrips, autoTime);
        else for (int t = 0; t < numStrips; ++t) strips[(size_t) t].clearAutomation();
        // groups: when playing, every track goes into its group bus (glue, group fader), then into the mix
        const bool useGroups = playing && numSamples <= groupBuf.getNumSamples();
        bool anyGroupSolo = false;
        std::array<bool, spasix::numGroups> groupUsed {};
        if (useGroups)
        {
            for (auto& gs : groupSettings) anyGroupSolo |= gs.solo;
            groupBuf.clear (0, numSamples);
            if (sharedRoom.isOn()) sharedRoom.clearSend (numSamples);
        }

        for (int t = 0; t < numStrips; ++t)
        {
            if (anySolo && ! trackSolo[(size_t) t].load()) continue;
            const int grp = juce::jlimit (0, spasix::numGroups - 1, liveGroups[(size_t) t]);
            if (useGroups && anyGroupSolo && ! groupSettings[(size_t) grp].solo) continue;
            float* outL = useGroups ? groupBuf.getWritePointer (2 * grp) : mixL;
            float* outR = useGroups ? groupBuf.getWritePointer (2 * grp + 1) : mixR;
            if (useGroups && (playing || monitorFx)) groupUsed[(size_t) grp] = true;
            if (playing && pluginSound.load() && ! trackPlugins[(size_t) t].empty() && ! fxBypass.load() && ! pluginsOffline.load()
                && numSamples <= (int) stemTmpL.size())
            {
                // the track's own effects, then its plugins (FabFilter, Waves...), then into the mix
                std::fill (stemTmpL.begin(), stemTmpL.begin() + numSamples, 0.0f);
                std::fill (stemTmpR.begin(), stemTmpR.begin() + numSamples, 0.0f);
                strips[(size_t) t].process (scratch.getReadPointer (t), stemTmpL.data(), stemTmpR.data(), numSamples);
                runPlugins (trackPlugins[(size_t) t], stemTmpL.data(), stemTmpR.data(), numSamples, pluginMidi, pluginTmp);
                juce::FloatVectorOperations::add (outL, stemTmpL.data(), numSamples);
                juce::FloatVectorOperations::add (outR, stemTmpR.data(), numSamples);
                trackPeak[(size_t) t] = strips[(size_t) t].getPeak();
                trackGr[(size_t) t] = strips[(size_t) t].getGainReductionDb();
            }
            else if (! playing && monitorFx)
            {
                // studio sound in the headphones while you record (the file stays dry)
                monitorStrips[(size_t) t].process (scratch.getReadPointer (t), mixL, mixR, numSamples);
                trackPeak[(size_t) t] = monitorStrips[(size_t) t].getPeak();
            }
            else if ((playing || monitorFx) && t == analyserTrack.load() && numSamples <= (int) stemTmpL.size())
            {
                // the track the Pro EQ is looking at: through its strip on its own, into the analyser, then into the mix
                std::fill (stemTmpL.begin(), stemTmpL.begin() + numSamples, 0.0f);
                std::fill (stemTmpR.begin(), stemTmpR.begin() + numSamples, 0.0f);
                strips[(size_t) t].process (scratch.getReadPointer (t), stemTmpL.data(), stemTmpR.data(), numSamples);
                writeAnalyser (scratch.getReadPointer (t), stemTmpL.data(), stemTmpR.data(), numSamples);
                juce::FloatVectorOperations::add (outL, stemTmpL.data(), numSamples);
                juce::FloatVectorOperations::add (outR, stemTmpR.data(), numSamples);
                trackPeak[(size_t) t] = strips[(size_t) t].getPeak();
                trackGr[(size_t) t] = strips[(size_t) t].getGainReductionDb();
            }
            else if (playing || monitorFx)
            {
                strips[(size_t) t].process (scratch.getReadPointer (t), outL, outR, numSamples);
                trackPeak[(size_t) t] = strips[(size_t) t].getPeak();
                trackGr[(size_t) t] = strips[(size_t) t].getGainReductionDb();
            }
            else
            {
                // dry monitoring, centred
                juce::FloatVectorOperations::add (mixL, scratch.getReadPointer (t), numSamples);
                juce::FloatVectorOperations::add (mixR, scratch.getReadPointer (t), numSamples);
            }
        }
        if (useGroups)
        {
            for (int g = 0; g < spasix::numGroups; ++g)
            {
                if (! groupUsed[(size_t) g]) { groupPeak[(size_t) g] = 0.0f; groupGr[(size_t) g] = 0.0f; continue; }
                float* gl = groupBuf.getWritePointer (2 * g);
                float* gr = groupBuf.getWritePointer (2 * g + 1);
                if (! fxBypass.load()) groupBus[(size_t) g].process (gl, gr, numSamples);
                juce::FloatVectorOperations::add (mixL, gl, numSamples);
                juce::FloatVectorOperations::add (mixR, gr, numSamples);
                groupPeak[(size_t) g] = groupBus[(size_t) g].getPeak();
                groupGr[(size_t) g] = groupBus[(size_t) g].getGainReductionDb();
            }
            if (sharedRoom.isOn() && ! fxBypass.load()) sharedRoom.process (mixL, mixR, numSamples);
        }

        // AI backing vocals, AI band and imported beats
        if (playing)
        {
            const long long pos = position.load() - numSamples;   // position was already advanced
            for (auto& ls : loadedStems)
            {
                if (ls->info.mute || (anySolo && ! ls->info.solo)) continue;
                const auto& b = ls->buffer;
                const int avail = (int) juce::jlimit (0LL, (long long) numSamples, (long long) b.getNumSamples() - pos);
                if (avail <= 0 || pos < 0) continue;
                if (ls->strip != nullptr)
                    ls->strip->process (b.getReadPointer (0) + pos, mixL, mixR, avail);
                else if (ls->hasChain && ! fxBypass.load() && avail <= (int) stemTmpL.size())
                {
                    // song polish: stereo inserts on the imported song (Original = FX bypass)
                    const float g = juce::Decibels::decibelsToGain (ls->info.gainDb);
                    std::copy (b.getReadPointer (0) + pos, b.getReadPointer (0) + pos + avail, stemTmpL.begin());
                    const float* rsrc = b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0) + pos;
                    std::copy (rsrc, rsrc + avail, stemTmpR.begin());
                    ls->chain.process (stemTmpL.data(), stemTmpR.data(), avail, session.bpm);
                    const float ang = (juce::jlimit (-1.0f, 1.0f, ls->info.pan) + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
                    juce::FloatVectorOperations::addWithMultiply (mixL, stemTmpL.data(), g * std::cos (ang) * 1.414f, avail);
                    juce::FloatVectorOperations::addWithMultiply (mixR, stemTmpR.data(), g * std::sin (ang) * 1.414f, avail);
                }
                else
                {
                    const float g = juce::Decibels::decibelsToGain (ls->info.gainDb);
                    const float ang = (juce::jlimit (-1.0f, 1.0f, ls->info.pan) + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
                    juce::FloatVectorOperations::addWithMultiply (mixL, b.getReadPointer (0) + pos, g * std::cos (ang) * 1.414f, avail);
                    juce::FloatVectorOperations::addWithMultiply (mixR, b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0) + pos, g * std::sin (ang) * 1.414f, avail);
                }
            }
        }

        if (playing && masterPreview && ! fxBypass.load())
        {
            // plugin sound with master plugins: Ozone / Pro-L instead of the SpasiX master
            if (pluginSound.load() && ! masterPlugins.empty() && ! pluginsOffline.load()) runPlugins (masterPlugins, mixL, mixR, numSamples, pluginMidi, pluginTmp);
            else master.process (mixL, mixR, numSamples);
        }
    }

    // a file from the Pool playing inside SpasiX
    if (previewPlaying.load())
    {
        juce::FloatVectorOperations::clear (mixL, numSamples);
        juce::FloatVectorOperations::clear (mixR, numSamples);
        const long long pos = previewPos.load();
        const int avail = (int) juce::jlimit (0LL, (long long) numSamples, (long long) previewBuf.getNumSamples() - pos);
        if (avail > 0)
        {
            juce::FloatVectorOperations::copyWithMultiply (mixL, previewBuf.getReadPointer (0) + pos, previewGain.load(), avail);
            juce::FloatVectorOperations::copyWithMultiply (mixR, previewBuf.getReadPointer (1) + pos, previewGain.load(), avail);
        }
        previewPos += numSamples;
        if (previewPos.load() >= previewBuf.getNumSamples()) { previewPlaying = false; previewPos = 0; }
    }
    // comparing versions in the Pool: the chosen version replaces everything else
    else if (comparePlaying.load())
    {
        juce::FloatVectorOperations::clear (mixL, numSamples);
        juce::FloatVectorOperations::clear (mixR, numSamples);
        const int a = compareActive.load();
        const auto& b = compareBuf[(size_t) a];
        const long long pos = comparePos.load();
        const int avail = (int) juce::jlimit (0LL, (long long) numSamples, (long long) b.getNumSamples() - pos);
        if (avail > 0)
        {
            const float g = compareLevelMatch.load() ? compareGain[(size_t) a] : 1.0f;
            juce::FloatVectorOperations::copyWithMultiply (mixL, b.getReadPointer (0) + pos, g, avail);
            juce::FloatVectorOperations::copyWithMultiply (mixR, b.getReadPointer (1) + pos, g, avail);
        }
        comparePos += numSamples;
        int longest = 0;
        for (auto& cb : compareBuf) longest = juce::jmax (longest, cb.getNumSamples());
        if (comparePos.load() >= longest) { comparePlaying = false; comparePos = 0; }
    }

    // the instrument you're playing is always heard, straight away (it has no sound of its own in the room)
    if (instrumentOn.load() && ! previewPlaying.load() && ! comparePlaying.load())
    {
        juce::FloatVectorOperations::add (mixL, instBuf.getReadPointer (0), numSamples);
        juce::FloatVectorOperations::add (mixR, instBuf.getReadPointer (1), numSamples);
    }

    // what you hear: volume, then a transparent safety limiter (exports are rendered separately and never touched)
    {
        const float g = outputGain.load();
        juce::FloatVectorOperations::multiply (mixL, g, numSamples);
        juce::FloatVectorOperations::multiply (mixR, g, numSamples);
        safety.process (mixL, mixR, numSamples);
    }
    meterLufs.process (mixL, mixR, numSamples);
    masterLufs = meterLufs.getLufs();
    masterPeakL = juce::jmax (bufferPeak (mixL, numSamples), masterPeakL.load() * 0.9f);
    masterPeakR = juce::jmax (bufferPeak (mixR, numSamples), masterPeakR.load() * 0.9f);

    if (bridge.isOpen())
    {
        bridge.push (mixL, mixR, numSamples);
        return;
    }
    if (outL != nullptr) juce::FloatVectorOperations::copy (outL, mixL, numSamples);
    if (outR != nullptr) juce::FloatVectorOperations::copy (outR, mixR, numSamples);
    else if (outL != nullptr) juce::FloatVectorOperations::add (outL, mixR, numSamples);
}

void AudioEngine::renameTrack (int takeIndex, int track, const juce::String& name)
{
    if (takeIndex < 0 || takeIndex >= takes.size() || name.trim().isEmpty()) return;
    auto& t = takes.getReference (takeIndex);
    if (track < 0 || track >= t.trackNames.size()) return;
    t.trackNames.set (track, name.trim());
    writeTakeMeta (t);
    sendChangeMessage();
}

void AudioEngine::setTrackSource (int takeIndex, int track, spasix::SourceType src)
{
    if (takeIndex < 0 || takeIndex >= takes.size() || track < 0) return;
    auto& t = takes.getReference (takeIndex);
    while (t.sources.size() <= track) t.sources.add ((int) spasix::SourceType::Generic);
    t.sources.set (track, (int) src);
    writeTakeMeta (t);
    sendChangeMessage();
}

void AudioEngine::setMonitorSettings (int track, const spasix::ChannelSettings& s)
{
    if (track < 0 || track >= maxTracks) return;
    const juce::ScopedLock sl (lock);
    monitorStrips[(size_t) track].setSettings (s);
}

void AudioEngine::setTrackColour (int takeIndex, int track, juce::Colour c)
{
    if (takeIndex < 0 || takeIndex >= takes.size() || track < 0) return;
    auto& t = takes.getReference (takeIndex);
    while (t.colours.size() <= track) t.colours.add (0);
    t.colours.set (track, (int) c.getARGB());
    writeTakeMeta (t);
    sendChangeMessage();
}

bool AudioEngine::delayTrack (int takeIndex, int track, int samples)
{
    if (takeIndex < 0 || takeIndex >= takes.size() || track < 0 || track >= takes[takeIndex].trackFiles.size() || samples == 0) return false;
    const auto f = takes[takeIndex].trackFiles[track];
    std::unique_ptr<juce::AudioFormatReader> rd { formats.createReaderFor (f) };
    if (rd == nullptr) return false;
    const int chans = (int) rd->numChannels, n = (int) rd->lengthInSamples;
    const double rate = rd->sampleRate;
    juce::AudioBuffer<float> b (chans, n);
    rd->read (&b, 0, n, 0, true, true);
    rd.reset();
    const auto keep = f.getParentDirectory().getChildFile ("Before sync").getChildFile (f.getFileName());
    keep.getParentDirectory().createDirectory();
    if (! keep.existsAsFile() && ! f.copyFileTo (keep)) return false;   // never changed without its original kept
    for (int c = 0; c < chans; ++c)
    {
        std::vector<float> x (b.getReadPointer (c), b.getReadPointer (c) + n);
        spasix::shiftEarlier (x, -(long long) samples);
        b.copyFrom (c, 0, x.data(), n);
    }
    juce::WavAudioFormat wav;
    const auto tmp = f.getSiblingFile (f.getFileNameWithoutExtension() + ".align.tmp");
    {
        auto w = makeWriter (wav, tmp, rate, chans, 24);
        if (w == nullptr || ! w->writeFromAudioSampleBuffer (b, 0, n)) { tmp.deleteFile(); return false; }
    }
    return safeReplace (tmp, f);
}

void AudioEngine::renameTake (int takeIndex, const juce::String& title)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto& t = takes.getReference (takeIndex);
    t.title = title.trim();
    writeTakeMeta (t);
    sendChangeMessage();
}

void AudioEngine::setArtist (const juce::String& a)
{
    artist = a.trim();
    auto f = getSongFolder().getChildFile ("song.json");
    auto o = juce::JSON::parse (f);
    if (! o.isObject()) o = juce::var (new juce::DynamicObject());
    o.getDynamicObject()->setProperty ("artist", artist);
    getSongFolder().createDirectory();
    f.replaceWithText (juce::JSON::toString (o));
}

juce::String AudioEngine::artistOf (const juce::File& songFolder)
{
    return juce::JSON::parse (songFolder.getChildFile ("song.json"))["artist"].toString();
}

void AudioEngine::setTrackNotes (int takeIndex, int track, const juce::String& text)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return;
    auto& t = takes.getReference (takeIndex);
    if (track < 0) t.songNotes = text;
    else { while (t.notes.size() <= track) t.notes.add ({}); t.notes.set (track, text); }
    writeTakeMeta (t);
    sendChangeMessage();
}

// ============================================================== live timing

void AudioEngine::detectTiming (int numTracks, int numSamples, long long pos)
{
    // a note / strum = the short-term level jumping well above the recent level
    const double beatLen = 60.0 / session.bpm * sampleRate;
    const double grid = beatLen * 0.5;   // 8th notes
    const float aFast = 1.0f - std::exp (-1.0f / (float) (sampleRate * 0.004));
    const float aSlow = 1.0f - std::exp (-1.0f / (float) (sampleRate * 0.12));
    const long long refractory = (long long) (sampleRate * 0.12);
    for (int t = 0; t < numTracks; ++t)
    {
        if (session.tracks[(size_t) t].inputChannel == instrumentInput) continue;
        const float* x = inputBuf.getReadPointer (t);
        float f = onsetFast[(size_t) t], s = onsetSlow[(size_t) t];
        for (int i = 0; i < numSamples; ++i)
        {
            const float a = std::abs (x[i]);
            f += aFast * (a - f);
            s += aSlow * (a - s);
            const long long at = pos + i;
            if (f > 0.02f && f > 3.0f * s + 0.003f && at - lastOnset[(size_t) t] > refractory)
            {
                lastOnset[(size_t) t] = at;
                // when it really happened on the timeline: the input reaches us recordSkip samples late
                const double when = (double) (at - recordSkip) - (double) recordStart;
                if (when < 0) continue;
                const double nearest = std::round (when / grid) * grid;
                const float ms = (float) ((when - nearest) / sampleRate * 1000.0);
                if (std::abs (ms) > grid / sampleRate * 1000.0 * 0.45) continue;   // between the grid lines: not a beat note
                const int n = timingHits.load();
                const float k = n < 4 ? 1.0f / (float) (n + 1) : 0.25f;   // follows the last few notes
                timingAvgMs = timingAvgMs.load() + k * (ms - timingAvgMs.load());
                timingHits = n + 1;
            }
        }
        onsetFast[(size_t) t] = f; onsetSlow[(size_t) t] = s;
    }
}

// ============================================================== instruments

void AudioEngine::setInstrumentActive (bool on)
{
    instrumentOn = on;
    if (! on) keyboardState.allNotesOff (0);
    if (on) enableMidiInputs();
}

juce::StringArray AudioEngine::enableMidiInputs()
{
    juce::StringArray names;
    for (auto& d : juce::MidiInput::getAvailableDevices())
    {
        if (! deviceManager.isMidiInputDeviceEnabled (d.identifier)) deviceManager.setMidiInputDeviceEnabled (d.identifier, true);
        names.add (d.name);
    }
    deviceManager.removeMidiInputDeviceCallback ({}, &midiCollector);
    deviceManager.addMidiInputDeviceCallback ({}, &midiCollector);
    return names;
}

void AudioEngine::renderInstrument (int numSamples)
{
    instBuf.clear (0, numSamples);
    if (! instrumentOn.load()) { instrumentLevel = 0.0f; return; }
    const int p = pendingPatch.exchange (-1);
    if (p >= 0) { synth.setPatch ((InstrumentPatch) p); currentPatch = p; }
    midiBlock.clear();
    midiCollector.removeNextBlockOfMessages (midiBlock, numSamples);
    keyboardState.processNextMidiBuffer (midiBlock, 0, numSamples, true);   // the on-screen / computer keys join the MIDI keyboard
    float* l = instBuf.getWritePointer (0);
    float* r = instBuf.getWritePointer (1);
    int done = 0;
    for (const auto meta : midiBlock)
    {
        const auto m = meta.getMessage();
        const int at = juce::jlimit (done, numSamples, meta.samplePosition);
        if (at > done) { synth.render (l + done, r + done, at - done); done = at; }   // each note starts on its own sample
        if (m.isNoteOn())                  synth.noteOn (m.getNoteNumber(), m.getFloatVelocity());
        else if (m.isNoteOff())            synth.noteOff (m.getNoteNumber());
        else if (m.isSustainPedalOn())     synth.sustainPedal (true);
        else if (m.isSustainPedalOff())    synth.sustainPedal (false);
        else if (m.isAllNotesOff() || m.isAllSoundOff()) synth.allNotesOff();
    }
    if (done < numSamples) synth.render (l + done, r + done, numSamples - done);
    const float g = instrumentGain.load();
    if (std::abs (g - 1.0f) > 1e-4f) { juce::FloatVectorOperations::multiply (l, g, numSamples); juce::FloatVectorOperations::multiply (r, g, numSamples); }
    instrumentLevel = juce::jmax (synth.getLevel() * g, instrumentLevel.load() * 0.9f);
}

// ============================================================== timeline edits

void AudioEngine::applyEdits (juce::AudioBuffer<float>& b, double fs, const std::vector<TimelineEdit>& edits, int trackIndex)
{
    const int fadeLen = (int) (fs * 0.01);   // 10 ms, so no edit ever clicks
    for (const auto& e : edits)
    {
        const int n = b.getNumSamples();
        if (n == 0) return;
        const int s = juce::jlimit (0, n, (int) (e.start * fs));
        const int en = juce::jlimit (s, n, (int) (e.end * fs));
        switch (e.type)
        {
            case TimelineEdit::Cut:
            case TimelineEdit::KeepOnly:
            {
                juce::AudioBuffer<float> out;
                if (e.type == TimelineEdit::Cut)
                {
                    out.setSize (b.getNumChannels(), n - (en - s));
                    for (int c = 0; c < b.getNumChannels(); ++c)
                    {
                        out.copyFrom (c, 0, b, c, 0, s);
                        out.copyFrom (c, s, b, c, en, n - en);
                    }
                    // smooth the join
                    for (int c = 0; c < out.getNumChannels(); ++c)
                        for (int i = 0; i < fadeLen && s - fadeLen + i >= 0 && s + i < out.getNumSamples(); ++i)
                        {
                            const float t = (float) i / (float) fadeLen;
                            out.setSample (c, s - fadeLen + i, out.getSample (c, s - fadeLen + i) * (1.0f - 0.5f * t));
                            out.setSample (c, s + i, out.getSample (c, s + i) * (0.5f + 0.5f * t));
                        }
                }
                else
                {
                    out.setSize (b.getNumChannels(), en - s);
                    for (int c = 0; c < b.getNumChannels(); ++c) out.copyFrom (c, 0, b, c, s, en - s);
                    for (int c = 0; c < out.getNumChannels(); ++c)
                    {
                        out.applyGainRamp (c, 0, juce::jmin (fadeLen, out.getNumSamples()), 0.0f, 1.0f);
                        const int f = juce::jmin (fadeLen, out.getNumSamples());
                        out.applyGainRamp (c, out.getNumSamples() - f, f, 1.0f, 0.0f);
                    }
                }
                b = std::move (out);
                break;
            }
            case TimelineEdit::Silence:
            {
                if (e.track >= 0 && e.track != trackIndex) break;
                for (int c = 0; c < b.getNumChannels(); ++c)
                {
                    const int f1 = juce::jmin (fadeLen, en - s);
                    b.applyGainRamp (c, s, f1, 1.0f, 0.0f);
                    if (en - s > 2 * fadeLen) b.clear (c, s + fadeLen, en - s - 2 * fadeLen);
                    if (en - s > fadeLen) b.applyGainRamp (c, juce::jmax (s + f1, en - fadeLen), juce::jmin (fadeLen, en - s - f1), 0.0f, 1.0f);
                }
                break;
            }
            case TimelineEdit::FadeIn:
                for (int c = 0; c < b.getNumChannels(); ++c) { b.clear (c, 0, s); b.applyGainRamp (c, s, en - s, 0.0f, 1.0f); }
                break;
            case TimelineEdit::Move:
            case TimelineEdit::Copy:
            {
                // a part of one track picked up and put somewhere else (Move leaves silence behind, Copy doesn't)
                if (e.track >= 0 && e.track != trackIndex) break;
                const int len = en - s;
                const int dst = (int) std::lround ((e.start + e.shift) * fs);
                if (len <= 2 * fadeLen || dst < 0) break;
                juce::AudioBuffer<float> part (b.getNumChannels(), len);
                for (int c = 0; c < b.getNumChannels(); ++c)
                {
                    part.copyFrom (c, 0, b, c, s, len);
                    part.applyGainRamp (c, 0, fadeLen, 0.0f, 1.0f);
                    part.applyGainRamp (c, len - fadeLen, fadeLen, 1.0f, 0.0f);
                }
                if (e.type == TimelineEdit::Move)
                    for (int c = 0; c < b.getNumChannels(); ++c)
                    {
                        b.applyGainRamp (c, s, fadeLen, 1.0f, 0.0f);
                        b.clear (c, s + fadeLen, len - 2 * fadeLen);
                        b.applyGainRamp (c, en - fadeLen, fadeLen, 0.0f, 1.0f);
                    }
                if (dst + len > b.getNumSamples()) b.setSize (b.getNumChannels(), dst + len, true, true, false);
                for (int c = 0; c < b.getNumChannels(); ++c)
                {
                    float* d = b.getWritePointer (c);
                    const float* p = part.getReadPointer (c);
                    for (int i = 0; i < len; ++i)
                    {
                        // the part replaces what was there, with soft edges
                        const float w = i < fadeLen ? (float) i / fadeLen : i >= len - fadeLen ? (float) (len - i) / fadeLen : 1.0f;
                        d[dst + i] = d[dst + i] * (1.0f - w) + p[i];
                    }
                }
                break;
            }
            case TimelineEdit::FadeOut:
                for (int c = 0; c < b.getNumChannels(); ++c) { b.applyGainRamp (c, s, en - s, 1.0f, 0.0f); b.clear (c, en, n - en); }
                break;
        }
    }
}

void AudioEngine::saveEdits (const Take& t)
{
    juce::Array<juce::var> arr;
    for (auto& e : t.edits)
    {
        auto o = SettingsIO::obj();
        SettingsIO::set (o, "type", (int) e.type);
        SettingsIO::set (o, "start", e.start);
        SettingsIO::set (o, "end", e.end);
        SettingsIO::set (o, "track", e.track);
        SettingsIO::set (o, "shift", e.shift);
        arr.add (o);
    }
    t.folder.getChildFile ("edits.json").replaceWithText (juce::JSON::toString (juce::var (arr)));
}

void AudioEngine::addEdit (const TimelineEdit& e)
{
    lastEditMs = juce::Time::getMillisecondCounterHiRes();
    const int ti = selectedTake;
    if (ti < 0 || ti >= takes.size()) return;
    if (state != State::Stopped) stop();
    takes.getReference (ti).edits.push_back (e);
    redoEdits.clear();
    { const juce::ScopedLock sl (lock); autoUndo.push_back (autoLanes); }
    autoRedo.clear();
    moveAutomationFor (e);
    saveEdits (takes[ti]);
    selectTake (ti);
}

void AudioEngine::moveAutomationFor (const TimelineEdit& e)
{
    // only edits on the whole song move the timeline
    if (e.track >= 0 || (e.type != TimelineEdit::Cut && e.type != TimelineEdit::KeepOnly)) return;
    {
        const juce::ScopedLock sl (lock);
        for (auto& tr : autoLanes)
            for (auto& pts : tr)
            {
                if (pts.empty()) continue;
                std::vector<AutoPoint> out;
                const float atStart = automationAt (pts, e.start, 0.0f), atEnd = automationAt (pts, e.end, 0.0f);
                if (e.type == TimelineEdit::Cut)
                {
                    const double gap = e.end - e.start;
                    for (auto& p : pts)
                    {
                        if (p.t < e.start) out.push_back (p);
                        else if (p.t > e.end) out.push_back ({ p.t - gap, p.v });
                    }
                    // the join keeps both sides' values
                    out.push_back ({ e.start - 0.001, atStart });
                    out.push_back ({ e.start, atEnd });
                }
                else
                {
                    out.push_back ({ 0.0, atStart });
                    for (auto& p : pts) if (p.t > e.start && p.t < e.end) out.push_back ({ p.t - e.start, p.v });
                    out.push_back ({ e.end - e.start, atEnd });
                }
                std::sort (out.begin(), out.end(), [] (const AutoPoint& a, const AutoPoint& b) { return a.t < b.t; });
                out.erase (std::remove_if (out.begin(), out.end(), [] (const AutoPoint& p) { return p.t < 0.0; }), out.end());
                pts = std::move (out);
            }
    }
    saveAutomation();
}

bool AudioEngine::canUndoEdit() const
{
    return selectedTake >= 0 && selectedTake < takes.size() && ! takes[selectedTake].edits.empty();
}

void AudioEngine::undoEdit()
{
    if (! canUndoEdit()) return;
    if (state != State::Stopped) stop();
    auto& t = takes.getReference (selectedTake);
    redoEdits.push_back (t.edits.back());
    t.edits.pop_back();
    if (! autoUndo.empty())
    {
        {
            const juce::ScopedLock sl (lock);
            autoRedo.push_back (autoLanes);
            autoLanes = autoUndo.back();
        }
        autoUndo.pop_back();
        saveAutomation();
    }
    saveEdits (t);
    selectTake (selectedTake);
}

void AudioEngine::redoEdit()
{
    if (redoEdits.empty() || selectedTake < 0) return;
    if (state != State::Stopped) stop();
    auto& t = takes.getReference (selectedTake);
    t.edits.push_back (redoEdits.back());
    redoEdits.pop_back();
    if (! autoRedo.empty())
    {
        {
            const juce::ScopedLock sl (lock);
            autoUndo.push_back (autoLanes);
            autoLanes = autoRedo.back();
        }
        autoRedo.pop_back();
        saveAutomation();
    }
    saveEdits (t);
    selectTake (selectedTake);
}

// ============================================================== groups (buses) and the shared room

std::array<int, AudioEngine::maxTracks> AudioEngine::groupsFor (const Take& t, const std::array<ChannelSettings, maxTracks>& cs) const
{
    std::array<int, maxTracks> g {};
    for (int i = 0; i < maxTracks; ++i)
    {
        const int own = cs[(size_t) i].busGroup;
        const auto src = i < t.sources.size() ? (SourceType) t.sources[i]
                       : i < (int) session.tracks.size() ? session.tracks[(size_t) i].source : SourceType::Generic;
        g[(size_t) i] = own >= 0 && own < spasix::numGroups ? own : (int) spasix::groupOf (src);
    }
    return g;
}

int AudioEngine::groupOfTrack (int takeIndex, int track) const
{
    if (takeIndex < 0 || takeIndex >= takes.size() || track < 0 || track >= maxTracks) return (int) spasix::Group::Other;
    const juce::ScopedLock sl (lock);
    return groupsFor (takes.getReference (takeIndex), settings)[(size_t) track];
}

void AudioEngine::refreshLiveGroups()
{
    if (selectedTake < 0 || selectedTake >= takes.size()) return;
    const juce::ScopedLock sl (lock);
    liveGroups = groupsFor (takes.getReference (selectedTake), settings);
}

spasix::GroupSettings AudioEngine::getGroupSettings (int g) const
{
    const juce::ScopedLock sl (lock);
    return groupSettings[(size_t) juce::jlimit (0, spasix::numGroups - 1, g)];
}

void AudioEngine::setGroupSettings (int g, const spasix::GroupSettings& s)
{
    if (g < 0 || g >= spasix::numGroups) return;
    const juce::ScopedLock sl (lock);
    groupSettings[(size_t) g] = s;
    groupBus[(size_t) g].set (s);
    mixDirty = true;
}

spasix::RoomSettings AudioEngine::getRoomSettings() const
{
    const juce::ScopedLock sl (lock);
    return roomSettings;
}

void AudioEngine::setRoomSettings (const spasix::RoomSettings& s)
{
    const juce::ScopedLock sl (lock);
    const bool wasOn = roomSettings.on;
    roomSettings = s;
    sharedRoom.set (s);
    if (s.on && ! wasOn) sharedRoom.reset();
    mixDirty = true;
}

void AudioEngine::setTrackGroup (int track, int group)
{
    if (track < 0 || track >= maxTracks) return;
    auto cs = getTrackSettings (track);
    cs.busGroup = group;
    setTrackSettings (track, cs);
    refreshLiveGroups();
    sendChangeMessage();
}

juce::String AudioEngine::organiseSession (int takeIndex)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return "Open a take first.";
    const auto t = takes[takeIndex];
    const int numT = juce::jmin ((int) t.trackFiles.size(), (int) maxTracks);
    if (numT == 0) return "This take has no recorded tracks.";
    std::array<juce::StringArray, spasix::numGroups> members;
    // every track: into the group of its kind, with its share of the room
    for (int i = 0; i < numT; ++i)
    {
        const auto src = i < t.sources.size() ? (SourceType) t.sources[i] : SourceType::Generic;
        auto cs = getTrackSettings (i);
        cs.busGroup = -1;
        cs.roomSend = spasix::organisedRoomSend (src);
        setTrackSettings (i, cs);
        const int g = (int) spasix::groupOf (src);
        members[(size_t) g].add (i < t.trackNames.size() ? t.trackNames[i] : "Track " + juce::String (i + 1));
    }
    juce::StringArray lines;
    int used = 0;
    for (int g = 0; g < spasix::numGroups; ++g)
    {
        if (members[(size_t) g].isEmpty()) { setGroupSettings (g, {}); continue; }
        auto gs = spasix::organisedGroupSettings ((spasix::Group) g);
        if (members[(size_t) g].size() == 1 && g != (int) spasix::Group::Drums) gs.glue *= 0.5f;   // one part: just a touch
        setGroupSettings (g, gs);
        ++used;
        lines.add (juce::String (spasix::groupName ((spasix::Group) g)) + ":  " + members[(size_t) g].joinIntoString (", ")
                   + "   (glue " + juce::String (juce::roundToInt (gs.glue * 100)) + " %)");
    }
    auto room = getRoomSettings();
    room.on = true;
    setRoomSettings (room);
    refreshLiveGroups();
    sendChangeMessage();
    return juce::String (numT) + (numT == 1 ? " track" : " tracks") + " in " + juce::String (used) + (used == 1 ? " group" : " groups") + ":\n"
           + lines.joinIntoString ("\n") + "\n\nOne room for the whole band: ON - every part sounds like it was played in the same space.";
}

// ============================================================== analysers

void AudioEngine::writeAnalyser (const float* pre, const float* postL, const float* postR, int n) noexcept
{
    int p = anaPos.load();
    for (int i = 0; i < n; ++i)
    {
        anaPre[(size_t) p] = pre[i];
        anaPost[(size_t) p] = 0.5f * (postL[i] + postR[i]);
        if (++p >= analyserSize) p = 0;
    }
    anaPos = p;
}

void AudioEngine::copyAnalyser (bool post, std::vector<float>& out, int n) const
{
    n = juce::jlimit (0, analyserSize, n);
    out.resize ((size_t) n);
    const auto& src = post ? anaPost : anaPre;
    int p = anaPos.load() - n;
    if (p < 0) p += analyserSize;
    for (int i = 0; i < n; ++i) { out[(size_t) i] = src[(size_t) p]; if (++p >= analyserSize) p = 0; }
}

float AudioEngine::getModuleMeterDb (int track, int module, int band) const
{
    if (track < 0 || track >= maxTracks) return 0.0f;
    const juce::ScopedLock sl (lock);
    return strips[(size_t) track].getModuleMeterDb (module, band);
}

spasix::Spectrum AudioEngine::trackSpectrum (int takeIndex, int track)
{
    if (takeIndex < 0 || takeIndex >= takes.size()) return {};
    const auto& t = takes.getReference (takeIndex);
    if (track < 0 || track >= t.trackFiles.size()) return {};
    const auto f = t.trackFiles[track];
    const auto key = f.getFullPathName() + "|" + juce::String (f.getLastModificationTime().toMilliseconds());
    {
        const juce::ScopedLock sl (spectrumLock);
        if (auto it = spectrumCache.find (key); it != spectrumCache.end()) return it->second;
    }
    std::unique_ptr<juce::AudioFormatReader> r { formats.createReaderFor (f) };
    if (r == nullptr) return {};
    // up to 3 minutes is plenty to know where a part lives
    const int len = (int) juce::jmin (r->lengthInSamples, (juce::int64) (r->sampleRate * 180.0));
    juce::AudioBuffer<float> b (1, juce::jmax (1, len));
    r->read (&b, 0, len, 0, true, false);
    const auto sp = spasix::averageSpectrum (b.getReadPointer (0), len, r->sampleRate);
    const juce::ScopedLock sl (spectrumLock);
    spectrumCache[key] = sp;
    return sp;
}

spasix::Spectrum AudioEngine::othersSpectrum (int takeIndex, int track)
{
    spasix::Spectrum sum;
    if (takeIndex < 0 || takeIndex >= takes.size()) return sum;
    std::vector<double> power ((size_t) spasix::Spectrum::bands, 0.0);
    const int n = takes.getReference (takeIndex).trackFiles.size();
    for (int i = 0; i < n; ++i)
    {
        if (i == track) continue;
        const auto s = getTrackSettings (i);
        if (s.mute) continue;
        const auto sp = trackSpectrum (takeIndex, i);
        const double g = std::pow (10.0, s.faderDb / 10.0);
        for (int k = 0; k < spasix::Spectrum::bands; ++k) power[(size_t) k] += std::pow (10.0, sp.db[(size_t) k] / 10.0) * g;
    }
    for (int k = 0; k < spasix::Spectrum::bands; ++k) sum.db[(size_t) k] = (float) (10.0 * std::log10 (power[(size_t) k] + 1e-14));
    return sum;
}

// ============================================================== automation

void AudioEngine::applyAutomation (std::array<spasix::ChannelStrip, maxTracks>& st, const AutoLanes& lanes, int numTracks, double timeSec)
{
    for (int t = 0; t < juce::jmin (numTracks, (int) maxTracks); ++t)
    {
        const auto& l = lanes[(size_t) t];
        const float nan = std::numeric_limits<float>::quiet_NaN();
        st[(size_t) t].setAutomation (automationAt (l[(size_t) AutoParam::Volume], timeSec, 0.0f),
                                      l[(size_t) AutoParam::Pan].empty() ? nan : automationAt (l[(size_t) AutoParam::Pan], timeSec, 0.0f),
                                      l[(size_t) AutoParam::Room].empty() ? nan : automationAt (l[(size_t) AutoParam::Room], timeSec, 0.0f));
    }
}

AudioEngine::AutoLanes AudioEngine::loadAutomation (const Take& t) const
{
    AutoLanes lanes;
    const auto v = juce::JSON::parse (t.folder.getChildFile ("automation.json"));
    if (auto* arr = v.getArray())
        for (auto& lane : *arr)
        {
            const int tr = (int) lane.getProperty ("track", -1), p = (int) lane.getProperty ("param", -1);
            if (tr < 0 || tr >= maxTracks || p < 0 || p >= numAutoParams) continue;
            auto& pts = lanes[(size_t) tr][(size_t) p];
            if (auto* ps = lane["points"].getArray())
                for (auto& pt : *ps)
                    if (auto* xy = pt.getArray(); xy != nullptr && xy->size() == 2) pts.push_back ({ (double) (*xy)[0], (float) (double) (*xy)[1] });
            std::sort (pts.begin(), pts.end(), [] (const AutoPoint& a, const AutoPoint& b) { return a.t < b.t; });
        }
    return lanes;
}

void AudioEngine::saveAutomation()
{
    if (selectedTake < 0 || selectedTake >= takes.size()) return;
    juce::Array<juce::var> arr;
    {
        const juce::ScopedLock sl (lock);
        for (int tr = 0; tr < maxTracks; ++tr)
            for (int p = 0; p < numAutoParams; ++p)
            {
                const auto& pts = autoLanes[(size_t) tr][(size_t) p];
                if (pts.empty()) continue;
                auto o = SettingsIO::obj();
                SettingsIO::set (o, "track", tr);
                SettingsIO::set (o, "param", p);
                juce::Array<juce::var> ps;
                for (auto& pt : pts) ps.add (juce::Array<juce::var> { std::round (pt.t * 1000.0) / 1000.0, std::round ((double) pt.v * 1000.0) / 1000.0 });
                SettingsIO::set (o, "points", ps);
                arr.add (o);
            }
    }
    const auto f = takes.getReference (selectedTake).folder.getChildFile ("automation.json");
    if (arr.isEmpty()) f.deleteFile();
    else f.replaceWithText (juce::JSON::toString (juce::var (arr)));
}

std::vector<AutoPoint> AudioEngine::getAutomation (int track, AutoParam p) const
{
    if (track < 0 || track >= maxTracks) return {};
    const juce::ScopedLock sl (lock);
    return autoLanes[(size_t) track][(size_t) p];
}

void AudioEngine::setAutomation (int track, AutoParam p, std::vector<AutoPoint> pts)
{
    if (track < 0 || track >= maxTracks) return;
    std::sort (pts.begin(), pts.end(), [] (const AutoPoint& a, const AutoPoint& b) { return a.t < b.t; });
    {
        const juce::ScopedLock sl (lock);
        autoLanes[(size_t) track][(size_t) p] = std::move (pts);
    }
    // room automation needs the shared room
    if (p == AutoParam::Room && ! getAutomation (track, p).empty() && ! getRoomSettings().on)
    {
        auto r = getRoomSettings(); r.on = true; setRoomSettings (r);
    }
    saveAutomation();
    mixDirty = true;
}

// ============================================================== recording safety: inputs kept while the lock was busy

void AudioEngine::writeMissedInput()
{
    // called from the audio thread with the lock held: the kept inputs go into the take, in order, before this block
    if (state.load() != State::Recording) { missedLen = 0; return; }
    const int numTracks = juce::jmin (maxTracks, (int) session.tracks.size());
    const long long pos = position.load();
    const int skip = (int) juce::jlimit (0LL, (long long) missedLen, recordSkip - (pos - recordStart));
    if (skip < missedLen)
        for (int t = 0; t < numTracks; ++t)
        {
            if (writers[(size_t) t] == nullptr) continue;
            const int idx = activeIndexFor (session.tracks[(size_t) t].inputChannel);
            if (idx < 0 || idx >= missedChannels) continue;
            const float* chans[1] = { missedInput.getReadPointer (idx) + skip };
            if (! writers[(size_t) t]->write (chans, missedLen - skip))
                recLog.push (RecordingLog::Kind::DiskBehind, pos, t, missedLen - skip);
        }
    recordedSamples += missedLen - skip;
    position += missedLen;
    missedLen = 0;
}
