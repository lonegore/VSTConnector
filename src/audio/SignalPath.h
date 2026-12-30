#pragma once

#include "plugins/EffectChain.h"
#include "audio/VoiceSpeed.h"

#include <atomic>
#include <functional>

/** Processes the microphone block by block and lets the message thread rebuild the chain safely.

    Handshake: the message thread requests an edit, the audio thread fades out, stops touching the
    chain and acknowledges. Until the edit ends the output is silent, so the unprocessed microphone
    can never leak through a half-built chain.
*/
class SignalPath
{
public:
    static constexpr auto fadeSeconds = 0.005;

    /** While no audio thread runs, or within a safe ScopedEdit. The sound fades in afterwards. */
    void prepare (double sampleRateHz, int maxBlockFrames);
    VoiceSpeed voice;

    /** Audio thread: processes two channels in place. */
    void process (juce::AudioBuffer<float>& stereo) noexcept;

    // Per-stream render effect: keep the original packet audible during a rack edit.
    void processProfile (juce::AudioBuffer<float>& stereo) noexcept;

    /** Audio thread: called instead of process() when there is nothing to hear. The sound fades in afterwards. */
    void idle() noexcept;

    /** Message thread. While this object exists the audio thread does not use the chain. */
    class ScopedEdit
    {
    public:
        /** isAudioRunning tells whether an audio thread exists that can acknowledge. */
        ScopedEdit (SignalPath& path, const std::function<bool()>& isAudioRunning);
        ~ScopedEdit();

        /** False if a plugin is stuck in its callback. The chain must then be left alone. */
        bool isSafe() const noexcept { return safe; }

    private:
        SignalPath& path;
        bool safe = false;

        JUCE_DECLARE_NON_COPYABLE (ScopedEdit)
    };

    /** Only while a safe ScopedEdit exists. */
    EffectChain& chainForEditing() noexcept { return chain; }

    /** Message thread. Publish one prepared startup slot without pausing the running prefix. */
    bool append (juce::AudioProcessor& processor, int fadeFrames) { return chain.append (processor, fadeFrames); }

    int invalidBlocks() const noexcept { return chain.invalidBlocks(); }
    void resetInvalidBlocks() noexcept { chain.resetInvalidBlocks(); }

private:
    bool editIsRequested (std::uint32_t request) const noexcept { return (request & 1) != 0; }

    EffectChain chain;
    juce::LinearSmoothedValue<float> fade { 1.0f };

    // Odd: an edit is requested. Even: the chain may run. The audio thread copies the value
    // it has acted on, so a stale acknowledgement can never be mistaken for a new one.
    std::atomic<std::uint32_t> requested { 0 };
    std::atomic<std::uint32_t> acknowledged { 0 };
    int editDepth = 0; // message thread only

    static_assert (std::atomic<std::uint32_t>::is_always_lock_free);
};
