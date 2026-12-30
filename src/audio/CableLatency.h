#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sar
{
// One sample per chip for correlation, so even 192 kHz inputs need only a short search.
struct LatencyMarker
{
    static constexpr unsigned chips = 127, frequency = 4000;
    std::array<float, chips> signs {};
    explicit LatencyMarker (std::uint32_t seed)
    {
        for (auto& sign : signs)
        {
            seed = seed * 1664525u + 1013904223u;
            sign = seed >> 31 ? 1.0f : -1.0f;
        }
    }

    static unsigned length (unsigned hz) { return (hz * chips + frequency - 1) / frequency; }
    float sample (unsigned frame, unsigned hz) const
    {
        return frame < length (hz) ? signs[frame * frequency / hz] / 64.0f : 0.0f;
    }

    int locate (const std::vector<float>& audio, unsigned hz) const
    {
        if (hz < 8000 || hz > 192000 || audio.size() < length (hz)) return -1;
        std::array<unsigned, chips> offsets;
        for (unsigned i = 0; i < chips; ++i) offsets[i] = (2 * i + 1) * hz / (2 * frequency);
        const auto step = std::max (1u, hz / (4 * frequency));
        float best = 0, runner = 0;
        int position = -1;
        for (unsigned start = 0; start + length (hz) <= audio.size(); start += step)
        {
            float dot = 0, energy = 0;
            for (unsigned i = 0; i < chips; ++i)
            {
                const auto x = audio[start + offsets[i]];
                dot += signs[i] * x;
                energy += x * x;
            }
            if (! std::isfinite (energy) || energy < 1.0e-8f) continue;
            const auto score = std::abs (dot) / std::sqrt (chips * energy);
            if (score < 0.5f) continue;
            const bool distinct = position >= 0 && start - static_cast<unsigned> (position) > hz / 500;
            if (score > best)
            {
                if (distinct) runner = best;
                best = score;
                position = static_cast<int> (start);
            }
            else if (distinct) runner = std::max (runner, score);
        }
        if (best < 0.65f || runner >= best * 0.85f) return -1;

        // A chip-centre match can straddle two packets. Resolve the onset at full rate.
        const auto radius = static_cast<int> ((hz + frequency - 1) / frequency);
        const auto last = position + radius;
        best = 0;
        for (int start = std::max (0, position - radius); start <= last; ++start)
        {
            const auto offset = static_cast<size_t> (start);
            if (offset + length (hz) > audio.size()) break;
            double dot = 0, energy = 0;
            for (unsigned i = 0; i < length (hz); ++i)
            {
                const double x = audio[offset + i];
                dot += signs[i * frequency / hz] * x;
                energy += x * x;
            }
            if (! std::isfinite (energy) || energy < 1.0e-8) continue;
            const auto score = static_cast<float> (std::abs (dot) / std::sqrt (length (hz) * energy));
            if (score > best)
            {
                best = score;
                position = start;
            }
        }
        return best >= 0.6f ? position : -1;
    }
};

struct LatencyTrace
{
    struct Packet { size_t end; double receivedMs; };
    std::vector<float> audio;
    std::vector<Packet> packets;

    // Both timestamps use the caller's monotonic clock. Include the packet delivery wait.
    double measure (unsigned hz, const std::array<LatencyMarker, 3>& markers,
                    const std::array<double, 3>& sentMs) const
    {
        std::array<double, 3> delay {};
        for (size_t i = 0; i < markers.size(); ++i)
        {
            const auto index = markers[i].locate (audio, hz);
            if (index < 0) return -1;
            const auto packet = std::find_if (packets.begin(), packets.end(),
                [index] (Packet p) { return p.end > static_cast<size_t> (index); });
            if (packet == packets.end() || packet->receivedMs <= sentMs[i]) return -1;
            delay[i] = packet->receivedMs - sentMs[i];
        }
        std::sort (delay.begin(), delay.end());
        return delay[2] - delay[0] <= 25.0 ? delay[1] : -1;
    }
};
}
