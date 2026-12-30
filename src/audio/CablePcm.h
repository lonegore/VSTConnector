#pragma once

#include "audio/CableFormat.h"
#include <cmath>
#include <cstring>

namespace sar
{
inline float testSample (unsigned frame, unsigned deviceHz) noexcept
{
    if (deviceHz < 8000 || frame >= deviceHz / 3) return 0;
    const auto edge = std::min (frame, deviceHz / 3 - 1 - frame);
    const auto envelope = std::min (1.0, edge * 50.0 / deviceHz);
    return static_cast<float> (0.015625 * envelope * std::sin (frame * (440.0 * 6.283185307179586 / deviceHz)));
}

// Windows PCM uses unsigned 8-bit and signed little-endian 16/24/32-bit samples.
inline float unpack (const std::byte* data, unsigned bytes) noexcept
{
    if (bytes == 1)
        return (static_cast<int> (*data) - 128) / 128.0f;
    std::int32_t value = 0;
    std::memcpy (reinterpret_cast<std::byte*> (&value) + 4 - bytes, data, bytes);
    return static_cast<float> (value) / 2147483648.0f;
}

inline void pack (std::byte* data, unsigned bytes, float value) noexcept
{
    const auto full = static_cast<double> (1u << (8 * bytes - 1));
    const auto sample = std::isfinite (value) ? std::clamp (value * full, -full, full - 1) : 0.0;
    const auto pcm = static_cast<std::int32_t> (std::lrint (sample)) + (bytes == 1 ? 128 : 0);
    std::memcpy (data, &pcm, bytes);
}
}
