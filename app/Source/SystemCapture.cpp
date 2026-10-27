#include "SystemCapture.h"

#if JUCE_WINDOWS
 #include <windows.h>
 #include <mmdeviceapi.h>
 #include <audioclient.h>
 #include <mmreg.h>
 #if __has_include(<audioclientactivationparams.h>)
  #include <audioclientactivationparams.h>
  #define SPASIX_HAS_PROCESS_LOOPBACK 1
 #else
  #define SPASIX_HAS_PROCESS_LOOPBACK 0
 #endif
 #pragma comment (lib, "ole32.lib")
 #pragma comment (lib, "mmdevapi.lib")
#endif

SystemCapture::SystemCapture() : juce::Thread ("SpasiX system capture") {}
SystemCapture::~SystemCapture() { stop(); }

bool SystemCapture::isSupported()
{
   #if JUCE_WINDOWS
    return true;
   #else
    return false;
   #endif
}

juce::String SystemCapture::start (const juce::File& wav)
{
    stop();
    if (! isSupported()) return "Recording the computer's sound works on Windows.";
    target = wav;
    target.getParentDirectory().createDirectory();
    startWallMs = 0;
    started = false;
    setError ({});
    startedEvent.reset();
    startThread (juce::Thread::Priority::high);
    startedEvent.wait (3000);
    if (! started.load())
    {
        stop();
        const auto e = getLastError();
        return e.isNotEmpty() ? e : juce::String ("Couldn't start recording the computer's sound.");
    }
    return {};
}

void SystemCapture::stop()
{
    if (isThreadRunning())
    {
        signalThreadShouldExit();
        stopThread (4000);
    }
}

#if JUCE_WINDOWS
namespace
{
    template <typename T> struct ComPtr
    {
        T* p = nullptr;
        ~ComPtr() { if (p != nullptr) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

   #if SPASIX_HAS_PROCESS_LOOPBACK
    /** Waits for ActivateAudioInterfaceAsync to finish. */
    class ActivationHandler : public IActivateAudioInterfaceCompletionHandler, public IAgileObject
    {
    public:
        ActivationHandler() { done = CreateEventW (nullptr, TRUE, FALSE, nullptr); }
        ~ActivationHandler() { CloseHandle (done); }

        HRESULT STDMETHODCALLTYPE ActivateCompleted (IActivateAudioInterfaceAsyncOperation* op) override
        {
            HRESULT hrActivate = E_FAIL;
            IUnknown* unk = nullptr;
            result = op->GetActivateResult (&hrActivate, &unk);
            if (SUCCEEDED (result)) result = hrActivate;
            if (SUCCEEDED (result) && unk != nullptr) result = unk->QueryInterface (__uuidof (IAudioClient), (void**) &client);
            if (unk != nullptr) unk->Release();
            SetEvent (done);
            return S_OK;
        }

        ULONG STDMETHODCALLTYPE AddRef() override  { return (ULONG) InterlockedIncrement (&refs); }
        ULONG STDMETHODCALLTYPE Release() override { const auto r = InterlockedDecrement (&refs); if (r == 0) delete this; return (ULONG) r; }
        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** out) override
        {
            if (riid == __uuidof (IUnknown) || riid == __uuidof (IActivateAudioInterfaceCompletionHandler))
                *out = static_cast<IActivateAudioInterfaceCompletionHandler*> (this);
            else if (riid == __uuidof (IAgileObject))
                *out = static_cast<IAgileObject*> (this);
            else { *out = nullptr; return E_NOINTERFACE; }
            AddRef();
            return S_OK;
        }

        HANDLE done;
        HRESULT result = E_FAIL;
        IAudioClient* client = nullptr;

    private:
        LONG refs = 1;
    };

    /** Everything playing on the computer except this app (Windows 10 2004+). */
    IAudioClient* activateExcludingSelf()
    {
        AUDIOCLIENT_ACTIVATION_PARAMS params = {};
        params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
        params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();

        PROPVARIANT prop = {};
        prop.vt = VT_BLOB;
        prop.blob.cbSize = sizeof (params);
        prop.blob.pBlobData = (BYTE*) &params;

        auto* handler = new ActivationHandler();
        IActivateAudioInterfaceAsyncOperation* op = nullptr;
        IAudioClient* client = nullptr;
        if (SUCCEEDED (ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof (IAudioClient), &prop, handler, &op)))
        {
            if (WaitForSingleObject (handler->done, 3000) == WAIT_OBJECT_0 && SUCCEEDED (handler->result))
                client = handler->client;
            else if (handler->client != nullptr)
                handler->client->Release();
        }
        if (op != nullptr) op->Release();
        handler->Release();
        return client;
    }
   #endif

    bool isFloatFormat (const WAVEFORMATEX* f)
    {
        if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
            return reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (f)->SubFormat.Data1 == WAVE_FORMAT_IEEE_FLOAT;   // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
        return false;
    }

    /** One sample of channel c from an interleaved packet, as float. */
    float sampleAt (const BYTE* data, const WAVEFORMATEX* f, UINT32 frame, int c)
    {
        const int ch = juce::jmin (c, (int) f->nChannels - 1);
        const BYTE* p = data + (size_t) frame * f->nBlockAlign + (size_t) ch * (f->wBitsPerSample / 8);
        if (isFloatFormat (f) && f->wBitsPerSample == 32) return *reinterpret_cast<const float*> (p);
        if (f->wBitsPerSample == 16) return (float) *reinterpret_cast<const int16_t*> (p) / 32768.0f;
        if (f->wBitsPerSample == 24) { const int v = (int) ((uint32_t) p[0] << 8 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 24) >> 8; return (float) v / 8388608.0f; }
        if (f->wBitsPerSample == 32) return (float) *reinterpret_cast<const int32_t*> (p) / 2147483648.0f;
        return 0.0f;
    }
}
#endif

