#include "audio/ClockBridge.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace
{

constexpr auto initialSafetySeconds = 0.002;
constexpr auto safetyStepSeconds = 0.002;
constexpr auto maxSafetySeconds = 0.020;

// A critically damped loop with a time constant of about five seconds. It settles on a drift of
// 300 ppm within the safety margin and is far too slow to be heard as a pitch change.
constexpr auto loopBandwidth = 0.2; // rad/s
constexpr auto errorSmoothingSeconds = 0.5;

double besselI0 (double x)
{
    auto sum = 1.0;
    auto term = 1.0;

    for (int k = 1; k < 32; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }

    return sum;
}

} // namespace

void ClockBridge::prepare (double newWriterRateHz, double readerRateHz, int maxWriterBlockFrames, int maxReaderBlockFrames)
{
    writerRateHz = newWriterRateHz;
    nominalRatio = writerRateHz / readerRateHz;
    maxWriterBlock = maxWriterBlockFrames;
    maxReaderBlock = maxReaderBlockFrames;

    buildKernel (std::min (1.0, 1.0 / nominalRatio));

    safetyFrames = initialSafetySeconds * writerRateHz;
    const auto readerDemand = std::ceil (maxReaderBlock * nominalRatio * (1.0 + maxCorrection));
    targetFill = maxWriterBlock + readerDemand + kernelTaps + safetyFrames;

    const auto worstCase = 3.0 * targetFill + 2.0 * maxSafetySeconds * writerRateHz;
    const auto size = std::bit_ceil (static_cast<std::uint64_t> (worstCase));
    ringMask = size - 1;

    for (auto& channel : ring)
        channel.assign (size, 0.0f);

    written = 0;
    publish ({});
    lastWriterPosition = {};
    readFrame.store (0);
    resetDropouts();
    averageFill.store (targetFill);
    restart();
}

void ClockBridge::resetDropouts() noexcept
{
    underrunCount.store (0, std::memory_order_relaxed);
    overrunCount.store (0, std::memory_order_relaxed);
}

void ClockBridge::discard() noexcept
{
    // Called only by a reader that also owns the writer (the microphone mix).
    readFrame.store (written);
    restart();
}

void ClockBridge::buildKernel (double cutoff)
{
    // A Kaiser-windowed sinc. At a cutoff of 1 and a phase of 0 it is an exact unit impulse,
    // so the bridge is bit-transparent while no correction is needed.
    constexpr auto beta = 9.0;
    constexpr auto centre = kernelTaps / 2 - 1;
    const auto windowScale = 1.0 / besselI0 (beta);

    kernel.resize (static_cast<size_t> ((kernelPhases + 1) * kernelTaps));

    for (int phase = 0; phase <= kernelPhases; ++phase)
    {
        auto* row = kernel.data() + phase * kernelTaps;
        const auto fraction = static_cast<double> (phase) / kernelPhases;
        auto sum = 0.0;

        for (int tap = 0; tap < kernelTaps; ++tap)
        {
            const auto x = tap - centre - fraction;
            const auto angle = std::numbers::pi * x * cutoff;
            const auto sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (angle) / angle;
            const auto position = x / (kernelTaps / 2);
            const auto window = std::abs (position) >= 1.0
                                  ? 0.0
                                  : besselI0 (beta * std::sqrt (1.0 - position * position)) * windowScale;
            const auto value = sinc * window * cutoff;
            row[tap] = static_cast<float> (value);
            sum += value;
        }

        for (int tap = 0; tap < kernelTaps; ++tap)
            row[tap] = static_cast<float> (row[tap] / sum);
    }
}

void ClockBridge::publish (WriterPosition position) noexcept
{
    const auto sequence = positionSequence.load (std::memory_order_relaxed);
    positionSequence.store (sequence + 1, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    publishedFrames.store (position.frames, std::memory_order_relaxed);
    publishedSeconds.store (position.seconds, std::memory_order_relaxed);
    positionSequence.store (sequence + 2, std::memory_order_release);
}

bool ClockBridge::readWriterPosition (WriterPosition& position) const noexcept
{
    for (int attempt = 0; attempt < 4; ++attempt)
    {
        const auto before = positionSequence.load (std::memory_order_acquire);
        const WriterPosition candidate { publishedFrames.load (std::memory_order_relaxed),
                                         publishedSeconds.load (std::memory_order_relaxed) };
        std::atomic_thread_fence (std::memory_order_acquire);

        if ((before & 1) == 0 && before == positionSequence.load (std::memory_order_relaxed))
        {
            position = candidate;
            return true;
        }
    }

    return false;
}

void ClockBridge::push (const float* const* source, int frames, double nowSeconds) noexcept
{
    const auto used = written - readFrame.load (std::memory_order_acquire);

    if (used + static_cast<std::uint64_t> (frames) > ringMask + 1)
    {
        overrunCount.fetch_add (1, std::memory_order_relaxed);
        publish ({ written, nowSeconds }); // keeps the reader's extrapolation honest
        return;
    }

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto* data = ring[static_cast<size_t> (channel)].data();
        const auto start = written & ringMask;
        const auto first = std::min<std::uint64_t> (static_cast<std::uint64_t> (frames), ringMask + 1 - start);
        std::copy_n (source[channel], first, data + start);
        std::copy_n (source[channel] + first, static_cast<std::uint64_t> (frames) - first, data);
    }

    written += static_cast<std::uint64_t> (frames);
    publish ({ written, nowSeconds });
}

