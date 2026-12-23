#pragma once

#include "audio/ChainRunner.h"
#include "audio/MicrophoneMix.h"

#include <juce_events/juce_events.h>

#include <mutex>
#include <thread>

/** The program's end of one cable-free microphone. Windows Audio offers a session for every stream of the
    device; the host finds it, processes its packets and looks for the next one when it ends.

    Its thread runs from start() to stop(), also while no program uses the microphone. All public functions
    belong to the message thread.
*/
class CaptureHost final : public ChainRunner, private juce::AsyncUpdater
{
public:
    /** Every session name of this host begins with the prefix. */
    explicit CaptureHost (juce::String sessionPrefix);
    ~CaptureHost() override;

    /** A new stream: prepare the effects for it. The audio thread does not touch the chain meanwhile. */
    std::function<void (double sampleRateHz, int maxFrames)> onPrepare;
    std::function<void()> onChange;

    void start (const juce::String& endpointId);
    const juce::String& mixToken() const { return guitar.token(); }

    /** False if a plugin hangs in its callback: its thread can then never be joined, so all stays as it is. */
    bool stop();
    bool isProcessing() const noexcept override { return worker.joinable(); }

    /** Incomplete capture chains stay silent. Playback passes through during initial loading. */
    void setHeld (bool shouldBeHeld) noexcept { held = shouldBeHeld; }
    bool isHeld() const noexcept { return held; }

    /** Silences the answers after the effects. The stream stays silent if this program ends while muted. */
    void setMuted (bool shouldBeMuted) noexcept;
    void setEffectsStopped (bool stopped) noexcept { effectsStopped = stopped; }

    enum class Link
    {
        off,
        waiting,   // no program uses the microphone
        connected,
        stuck      // a plugin does not return
    };

    Link link() const noexcept;

    /** Packets of the current stream that this host did not answer in time. */
    int lostPackets() const noexcept { return lost.load (std::memory_order_relaxed); }
    void resetDropouts() noexcept { lost.store (0, std::memory_order_relaxed); }
    int processedPackets() const noexcept { return processed.load (std::memory_order_relaxed); }
    int packetFrames() const noexcept { return lastFrames.load(); }
    float loadPercent() const noexcept { return load.load(); }

private:
    struct Connection;
    struct Offer
    {
        std::uint64_t session = 0;
        double sampleRateHz = 0.0;
        int maxFrames = 0;
    };

    bool awaitsAcknowledgement() noexcept override;
    void handleAsyncUpdate() override;
    void run();
    std::unique_ptr<Connection> connect (int slot);
    void answer (Connection& connection) noexcept;

    const juce::String prefix;
    juce::String endpoint;
    juce::AudioBuffer<float> block;
    MicrophoneMix guitar;
    juce::LinearSmoothedValue<float> level { 1.0f }; // audio thread
    std::thread worker;
    struct EventCloser { void operator() (void* event) const noexcept; };
    using Event = std::unique_ptr<void, EventCloser>;
    const Event stopRequested, nudged;

    std::mutex offerLock; // never held while audio is processed
    Offer offer;
    std::atomic<std::uint64_t> prepared { 0 }; // the session that the effects are ready for
    std::atomic<bool> connected { false }, held { false }, muted { false }, effectsStopped { false };
    std::atomic<int> processed { 0 }, lost { 0 };
    std::atomic<int> lastFrames { 0 };
    std::atomic<float> load { 0 };
    bool pluginHangs = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CaptureHost)
};
