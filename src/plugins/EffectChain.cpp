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
    before.setSize (2, blockCapacity);
    for (auto& effect : effects)
        if (const auto channels = effect.wideBuffer.getNumChannels())
            effect.wideBuffer.setSize (channels, blockCapacity);
    noMidi.ensureSize (256);
}

void EffectChain::setEffects (std::vector<juce::AudioProcessor*> newEffects, size_t slots, int fadeFrames)
{
    published.store (0, std::memory_order_relaxed);
    effects.resize (juce::jmax (slots, newEffects.size()));
    for (auto* processor : newEffects)
        append (*processor, fadeFrames);
}

bool EffectChain::append (juce::AudioProcessor& processor, int fadeFrames)
{
    const auto index = published.load (std::memory_order_relaxed);
    if (index >= effects.size())
        return false;

    auto& effect = effects[index];
    effect.processor = &processor;
    effect.mainInputs = processor.getMainBusNumInputChannels();
    effect.mainOutputs = processor.getMainBusNumOutputChannels();
    const auto channels = juce::jmax (processor.getTotalNumInputChannels(), processor.getTotalNumOutputChannels());
    const auto stereo = channels == 2 && effect.mainInputs == 2 && effect.mainOutputs == 2;
    effect.wideBuffer.setSize (stereo ? 0 : channels, stereo ? 0 : blockCapacity);
    effect.warmup = fadeFrames > 0 ? juce::jmax (0, processor.getLatencySamples()) : 0;
    effect.fadeFrames = fadeFrames;
    effect.faded = 0;

    published.store (index + 1, std::memory_order_release);
    return true;
}

void EffectChain::process (juce::AudioBuffer<float>& stereo) noexcept
{
    const auto count = published.load (std::memory_order_acquire);
    for (size_t i = 0; i < count; ++i)
    {
        auto& effect = effects[i];
        const auto joining = effect.faded < effect.fadeFrames;
        if (joining)
            for (int channel = 0; channel < 2; ++channel)
                before.copyFrom (channel, 0, stereo, channel, 0, stereo.getNumSamples());

        runEffect (effect, stereo);

        if (! isFinite (stereo))
        {
            stereo.clear();
            invalidBlockCount.fetch_add (1, std::memory_order_relaxed);
            continue;
        }

        if (joining)
        {
            // Until the new processor's delay line fills, keep hearing the preceding chain.
            const auto warm = juce::jmin (effect.warmup, stereo.getNumSamples());
            const auto fade = juce::jmin (stereo.getNumSamples() - warm, effect.fadeFrames - effect.faded);
            for (int channel = 0; channel < 2; ++channel)
            {
                const auto* previous = before.getReadPointer (channel);
                auto* out = stereo.getWritePointer (channel);
                std::copy_n (previous, warm, out);
                for (int frame = 0; frame < fade; ++frame)
                {
                    const auto mix = static_cast<float> (effect.faded + frame + 1) / effect.fadeFrames;
                    const auto pos = warm + frame;
                    out[pos] = std::lerp (previous[pos], out[pos], mix);
                }
            }
            effect.warmup -= warm;
            effect.faded += fade;
        }
    }
}

void EffectChain::runEffect (Effect& effect, juce::AudioBuffer<float>& stereo) noexcept
{
    noMidi.clear();

    auto& wideBuffer = effect.wideBuffer;
    if (wideBuffer.getNumChannels() == 0)
    {
        effect.processor->processBlock (stereo, noMidi);
        return;
    }

    const auto frames = stereo.getNumSamples();
    juce::AudioBuffer<float> view (wideBuffer.getArrayOfWritePointers(), wideBuffer.getNumChannels(), frames);
    view.clear();

    // A mono plugin takes the left channel. Summing would change the level of a centred voice.
    for (int channel = 0; channel < juce::jmin (2, effect.mainInputs); ++channel)
        view.copyFrom (channel, 0, stereo, channel, 0, frames);

    effect.processor->processBlock (view, noMidi);

    for (int channel = 0; channel < 2; ++channel)
        stereo.copyFrom (channel, 0, view, juce::jmin (channel, effect.mainOutputs - 1), 0, frames);
}
