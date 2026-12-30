#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace sar
{
struct Format
{
    unsigned hz = 48000, bits = 16, count = 2;
    constexpr unsigned bytes() const { return bits / 8; }
    constexpr unsigned stride() const { return count * bytes(); }
    static constexpr unsigned autoBufferMs() { return 10; }
    // One block to collect input, one for the host to reply. Each fits 1024 frames.
    constexpr unsigned framesPerBlock (unsigned bufferMs = 0) const
    {
        return hz * (bufferMs ? bufferMs : autoBufferMs()) / 2000;
    }
    // The fractional frame pattern repeats after one second, including at 11025 Hz.
    constexpr unsigned framesAt (unsigned tick) const
    {
        return (tick + 1) * hz / 1000 - tick * hz / 1000;
    }
    bool operator== (const Format&) const = default;
};

struct FormatRange
{
    static constexpr std::array rates { 8000u, 11025u, 12000u, 16000u, 22050u, 24000u, 32000u, 44100u,
                                        48000u, 64000u, 88200u, 96000u, 128000u, 176400u, 192000u };
    static constexpr std::array depths { 8u, 16u, 24u, 32u };
    static constexpr std::array widths { 1u, 2u, 6u, 8u };
    Format low, high;

    bool valid() const
    {
        const auto bounds = [] (const auto& choices, unsigned a, unsigned b)
        {
            return a <= b && std::binary_search (choices.begin(), choices.end(), a)
                          && std::binary_search (choices.begin(), choices.end(), b);
        };
        return low.hz >= rates.front() && low.hz <= high.hz && high.hz <= rates.back()
            && bounds (depths, low.bits, high.bits)
            && bounds (widths, low.count, high.count);
    }
    // SAR accepts exactly one rate and depth for the lifetime of a control handle.
    Format selected() const { return { std::clamp (48000u, low.hz, high.hz), high.bits, high.count }; }
    bool operator== (const FormatRange&) const = default;
};

struct FrameClock
{
    std::uint64_t remainder = 0;
    unsigned next (unsigned hz, int ppm) noexcept
    {
        remainder += static_cast<std::uint64_t> (hz) * static_cast<unsigned> (1000000 + ppm);
        const auto frames = static_cast<unsigned> (remainder / 1000000000);
        remainder %= 1000000000;
        return frames;
    }
};

// IAudioClock positions are in device units, paired timestamps in 100 ns units.
struct ClockReference
{
    uint64_t position = 0, timestamp = 0;
    int ppm = 1000; // No usable measurement. Keep manual correction.
    int measure (uint64_t pos, uint64_t time, uint64_t frequency)
    {
        if (! timestamp || ! frequency || pos <= position || time <= timestamp || time - timestamp > 250000000)
            ppm = 1000;
        else
        {
            if (time - timestamp < 200000000)
                return ppm;
            const auto delta = (static_cast<double> (pos - position) / static_cast<double> (frequency)
                               * 10000000.0 / static_cast<double> (time - timestamp) - 1.0) * 1000000.0;
            const auto next = delta < -500 || delta > 500 ? 1000 : static_cast<int> (delta + (delta < 0 ? -0.5 : 0.5));
            ppm = next == 1000 || ppm == 1000 ? next : (ppm * 3 + next) / 4;
        }
        position = pos;
        timestamp = time;
        return ppm;
    }
};
}