double ClockBridge::estimateFill (double nowSeconds) noexcept
{
    readWriterPosition (lastWriterPosition); // on contention the previous value is good enough

    // Blocks arrive in steps. Extrapolating by the time since the last one gives a smooth level,
    // otherwise the slowly sliding phase between both devices would look like drift.
    const auto sinceLastBlock = std::clamp ((nowSeconds - lastWriterPosition.seconds) * writerRateHz, 0.0,
                                            static_cast<double> (maxWriterBlock));
    const auto stored = static_cast<double> (static_cast<std::int64_t> (
        lastWriterPosition.frames - readFrame.load (std::memory_order_relaxed)));
    return stored + sinceLastBlock - readFraction;
}

void ClockBridge::restart() noexcept
{
    primed = false;
    readFraction = 0.0;
    smoothedError = 0.0;
    integral = 0.0;
    correction.store (0.0, std::memory_order_relaxed);
}

std::array<float, ClockBridge::numChannels> ClockBridge::interpolate() const noexcept
{
    const auto position = readFraction * kernelPhases;
    const auto phase = static_cast<int> (position);
    const auto blend = static_cast<float> (position - phase);
    const auto* lower = kernel.data() + phase * kernelTaps;
    const auto* upper = lower + kernelTaps;
    const auto first = readFrame.load (std::memory_order_relaxed);
    std::array<float, numChannels> result {};

    for (int tap = 0; tap < kernelTaps; ++tap)
    {
        const auto weight = lower[tap] + blend * (upper[tap] - lower[tap]);
        const auto index = (first + static_cast<std::uint64_t> (tap)) & ringMask;

        for (size_t channel = 0; channel < numChannels; ++channel)
            result[channel] += weight * ring[channel][index];
    }

    return result;
}

void ClockBridge::pull (float* const* destination, int frames, double nowSeconds) noexcept
{
    auto fill = estimateFill (nowSeconds);
    const auto silence = [&] (int from)
    {
        for (int channel = 0; channel < numChannels; ++channel)
            std::fill (destination[channel] + from, destination[channel] + frames, 0.0f);
    };

    if (! primed)
    {
        if (fill < targetFill)
        {
            silence (0);
            return;
        }

        primed = true;
    }

    // Too much audio means a stall on this side. Skip to the target rather than keep the delay.
    if (fill > 2.0 * targetFill + maxWriterBlock || (smoothedError == 0.0 && fill > targetFill + 1.0))
    {
        const auto excess = static_cast<std::uint64_t> (std::max (0.0, fill - targetFill));

        if (fill > 2.0 * targetFill + maxWriterBlock)
            overrunCount.fetch_add (1, std::memory_order_relaxed);

        readFrame.store (readFrame.load (std::memory_order_relaxed) + excess, std::memory_order_release);
        fill -= static_cast<double> (excess);
        integral = std::clamp (integral, -maxCorrection, maxCorrection);
        smoothedError = 0.0;
    }

    const auto blockSeconds = frames * nominalRatio / writerRateHz;
    const auto smoothing = std::min (1.0, blockSeconds / errorSmoothingSeconds);
    smoothedError += smoothing * (fill - targetFill - smoothedError);

    const auto proportionalGain = loopBandwidth / writerRateHz;
    const auto integralGain = 0.25 * loopBandwidth * loopBandwidth / writerRateHz;
    integral = std::clamp (integral + integralGain * smoothedError * blockSeconds, -maxCorrection, maxCorrection);
    const auto speed = std::clamp (proportionalGain * smoothedError + integral, -maxCorrection, maxCorrection);
    const auto step = nominalRatio * (1.0 + speed);

    correction.store (speed, std::memory_order_relaxed);
    averageFill.store (averageFill.load (std::memory_order_relaxed) * 0.99 + fill * 0.01, std::memory_order_relaxed);

    for (int frame = 0; frame < frames; ++frame)
    {
        const auto position = readFrame.load (std::memory_order_relaxed);

        if (position + kernelTaps > lastWriterPosition.frames)
        {
            // Out of audio. Start again with more headroom, up to a limit.
            silence (frame);
            underrunCount.fetch_add (1, std::memory_order_relaxed);

            if (safetyFrames < maxSafetySeconds * writerRateHz)
            {
                safetyFrames += safetyStepSeconds * writerRateHz;
                targetFill += safetyStepSeconds * writerRateHz;
            }

            restart();
            return;
        }

        const auto value = interpolate();

        for (size_t channel = 0; channel < numChannels; ++channel)
            destination[channel][frame] = value[channel];

        readFraction += step;
        const auto whole = static_cast<std::uint64_t> (readFraction);
        readFraction -= static_cast<double> (whole);
        readFrame.store (position + whole, std::memory_order_release);
    }
}

ClockBridge::Stats ClockBridge::stats() const noexcept
{
    return { underrunCount.load (std::memory_order_relaxed), overrunCount.load (std::memory_order_relaxed),
             correction.load (std::memory_order_relaxed) * 1.0e6,
             averageFill.load (std::memory_order_relaxed) / writerRateHz };
}
