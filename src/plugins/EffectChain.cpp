#include "plugins/EffectChain.h"

namespace
{

bool isFinite (const juce::AudioBuffer<float>& buffer) noexcept
{
    // Multiplying by zero turns infinities and NaNs into NaN, and everything else into zero.
    auto sum = 0.0f;

    for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
    {
        const auto* samples = buffer.getReadPointer (channel);

        for (int frame = 0; frame < buffer.getNumSamples(); ++frame)
            sum += samples[frame] * 0.0f;
    }

    return sum == 0.0f;
}

} // namespace

void EffectChain::prepare (int maxBlockFrames)
{
    blockCapacity = maxBlockFrames;
    wideBuffer.setSize (juce::jmax (2, wideBuffer.getNumChannels()), blockCapacity);
    noMidi.ensureSize (256);
}

void EffectChain::setEffects (std::vector<juce::AudioProcessor*> newEffects)
{
    effects.clear();
    effects.reserve (newEffects.size());
    auto widest = 2;

    for (auto* processor : newEffects)
    {
        const auto channels = juce::jmax (processor->getTotalNumInputChannels(), processor->getTotalNumOutputChannels());
        effects.push_back ({ processor, processor->getMainBusNumInputChannels(), processor->getMainBusNumOutputChannels(),
                             channels });
        widest = juce::jmax (widest, channels);
    }

    wideBuffer.setSize (widest, blockCapacity);
}

void EffectChain::process (juce::AudioBuffer<float>& stereo) noexcept
{
    for (const auto& effect : effects)
    {
        runEffect (effect, stereo);

        if (! isFinite (stereo))
        {
            stereo.clear();
            invalidBlockCount.fetch_add (1, std::memory_order_relaxed);
        }
    }
}

void EffectChain::runEffect (const Effect& effect, juce::AudioBuffer<float>& stereo) noexcept
{
    noMidi.clear();

    if (effect.bufferChannels == 2 && effect.mainInputs == 2 && effect.mainOutputs == 2)
    {
        effect.processor->processBlock (stereo, noMidi);
        return;
    }

    const auto frames = stereo.getNumSamples();
    juce::AudioBuffer<float> view (wideBuffer.getArrayOfWritePointers(), effect.bufferChannels, frames);
    view.clear();

    // A mono plugin takes the left channel. Summing would change the level of a centred voice.
    for (int channel = 0; channel < juce::jmin (2, effect.mainInputs); ++channel)
        view.copyFrom (channel, 0, stereo, channel, 0, frames);

    effect.processor->processBlock (view, noMidi);

    for (int channel = 0; channel < 2; ++channel)
        stereo.copyFrom (channel, 0, view, juce::jmin (channel, effect.mainOutputs - 1), 0, frames);
}
