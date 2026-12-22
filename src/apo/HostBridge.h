#pragma once

#include "apo/CaptureBridge.h"
#include "audio/SignalPath.h"

namespace apo
{

/** Copies the open request into "block", which must have room for Exchange::maxFrames. Returns its length.
    0: there is no request, or one of an impossible length, which then gets no reply. */
inline int takeRequest (Exchange& exchange, juce::AudioBuffer<float>& block) noexcept
{
    if (exchange.state.load (std::memory_order_acquire) != Exchange::State::input)
        return 0;

    const auto frames = exchange.frames.load (std::memory_order_relaxed);
    if (block.getNumChannels() != 2 || frames < 1 || frames > static_cast<std::uint32_t> (block.getNumSamples())
        || frames > Exchange::maxFrames)
    {
        exchange.state.store (Exchange::State::idle, std::memory_order_release);
        return 0;
    }

    for (int channel = 0; channel < 2; ++channel)
        block.copyFrom (channel, 0, exchange.stereo[channel], static_cast<int> (frames));
    return static_cast<int> (frames);
}

/** After takeRequest(), with the same length. */
inline void reply (Exchange& exchange, const juce::AudioBuffer<float>& block, int frames) noexcept
{
    for (int channel = 0; channel < 2; ++channel)
        juce::FloatVectorOperations::copy (exchange.stereo[channel], block.getReadPointer (channel), frames);
    exchange.state.store (Exchange::State::output, std::memory_order_release);
}

/** Called once the worker has ended. Its last reply is not heard, and the client stops waiting for more. */
inline void leave (Exchange& exchange) noexcept
{
    exchange.left.store (1);
    auto finished = Exchange::State::output;
    exchange.state.compare_exchange_strong (finished, Exchange::State::idle);
}

} // namespace apo
