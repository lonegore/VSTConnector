#pragma once

#include "audio/ChainRunner.h"
#include "audio/MicrophoneMix.h"

#include <juce_events/juce_events.h>

#include <mutex>
#include <thread>

class CableInsert;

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
    static bool hasOutputSession (const juce::String& endpointId);
    std::shared_ptr<CableInsert> cableInsert() const { return insert; }
    bool usingCable() const noexcept { return fromCable.load(); }
    const juce::String& mixToken() const { return guitar.token(); }

    /** False if a plugin hangs in its callback: its thread can then never be joined, so all stays as it is. */
    bool stop();
    bool isProcessing() const noexcept override { return worker.joinable(); }
    auto workerHandle() noexcept { return worker.joinable() ? worker.native_handle() : nullptr; }

    /** A new device can play its ready prefix. Later replacements wait for the full chain. */
    void beginStartup() noexcept { loading = Loading::startup; }
    bool isStartingChain() const noexcept override { return loading == Loading::startup; }
    void setHeld (bool shouldBeHeld) noexcept { loading = shouldBeHeld ? Loading::held : Loading::ready; }
    bool isHeld() const noexcept { return loading == Loading::held; }

    /** Silences the answers after the effects. The stream stays silent if this program ends while muted. */
    void setMuted (bool shouldBeMuted) noexcept;
    void setEffectsStopped (bool stopped) noexcept;

    enum class Link
    {
        off,
        waiting,   // no program uses the microphone
        connected,
        stuck      // a plugin does not return
    };

    Link link() const noexcept;
    bool receivingPackets() const noexcept;

    /** Packets of the current stream that this host did not answer in time. */
    int lostPackets() const noexcept { return lost.load (std::memory_order_relaxed); }
    void resetDropouts() noexcept { lost.store (0, std::memory_order_relaxed); }
    int processedPackets() const noexcept { return processed.load (std::memory_order_relaxed); }
    int packetFrames() const noexcept { return lastFrames.load(); }
    float loadPercent() const noexcept { return load.load(); }
    float takePeak() noexcept { return outputPeak.exchange (0.0f, std::memory_order_relaxed); }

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
    std::shared_ptr<CableInsert> insert;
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
    enum class Loading { ready, startup, held };
    std::atomic<Loading> loading { Loading::ready };
    std::atomic<bool> connected { false }, muted { false }, effectsStopped { false }, fromCable { false };
    std::atomic<int> processed { 0 }, lost { 0 };
    std::atomic<int> lastFrames { 0 };
    std::atomic<std::uint64_t> lastPacket { 0 };
    std::atomic<float> load { 0 }, outputPeak { 0 };
    bool pluginHangs = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CaptureHost)
};
