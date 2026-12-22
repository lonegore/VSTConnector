#pragma once

#include "audio/ClockBridge.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>

/** Which channels of a device carry the voice. */
enum class ChannelChoice
{
    first,
    second,
    both
};

/** One playback destination: the bridge to its clock, its level, mute and channel mapping.

    Mute and level are applied after the queue, so they also silence what is already in it.
*/
class OutputFeed
{
public:
    struct Format
    {
        double sampleRateHz = 48000.0;
        int channels = 2;
        int periodFrames = 480;
        int maxBlockFrames = 480;
        ChannelChoice channelChoice = ChannelChoice::both;
    };

    void prepare (double writerRateHz, int maxWriterBlockFrames, const Format& format);

    void setMuted (bool shouldBeMuted) noexcept { muted.store (shouldBeMuted, std::memory_order_relaxed); }
    void setLevel (float newLevel) noexcept { level.store (newLevel, std::memory_order_relaxed); }

    void push (const juce::AudioBuffer<float>& stereo, double nowSeconds) noexcept;
    void render (float* interleaved, int frames, double nowSeconds) noexcept;

    /** The highest sample since the last call. */
    float takePeak() noexcept { return peak.exchange (0.0f, std::memory_order_relaxed); }
    ClockBridge::Stats bridgeStats() const noexcept { return bridge.stats(); }
    void resetDropouts() noexcept { bridge.resetDropouts(); }

private:
    void renderBlock (float* interleaved, int frames, double nowSeconds) noexcept;

    ClockBridge bridge;
    Format format;
    juce::AudioBuffer<float> block;
    juce::LinearSmoothedValue<float> gain { 0.0f };
    std::atomic<bool> muted { false };
    std::atomic<float> level { 1.0f };
    std::atomic<float> peak { 0.0f };
};

/** Raises an atomic peak. There is one writer; the reader only resets the value. */
inline void raisePeak (std::atomic<float>& peak, float candidate) noexcept
{
    if (candidate > peak.load (std::memory_order_relaxed))
        peak.store (candidate, std::memory_order_relaxed);
}
