// Lists devices and, on request, plays digital silence to one of them through the JUCE audio
// layer and through WasapiStream, to compare the length of the playback queue.
//
//   vstc_audio_bench                      list devices, open nothing
//   vstc_audio_bench <render device id>   ten seconds of silence per layer

#include "audio/WasapiStream.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <iostream>

namespace
{

constexpr auto measureMs = 10000;

/** Notes when each frame count is handed over; the queue is what was delivered minus what was played. */
struct DeliveryLog
{
    std::array<double, 20000> times {};
    std::atomic<int> count { 0 };
    std::atomic<std::int64_t> frames { 0 };

    void add (int newFrames) noexcept
    {
        const auto index = count.load();

        if (index < static_cast<int> (times.size()))
        {
            times[static_cast<size_t> (index)] = WasapiStream::nowSeconds();
            count.store (index + 1);
        }

        frames.fetch_add (newFrames);
    }

    void report (const char* name) const
    {
        const auto total = count.load();
        std::vector<double> gaps;

        for (int i = 20; i < total; ++i)
            gaps.push_back ((times[static_cast<size_t> (i)] - times[static_cast<size_t> (i - 1)]) * 1000.0);

        if (gaps.empty())
            return;

        std::sort (gaps.begin(), gaps.end());
        std::cout << name << ": " << total << " callbacks, median gap " << gaps[gaps.size() / 2] << " ms, 99.9% "
                  << gaps[gaps.size() * 999 / 1000] << " ms, longest " << gaps.back() << " ms\n";
    }
};

struct SilentClient final : WasapiStream::Client
{
    void render (float* data, int frames, int channels, double) noexcept override
    {
        std::fill (data, data + frames * channels, 0.0f);
        log.add (frames);
    }
    DeliveryLog log;
};

struct SilentCallback final : juce::AudioIODeviceCallback
{
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* output, int channels, int frames,
                                           const juce::AudioIODeviceCallbackContext&) override
    {
        for (int channel = 0; channel < channels; ++channel)
            juce::FloatVectorOperations::clear (output[channel], frames);

        log.add (frames);
    }
    void audioDeviceAboutToStart (juce::AudioIODevice*) override {}
    void audioDeviceStopped() override {}
    DeliveryLog log;
};

void listDevices (const EndpointCatalog& catalog)
{
    for (const auto& endpoint : catalog.endpoints())
    {
        EndpointFormat format;
        const auto result = EndpointCatalog::queryFormat (endpoint.id, format);
        std::cout << (endpoint.direction == EndpointDirection::capture ? "in   " : "out  ")
                  << (endpoint.isDefault ? "* " : "  ") << endpoint.name << "\n       " << endpoint.id << "\n       ";

        if (result.failed())
            std::cout << result.getErrorMessage() << "\n";
        else
            std::cout << format.sampleRateHz << " Hz, " << format.channels << " ch, period " << format.defaultPeriodFrames
                      << " (min " << format.minPeriodFrames << ", max " << format.maxPeriodFrames << ", step "
                      << format.fundamentalPeriodFrames << ")\n";
    }
}

/** Returns the size of the Windows buffer. */
int measureOwnLayer (const juce::String& id, int periodFrames)
{
    auto client = std::make_unique<SilentClient>();
    WasapiStream stream (EndpointDirection::render, *client);

    if (const auto result = stream.open (id, periodFrames); result.failed())
    {
        std::cout << result.getErrorMessage() << "\n";
        return 0;
    }

    if (stream.start().wasOk())
        juce::Thread::sleep (measureMs);

    const auto& format = stream.format();
    std::cout << "WasapiStream, period " << format.periodFrames << ": Windows buffer " << format.bufferFrames
              << " frames, queue kept at " << format.queuedFrames << " frames = "
              << 1000.0 * format.queuedFrames / format.sampleRateHz << " ms, late wake-ups " << stream.lateWakeups() << "\n";
    const auto bufferFrames = format.bufferFrames;
    stream.close();
    client->log.report ("  WasapiStream");
    return bufferFrames;
}

void measureJuceLayer (const juce::String& name, bool lowLatency, int periodFrames, int windowsBufferFrames)
{
    const std::unique_ptr<juce::AudioIODeviceType> type (juce::AudioIODeviceType::createAudioIODeviceType_WASAPI (
        lowLatency ? juce::WASAPIDeviceMode::sharedLowLatency : juce::WASAPIDeviceMode::shared));
    type->scanForDevices();
    const std::unique_ptr<juce::AudioIODevice> device (type->createDevice (name, {}));

    if (device == nullptr)
        return;

    juce::BigInteger channels;
    channels.setRange (0, 2, true);
    const auto error = device->open ({}, channels, 0.0, periodFrames);

    if (error.isNotEmpty())
    {
        std::cout << error << "\n";
        return;
    }

    auto callback = std::make_unique<SilentCallback>();
    const auto rate = device->getCurrentSampleRate();
    const auto started = WasapiStream::nowSeconds();
    device->start (callback.get());
    juce::Thread::sleep (measureMs);
    const auto frames = callback->log.frames.load();
    const auto elapsed = WasapiStream::nowSeconds() - started;
    device->stop();

    // JUCE fills the whole Windows buffer with silence before it starts and then keeps it full.
    const auto queued = windowsBufferFrames + static_cast<double> (frames) - elapsed * rate;
    std::cout << type->getTypeName() << ", block " << device->getCurrentBufferSizeSamples() << ": queue kept at about "
              << queued << " frames = " << 1000.0 * queued / rate << " ms\n";
    device->close();
    callback->log.report ("  JUCE");
}

} // namespace

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const EndpointCatalog catalog;

    if (argc < 2)
    {
        listDevices (catalog);
        return 0;
    }

    const auto* endpoint = catalog.find (argv[1], EndpointDirection::render);
    EndpointFormat format;

    if (endpoint == nullptr || EndpointCatalog::queryFormat (endpoint->id, format).failed())
    {
        std::cout << "Unknown playback device.\n";
        return 1;
    }

    const auto bufferFrames = measureOwnLayer (endpoint->id, format.defaultPeriodFrames);
    measureJuceLayer (endpoint->name, true, format.defaultPeriodFrames, bufferFrames);
    measureJuceLayer (endpoint->name, false, format.defaultPeriodFrames, bufferFrames);

    if (format.minPeriodFrames < format.defaultPeriodFrames)
        measureOwnLayer (endpoint->id, format.minPeriodFrames);

    return 0;
}
