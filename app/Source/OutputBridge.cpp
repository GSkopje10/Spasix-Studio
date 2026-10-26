#include "OutputBridge.h"

OutputBridge::OutputBridge() = default;

OutputBridge::~OutputBridge() { close(); }

juce::String OutputBridge::open (juce::AudioIODeviceType& type, const juce::String& outputName, double srcRate)
{
    close();
    type.scanForDevices();
    std::unique_ptr<juce::AudioIODevice> d (type.createDevice (outputName, {}));
    if (d == nullptr) return "Could not find " + outputName;

    juce::BigInteger outs;
    outs.setRange (0, 2, true);
    // shared-mode devices only run at their own rate; take whatever the headphones use
    const auto rates = d->getAvailableSampleRates();
    double rate = rates.isEmpty() ? 48000.0 : rates[0];
    for (auto r : rates) if (std::abs (r - srcRate) < 1.0) rate = r;
    const auto err = d->open ({}, outs, rate, d->getDefaultBufferSize());
    if (err.isNotEmpty()) return err;

    sourceRate = srcRate;
    deviceRate = d->getCurrentSampleRate();
    name = outputName;
    fifo.reset();
    primed = false;
    device = std::move (d);
    device->start (this);
    return {};
}

void OutputBridge::close()
{
    if (device != nullptr)
    {
        device->stop();
        device->close();
        device.reset();
    }
    name.clear();
}

double OutputBridge::getLatencyMs() const
{
    if (device == nullptr) return 0;
    const double bufferMs = (device->getCurrentBufferSizeSamples() + device->getOutputLatencyInSamples()) * 1000.0 / deviceRate;
    return bufferMs + fifo.getNumReady() * 1000.0 / sourceRate;
}

void OutputBridge::push (const float* l, const float* r, int n) noexcept
{
    if (device == nullptr) return;
    int s1, n1, s2, n2;
    fifo.prepareToWrite (n, s1, n1, s2, n2);
    if (n1 > 0) { ring.copyFrom (0, s1, l, n1); ring.copyFrom (1, s1, r, n1); }
    if (n2 > 0) { ring.copyFrom (0, s2, l + n1, n2); ring.copyFrom (1, s2, r + n1, n2); }
    fifo.finishedWrite (n1 + n2);   // when the FIFO is full the newest audio is dropped
}

void OutputBridge::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    deviceRate = d->getCurrentSampleRate();
    interpL.reset(); interpR.reset();
    smoothedFill = 0;
}

void OutputBridge::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n,
                                                     const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c) if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);

    // keep ~3 device blocks queued: enough to ride out timing jitter between the two devices
    const int target = juce::jmax (1024, 3 * n);
    const int ready = fifo.getNumReady();
    if (! primed)
    {
        if (ready < target) return;
        primed = true;
        smoothedFill = ready;
    }

    // drift control: speed up slightly when the queue grows, slow down when it shrinks
    smoothedFill = 0.995 * smoothedFill + 0.005 * ready;
    const double correction = juce::jlimit (-0.003, 0.003, (smoothedFill - target) / (double) target * 0.002);
    const double ratio = sourceRate / deviceRate * (1.0 + correction);

    const int needed = (int) std::ceil (n * ratio) + 4;
    if (ready < needed || needed > temp.getNumSamples())
    {
        primed = false;   // underrun: refill before playing again
        return;
    }

    int s1, n1, s2, n2;
    fifo.prepareToRead (needed, s1, n1, s2, n2);
    temp.copyFrom (0, 0, ring, 0, s1, n1); temp.copyFrom (1, 0, ring, 1, s1, n1);
    if (n2 > 0) { temp.copyFrom (0, n1, ring, 0, s2, n2); temp.copyFrom (1, n1, ring, 1, s2, n2); }

    float* l = numOut > 0 ? out[0] : nullptr;
    float* r = numOut > 1 ? out[1] : nullptr;
    int used = 0;
    if (l != nullptr) used = interpL.process (ratio, temp.getReadPointer (0), l, n);
    if (r != nullptr) interpR.process (ratio, temp.getReadPointer (1), r, n);
    else if (l != nullptr)
    {
        // mono output: fold the right channel in
        std::vector<float> tmp ((size_t) n);
        interpR.process (ratio, temp.getReadPointer (1), tmp.data(), n);
        for (int i = 0; i < n; ++i) l[i] = 0.5f * (l[i] + tmp[(size_t) i]);
    }
    fifo.finishedRead (juce::jlimit (0, n1 + n2, used));
}
