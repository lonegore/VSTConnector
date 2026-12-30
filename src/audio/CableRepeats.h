#pragma once

#include <cstddef>
#include <cstring>
#include <vector>

namespace sar
{
// Exact input equality at a ten-millisecond lag. A match is evidence, not proof of a glitch.
class RepeatCounter
{
public:
    RepeatCounter (unsigned hz, unsigned stride) : ring (((hz + 50) / 100) * stride) {}
    size_t storageBytes() const { return ring.size(); }
    void reset() { cursor = filled = matched = 0; varying = false; }

    unsigned observe (const std::byte* input, unsigned frames, unsigned stride, unsigned hz)
    {
        const auto lag = (hz + 50) / 100;
        if (! lag || ! stride || stride > 32 || lag > 1920 || lag * stride > ring.size()) return 0;
        if (stride != width || lag != length)
        {
            reset();
            width = stride;
            length = lag;
        }
        unsigned events = 0;
        for (unsigned i = 0; i < frames; ++i, input += stride)
        {
            auto* prior = ring.data() + cursor * stride;
            if (filled == lag && ! std::memcmp (prior, input, stride))
            {
                if (matched && ! varying)
                    varying = std::memcmp (ring.data() + (cursor ? cursor - 1 : lag - 1) * stride, input, stride) != 0;
                if (matched < lag * 2) ++matched;
            }
            else
            {
                // Discard sustained periodic tones, silence and constant sample values.
                if (matched >= lag && matched < lag * 2 && varying) ++events;
                varying = false;
                matched = 0;
                std::memcpy (prior, input, stride);
                if (filled < lag) ++filled;
            }
            if (++cursor == lag) cursor = 0;
        }
        return events;
    }

private:
    std::vector<std::byte> ring;
    unsigned width = 0, length = 0, cursor = 0, filled = 0, matched = 0;
    bool varying = false;
};
}
