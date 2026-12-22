#pragma once

#include "audio/OutputFeed.h"
#include "audio/SignalPath.h"
#include "audio/WasapiStream.h"

/** The microphone, the main output and the buffer the user has chosen. */
struct AudioRoute
{
    juce::String inputId;
    juce::String outputId;
    ChannelChoice inputChannels = ChannelChoice::both;
    ChannelChoice outputChannels = ChannelChoice::both;
    int bufferFrames = 480;
};

/** The buffer sizes on offer: common ones, and the device's own periods.

    The engine cuts or collects the packets of the microphone into plugin blocks, so every size
    works with every device. The device period stays what Windows allows: a buffer below it only
    makes the plugin blocks smaller.
*/
std::vector<int> bufferSizesFor (const EndpointFormat& input);

/** The device period that gives a buffer size the least delay. 0 if the format is unknown. */
int capturePeriodFor (const EndpointFormat& input, int bufferFrames);

/** The most audio that can be on its way at once when packets of one size become blocks of
    another. With a multiple this is just the larger one. */
int largestBurst (int packetFrames, int blockFrames);

/** The playback period for a buffer size. The output does not have to follow the microphone:
    a shorter period shortens the queue in front of the device without loading the plugins. */
int playbackPeriodFor (const EndpointFormat& output, int bufferFrames);

/** Microphone -> effects -> main output, with an optional copy for the headphones.

    The microphone's clock drives the processing. Each output has its own ClockBridge, so the
    headphones can fail, stall or drift without affecting the main output.
    All public functions belong to the message thread.
*/
class AudioEngine
{
public:
    AudioEngine();
    ~AudioEngine();

    /** Opens both devices silently. The plugins must be prepared for blockFrames() and
        sampleRateHz() between open() and start(). */
    juce::Result open (const AudioRoute& route);
    juce::Result start();

    /** Fades out and closes the devices. False if a plugin hangs in its callback: its thread can
        then never be joined, so everything stays as it is. */
    bool stop();
    bool hasHangingPlugin() const noexcept { return pluginHangs; }

    bool isOpen() const noexcept { return opened; }
    bool isRunning() const noexcept { return capture.isRunning() && playback.isRunning(); }

    /** Explains why the running streams ended by themselves. */
    juce::Result failure() const;

    /** Plays the processed signal on a second device. The engine must be running. */
    juce::Result startMonitor (const juce::String& endpointId);
    void stopMonitor();
    bool isMonitorOpen() const noexcept { return monitorOpened; }
    juce::Result monitorFailure() const { return monitor.failure(); }

    void setMuted (bool muted) noexcept;
    void setMonitorLevel (float level) noexcept { monitorFeed.setLevel (level); }

    /** Runs the edit while the audio thread does not touch the chain. */
    template <typename Edit>
    bool editChain (Edit&& edit)
    {
        const SignalPath::ScopedEdit scope (signalPath, [this] { return capture.isRunning(); });

        if (! scope.isSafe())
            return false;

        edit (signalPath.chainForEditing());
        return true;
    }

    double sampleRateHz() const noexcept { return capture.format().sampleRateHz; }
    int blockFrames() const noexcept { return block.getNumSamples(); }
    int burstFrames() const noexcept { return largestBurst (capture.format().periodFrames, blockFrames()); }
    const WasapiStream::Format& inputFormat() const noexcept { return capture.format(); }
    const WasapiStream::Format& outputFormat() const noexcept { return playback.format(); }

    struct Peaks
    {
        float input = 0.0f;
        float output = 0.0f;
    };

    struct Counters
    {
        int dropouts = 0;        // interruptions of the main path
        int monitorDropouts = 0;
        int invalidBlocks = 0;   // blocks silenced because a plugin produced NaN
        double load = 0.0;       // processing time relative to the block length
        double driftPpm = 0.0;
        double pathSeconds = 0.0; // estimate without the plugins' own latency
    };

    Peaks takePeaks() noexcept;
    Counters counters() const noexcept;

    /** How long the microphone has been quiet: a good moment to pause the plugins briefly. */
    double quietSeconds() const noexcept { return quietFrames.load (std::memory_order_relaxed) / sampleRateHz(); }

private:
    struct CaptureClient final : WasapiStream::Client
    {
        explicit CaptureClient (AudioEngine& owner) : engine (owner) {}
        void captured (const float* data, int frames, int channels, bool discontinuity, double now) noexcept override;
        void streamIdle() noexcept override { engine.signalPath.idle(); }
        AudioEngine& engine;
    };

    struct RenderClient final : WasapiStream::Client
    {
        explicit RenderClient (OutputFeed& target) : feed (target) {}
        void render (float* data, int frames, int, double now) noexcept override { feed.render (data, frames, now); }
        OutputFeed& feed;
    };

    void collect (const float* interleaved, int frames, int channels) noexcept;

    /** framesAfter: how many frames of the current packet follow this block. */
    void processBlock (int framesAfter) noexcept;

    SignalPath signalPath;
    OutputFeed mainFeed;
    OutputFeed monitorFeed;

    CaptureClient captureClient { *this };
    RenderClient playbackClient { mainFeed };
    RenderClient monitorClient { monitorFeed };

    WasapiStream capture { EndpointDirection::capture, captureClient };
    WasapiStream playback { EndpointDirection::render, playbackClient };
    WasapiStream monitor { EndpointDirection::render, monitorClient };

    AudioRoute route;
    bool opened = false;
    bool monitorOpened = false;
    bool pluginHangs = false;

    // Audio thread.
    juce::AudioBuffer<float> block;
    int blockFill = 0;
    bool firstPacket = true;

    // The monitor bridge may only be rebuilt while the audio thread is not pushing into it.
    std::atomic<bool> monitorActive { false };
    std::atomic<bool> monitorPushing { false };

    std::atomic<float> inputPeak { 0.0f };
    std::atomic<int> discontinuities { 0 };
    std::atomic<int> quietFrames { 0 };
    std::atomic<double> load { 0.0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioEngine)
};
