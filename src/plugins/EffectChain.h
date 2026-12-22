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
    void setEffects (std::vector<juce::AudioProcessor*> newEffects);

    /** Audio thread. The buffer holds two channels and at most maxBlockFrames frames. */
    void process (juce::AudioBuffer<float>& stereo) noexcept;

    bool isEmpty() const noexcept { return effects.empty(); }

    /** Blocks silenced because a plugin produced infinities or NaNs. */
    int invalidBlocks() const noexcept { return invalidBlockCount.load (std::memory_order_relaxed); }
    void resetInvalidBlocks() noexcept { invalidBlockCount.store (0, std::memory_order_relaxed); }

private:
    struct Effect
    {
        juce::AudioProcessor* processor;
        int mainInputs;
        int mainOutputs;
        int bufferChannels;
    };

    void runEffect (const Effect& effect, juce::AudioBuffer<float>& stereo) noexcept;

    std::vector<Effect> effects;
    juce::AudioBuffer<float> wideBuffer; // for plugins that need more or fewer than two channels
    juce::MidiBuffer noMidi;
    int blockCapacity = 0;
    std::atomic<int> invalidBlockCount { 0 };
};
