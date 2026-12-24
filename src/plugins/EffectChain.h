#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <vector>

/** Runs a stereo block through a list of prepared plugins, in order.

    The chain does not own the plugins. setEffects() and prepare() may only be called while
    process() cannot run; SignalPath provides that guarantee.
*/
class EffectChain
{
public:
    void prepare (int maxBlockFrames);

    /** The plugins must already be prepared for the current rate and block size. */
    void setEffects (std::vector<juce::AudioProcessor*> newEffects, size_t slots = 0, int fadeFrames = 0);

    /** Message thread, during startup. Only the unpublished tail may change while process() runs. */
    bool append (juce::AudioProcessor& processor, int fadeFrames);

    /** Audio thread. The buffer holds two channels and at most maxBlockFrames frames. */
    void process (juce::AudioBuffer<float>& stereo) noexcept;

    bool isEmpty() const noexcept { return published.load() == 0; }

    /** Blocks silenced because a plugin produced infinities or NaNs. */
    int invalidBlocks() const noexcept { return invalidBlockCount.load (std::memory_order_relaxed); }
    void resetInvalidBlocks() noexcept { invalidBlockCount.store (0, std::memory_order_relaxed); }

private:
    struct Effect
    {
        juce::AudioProcessor* processor = nullptr;
        int mainInputs = 0, mainOutputs = 0;
        juce::AudioBuffer<float> wideBuffer;
        int warmup = 0, fadeFrames = 0, faded = 0;
    };

    void runEffect (Effect& effect, juce::AudioBuffer<float>& stereo) noexcept;

    std::vector<Effect> effects;
    std::atomic<size_t> published { 0 };
    juce::AudioBuffer<float> before; // output of the preceding effects during a startup transition
    juce::MidiBuffer noMidi;
    int blockCapacity = 0;
    std::atomic<int> invalidBlockCount { 0 };
};
