#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

/** The DSP shared by the VST2 and VST3 test effects.

    "Gain" multiplies, "Bias" adds, so two instances do not commute and their
    order in a chain is observable. The reported latency is a real delay.
*/
class TestEffectDsp
{
public:
    enum Parameter
    {
        amount,    // 0..1
        operation, // < 0.5: multiply by 2 * amount, otherwise add amount
        latency,   // 0..1 -> 0..maxLatencySamples
        numParameters
    };

    static constexpr int maxLatencySamples = 4800;

    std::array<float, numParameters> values { 0.5f, 0.0f, 0.0f };

    int latencySamples() const { return static_cast<int> (std::lround (values[latency] * maxLatencySamples)); }

    void reset()
    {
        for (auto& line : delayLines)
            line.assign (maxLatencySamples + 1, 0.0f);

        writePosition = 0;
    }

    void process (float* const* channels, int numChannels, int numFrames)
    {
        const auto length = static_cast<int> (delayLines[0].size());
        const auto delay = latencySamples();

        for (int frame = 0; frame < numFrames; ++frame)
        {
            const auto readPosition = (writePosition + length - delay) % length;

            for (int channel = 0; channel < std::min (numChannels, 2); ++channel)
            {
                auto& line = delayLines[static_cast<size_t> (channel)];
                line[static_cast<size_t> (writePosition)] = channels[channel][frame];
                const auto delayed = line[static_cast<size_t> (readPosition)];
                channels[channel][frame] = values[operation] < 0.5f ? delayed * 2.0f * values[amount]
                                                                    : delayed + values[amount];
            }

            writePosition = (writePosition + 1) % length;
        }
    }

private:
    std::array<std::vector<float>, 2> delayLines { std::vector<float> (maxLatencySamples + 1),
                                                   std::vector<float> (maxLatencySamples + 1) };
    int writePosition = 0;
};
