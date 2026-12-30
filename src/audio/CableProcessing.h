#pragma once

#include "audio/CablePcm.h"

#include <memory>
#include <numbers>
#include <optional>
#include <vector>

namespace sar
{
// The driver clock never changes. Only the signal between the two filters uses
// the lower rate and PCM depth. Build both coefficient tables on the manager thread.
class CableProcessing
{
    struct Stereo { float left, right; };

    struct Filter
    {
        static constexpr unsigned phases = 128;
        unsigned taps = 0, cursor = 0;
        std::vector<float> weights;
        std::vector<Stereo> history;

        void prepare (double scale, int direction)
        {
            const auto radius = static_cast<unsigned> (std::ceil (16 * scale));
            taps = 2 * radius + 1;
            history.resize (2 * taps);
            weights.resize ((phases + 1) * taps);
            for (unsigned p = 0; p <= phases; ++p)
            {
                auto* row = weights.data() + p * taps;
                const double centre = radius + direction * (static_cast<double> (p) / phases);
                double sum = 0;
                for (unsigned i = 0; i < taps; ++i)
                {
                    // Blackman-windowed sinc with a transition band below Nyquist.
                    const double x = std::numbers::pi * (i - centre) / scale;
                    const double w = std::min (std::abs (x) / 16, std::numbers::pi);
                    const double window = 0.42 + 0.5 * std::cos (w) + 0.08 * std::cos (2 * w);
                    row[i] = static_cast<float> (window * (x == 0 ? 0.875 : std::sin (0.875 * x) / x));
                    sum += row[i];
                }
                for (unsigned i = 0; i < taps; ++i)
                    row[i] = static_cast<float> (row[i] / sum);
            }
        }

        void push (Stereo frame) noexcept
        {
            cursor = cursor == 0 ? taps - 1 : cursor - 1;
            history[cursor] = history[cursor + taps] = frame;
        }

        Stereo read (unsigned fraction, unsigned denominator) const noexcept
        {
            const auto phase = (fraction * phases + denominator / 2) / denominator;
            const auto* row = weights.data() + phase * taps;
            const auto* samples = history.data() + cursor;
            Stereo result {};
            for (unsigned i = 0; i < taps; ++i)
            {
                result.left += samples[i].left * row[i];
                result.right += samples[i].right * row[i];
            }
            return result;
        }
    };

    const unsigned deviceRate;
    const Format target;
    Filter down, up;
    unsigned remainder = 0;

    Stereo convert (Stereo frame) const noexcept
    {
        const auto quantise = [this] (float value)
        {
            std::byte pcm[4];
            pack (pcm, target.bytes(), value);
            return unpack (pcm, target.bytes());
        };
        if (target.count == 1)
        {
            const auto mono = quantise ((frame.left + frame.right) * 0.5f);
            return { mono, mono };
        }
        return { quantise (frame.left), quantise (frame.right) };
    }

public:
    CableProcessing (unsigned deviceHz, Format format) : deviceRate (deviceHz), target (format)
    {
        if (target.hz != deviceRate)
        {
            down.prepare (static_cast<double> (deviceRate) / target.hz, 1);
            up.prepare (1, -1);
        }
    }

    static std::unique_ptr<CableProcessing> make (Format device, std::optional<Format> format)
    {
        if (! format || *format == device || ! FormatRange { *format, device }.valid())
            return {};
        return std::make_unique<CableProcessing> (device.hz, *format);
    }

    void reset() noexcept
    {
        remainder = 0;
        for (auto* filter : { &down, &up })
            std::fill (filter->history.begin(), filter->history.end(), Stereo {});
    }

    void process (float& left, float& right) noexcept
    {
        Stereo frame { left, right };
        if (deviceRate == target.hz)
            frame = convert (frame);
        else
        {
            down.push (frame);
            // Exact rational phase across 1 ms blocks, including fractional rates.
            if (remainder < target.hz)
                up.push (convert (down.read (remainder, target.hz)));
            frame = up.read (remainder, deviceRate);
            remainder = (remainder + target.hz) % deviceRate;
        }
        left = frame.left;
        right = frame.right;
    }
};
}
