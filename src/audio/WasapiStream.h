#pragma once

#include "audio/EndpointCatalog.h"

#include <atomic>
#include <memory>
#include <thread>

/** One event-driven shared-mode stream with its own real-time thread.

    Why not juce::AudioIODevice: its shared mode neither compensates clock drift between two
    devices nor lets the caller keep the playback queue short, and after a format change it
    reopens and restarts itself. See docs/ARCHITECTURE.md for the measurements.
*/
class WasapiStream
{
public:
    /** Called on the stream thread. Implementations must be real-time safe. */
    struct Client
    {
        virtual ~Client() = default;

        /** discontinuity: Windows lost audio before this packet. */
        virtual void captured (const float* interleaved, int frames, int channels, bool discontinuity,
                               double nowSeconds) noexcept { juce::ignoreUnused (interleaved, frames, channels, discontinuity, nowSeconds); }
        virtual void render (float* interleaved, int frames, int channels, double nowSeconds) noexcept
        {
            juce::ignoreUnused (interleaved, frames, channels, nowSeconds);
        }

        /** The device has not signalled for a while. */
        virtual void streamIdle() noexcept {}
    };

    struct Format
    {
        double sampleRateHz = 0.0;
        int channels = 0;
        int periodFrames = 0;       // what the engine really uses
        int bufferFrames = 0;       // the size of the Windows buffer
        int queuedFrames = 0;       // playback: how much is kept queued in it
        double deviceLatencySeconds = 0.0;
    };

    WasapiStream (EndpointDirection direction, Client& client);
    ~WasapiStream();

    /** Keeps an idle input's APO running while its meter is visible. Destroy the client to close it. */
    static std::unique_ptr<Client> openMeter (const juce::String& endpointId);

    enum class Mode { standard, loopback, communications };
    /** Prepares the device without starting it, so the caller can size its buffers. */
    juce::Result open (const juce::String& endpointId, int periodFrames, Mode mode = Mode::standard);
    juce::Result openProcess (unsigned pid);
    juce::Result start();

    /** Stops the thread and releases the device. */
    void close();

    /** False once the stream has stopped, whether on request or because of an error. */
    bool isRunning() const noexcept { return running.load (std::memory_order_acquire); }

    /** Set when the stream ended by itself; describes why. */
    juce::Result failure() const;

    const Format& format() const noexcept { return streamFormat; }

    /** Wake-ups that came so late that playback has probably been interrupted. */
    int lateWakeups() const noexcept { return lateCount.load (std::memory_order_relaxed); }

    static double nowSeconds() noexcept;

private:
    struct Device;

    void run() noexcept;
    long serviceCapture (double now) noexcept;
    long serviceRender (double now) noexcept;

    const EndpointDirection direction;
    Client& client;
    std::unique_ptr<Device> device;
    Format streamFormat;
    std::thread thread;
    std::atomic<bool> running { false };
    std::atomic<long> failureCode { 0 };
    std::atomic<int> lateCount { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WasapiStream)
};