void SystemCapture::run()
{
#if JUCE_WINDOWS
    const HRESULT coInit = CoInitializeEx (nullptr, COINIT_MULTITHREADED);

    IAudioClient* client = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;
    WAVEFORMATEX ownFormat = {};
    const WAVEFORMATEX* fmt = nullptr;

   #if SPASIX_HAS_PROCESS_LOOPBACK
    // best: everything except SpasiX, so your monitored voice doesn't end up in the backing track
    if ((client = activateExcludingSelf()) != nullptr)
    {
        ownFormat.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        ownFormat.nChannels = 2;
        ownFormat.nSamplesPerSec = 48000;
        ownFormat.wBitsPerSample = 32;
        ownFormat.nBlockAlign = 8;
        ownFormat.nAvgBytesPerSec = 48000 * 8;
        const HRESULT hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                                               2000000, 0, &ownFormat, nullptr);
        if (SUCCEEDED (hr)) { fmt = &ownFormat; excludesSelf = true; }
        else { client->Release(); client = nullptr; }
    }
   #endif

    // otherwise: everything the default output plays
    if (client == nullptr)
    {
        excludesSelf = false;
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        if (FAILED (CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof (IMMDeviceEnumerator), (void**) &enumerator))
            || FAILED (enumerator->GetDefaultAudioEndpoint (eRender, eConsole, &device))
            || FAILED (device->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) &client)))
        {
            setError ("Windows didn't let SpasiX listen to the computer's sound.");
            startedEvent.signal();
            if (SUCCEEDED (coInit)) CoUninitialize();
            return;
        }
        if (FAILED (client->GetMixFormat (&mixFormat))
            || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, mixFormat, nullptr)))
        {
            setError ("Couldn't open the computer's sound for recording.");
            client->Release();
            if (mixFormat != nullptr) CoTaskMemFree (mixFormat);
            startedEvent.signal();
            if (SUCCEEDED (coInit)) CoUninitialize();
            return;
        }
        fmt = mixFormat;
    }

    IAudioCaptureClient* capture = nullptr;
    std::unique_ptr<juce::AudioFormatWriter> writer;
    const double fs = (double) fmt->nSamplesPerSec;
    rate = fs;
    {
        juce::WavAudioFormat wav;
        target.deleteFile();
        std::unique_ptr<juce::OutputStream> os = target.createOutputStream();
        if (os != nullptr) writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (fs).withNumChannels (2).withBitsPerSample (24));
    }

    if (writer == nullptr || FAILED (client->GetService (__uuidof (IAudioCaptureClient), (void**) &capture)) || FAILED (client->Start()))
    {
        setError ("Couldn't start recording the computer's sound.");
        if (capture != nullptr) capture->Release();
        client->Release();
        if (mixFormat != nullptr) CoTaskMemFree (mixFormat);
        startedEvent.signal();
        if (SUCCEEDED (coInit)) CoUninitialize();
        return;
    }

    started = true;
    startWallMs = juce::Time::getMillisecondCounterHiRes();   // the capture's clock starts now; silence fills any gaps
    startedEvent.signal();

    std::vector<float> l, r;
    long long written = 0;
    double lastPacketMs = juce::Time::getMillisecondCounterHiRes();
    auto writeSilence = [&] (long long frames)
    {
        l.assign ((size_t) frames, 0.0f); r.assign ((size_t) frames, 0.0f);
        const float* ch[2] = { l.data(), r.data() };
        writer->writeFromFloatArrays (ch, 2, (int) frames);
        written += frames;
    };

    while (! threadShouldExit())
    {
        UINT32 packet = 0;
        bool got = false;
        while (SUCCEEDED (capture->GetNextPacketSize (&packet)) && packet > 0)
        {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED (capture->GetBuffer (&data, &frames, &flags, nullptr, nullptr))) break;
            l.resize (frames); r.resize (frames);
            float pk = 0;
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr)
            {
                std::fill (l.begin(), l.end(), 0.0f);
                std::fill (r.begin(), r.end(), 0.0f);
            }
            else
                for (UINT32 i = 0; i < frames; ++i)
                {
                    l[i] = sampleAt (data, fmt, i, 0);
                    r[i] = sampleAt (data, fmt, i, 1);
                    pk = juce::jmax (pk, std::abs (l[i]), std::abs (r[i]));
                }
            capture->ReleaseBuffer (frames);
            const float* ch[2] = { l.data(), r.data() };
            writer->writeFromFloatArrays (ch, 2, (int) frames);
            written += frames;
            level = juce::jmax (pk, level.load() * 0.9f);
            got = true;
        }

        const double now = juce::Time::getMillisecondCounterHiRes();
        if (got) lastPacketMs = now;
        else if (now - lastPacketMs > 120.0)
        {
            // nothing playing: Windows sends no packets, so keep the file in time with silence
            const long long expected = (long long) ((now - startWallMs.load()) * 0.001 * fs);
            if (expected > written + (long long) (0.05 * fs)) writeSilence (expected - written - (long long) (0.02 * fs));
            level = level.load() * 0.8f;
        }
        Sleep (8);
    }

    client->Stop();
    writer.reset();
    capture->Release();
    client->Release();
    if (mixFormat != nullptr) CoTaskMemFree (mixFormat);
    if (SUCCEEDED (coInit)) CoUninitialize();
#else
    setError ("Recording the computer's sound works on Windows.");
    startedEvent.signal();
#endif
}
