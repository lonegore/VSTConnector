#include "audio/OutputFeed.h"

namespace
{

constexpr auto gainRampSeconds = 0.02;

} // namespace

void OutputFeed::prepare (double writerRateHz, int maxWriterBlockFrames, const Format& newFormat)
{
    format = newFormat;
    bridge.prepare (writerRateHz, format.sampleRateHz, maxWriterBlockFrames, format.periodFrames);
    block.setSize (2, format.maxBlockFrames);
    gain.reset (format.sampleRateHz, gainRampSeconds);
    gain.setCurrentAndTargetValue (0.0f);
    peak.store (0.0f);
}

void OutputFeed::push (const juce::AudioBuffer<float>& stereo, double nowSeconds) noexcept
{
    bridge.push (stereo.getArrayOfReadPointers(), stereo.getNumSamples(), nowSeconds);
}

void OutputFeed::render (float* interleaved, int frames, double nowSeconds) noexcept
{
    while (frames > 0)
    {
        const auto count = juce::jmin (frames, format.maxBlockFrames);
        renderBlock (interleaved, count, nowSeconds);
        interleaved += count * format.channels;
        nowSeconds += count / format.sampleRateHz;
        frames -= count;
    }
}

void OutputFeed::renderBlock (float* interleaved, int frames, double nowSeconds) noexcept
{
    bridge.pull (block.getArrayOfWritePointers(), frames, nowSeconds);
    gain.setTargetValue (muted.load (std::memory_order_relaxed) ? 0.0f : level.load (std::memory_order_relaxed));

    const auto* left = block.getReadPointer (0);
    const auto* right = block.getReadPointer (1);
    auto highest = 0.0f;
    juce::FloatVectorOperations::clear (interleaved, frames * format.channels);

    for (int frame = 0; frame < frames; ++frame)
    {
        const auto currentGain = gain.getNextValue();
        const auto l = left[frame] * currentGain;
        const auto r = right[frame] * currentGain;
        auto* output = interleaved + frame * format.channels;
        highest = juce::jmax (highest, std::abs (l), std::abs (r));

        // Folding to one channel averages, so a centred voice keeps its level.
        if (format.channels == 1 || format.channelChoice == ChannelChoice::first)
            output[0] = 0.5f * (l + r);
        else if (format.channelChoice == ChannelChoice::second)
            output[1] = 0.5f * (l + r);
        else
        {
            output[0] = l;
            output[1] = r;
        }
    }

    raisePeak (peak, highest);
}
