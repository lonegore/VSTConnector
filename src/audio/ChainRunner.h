#pragma once

#include "audio/SignalPath.h"

/** Runs an effect chain on an audio thread: the engine, or the host of one cable-free microphone. */
class ChainRunner
{
public:
    virtual ~ChainRunner() = default;

    /** An audio thread exists that may be using the chain. */
    virtual bool isProcessing() const noexcept = 0;
    VoiceSpeed& voiceSpeed() noexcept { return signalPath.voice; }
    const VoiceSpeed& voiceSpeed() const noexcept { return signalPath.voice; }

    /** Only APO startup can extend a live chain in order. Other edits require the handshake below. */
    virtual bool isStartingChain() const noexcept { return false; }
    bool append (juce::AudioProcessor& processor, int fadeFrames) { return signalPath.append (processor, fadeFrames); }

    /** Message thread. Runs the edit while the audio thread does not touch the chain. False if a
        plugin is stuck in its callback; nothing has changed then. */
    template <typename Edit>
    bool editChain (Edit&& edit)
    {
        const SignalPath::ScopedEdit scope (signalPath, [this] { return awaitsAcknowledgement(); });

        if (! scope.isSafe())
            return false;

        edit (signalPath.chainForEditing());
        return true;
    }

    /** How long the microphone has been quiet: a good moment to pause the plugins briefly. */
    double quietSeconds() const noexcept { return quiet.load (std::memory_order_relaxed); }

protected:
    /** Asked again and again during an edit. A runner whose audio thread sleeps wakes it here. */
    virtual bool awaitsAcknowledgement() noexcept { return isProcessing(); }

    /** Audio thread: the unprocessed input. */
    void trackQuiet (float peak, double seconds) noexcept
    {
        constexpr auto quietLevel = 0.01f; // -40 dBFS
        quiet.store (peak > quietLevel ? 0.0 : quiet.load (std::memory_order_relaxed) + seconds, std::memory_order_relaxed);
    }

    void resetQuiet() noexcept { quiet.store (0.0, std::memory_order_relaxed); }

    SignalPath signalPath;

private:
    std::atomic<double> quiet { 0.0 };
};
