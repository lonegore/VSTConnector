#pragma once

#include "SarPair.h"

#include <cstdlib>
#include <random>
#include <span>
#include <stdexcept>
#include <vector>

namespace sar
{
using Frame = std::array<std::int16_t, channels>;
static_assert(sizeof(Frame) == frameBytes);
constexpr Word continuousSeconds = 45;

// Keep the same WASAPI capacity on both pairs; vary only the amount queued by the writer.
constexpr Word refill(Word capacity, Word padding, Word limit)
{
    const auto target = std::min(capacity, limit);
    return padding < target ? target - padding : 0;
}

// Separate non-repeating stereo patterns prevent old audio from passing the second run.
inline std::vector<Frame> pattern(bool captureFirst, size_t pair = 0, bool continuous = false)
{
    const Word seed = continuous ? 42000u : captureFirst ? 12345u : 67890u;
    std::minstd_rand generator(seed + static_cast<Word>(pair));
    std::vector<Frame> data(continuous ? rate * continuousSeconds : rate);
    for (auto& frame : data)
        for (auto& sample : frame)
            sample = generator() > generator.max() / 2 ? 1024 : -1024;
    if (continuous)
        return data;
    // Each cable goes quiet while the other carries a signal, exposing even attenuated bleed.
    const auto start = pair == 0 ? rate / 5 : 3 * rate / 5;
    std::fill_n(data.begin() + start, rate / 5, Frame{});
    return data;
}

inline void quietWindow(std::span<Frame> data, size_t pair)
{
    if (pair >= maxPairs || data.size() < (pair + 1) * rate + rate / 5)
        throw std::invalid_argument("Invalid SAR isolation window");
    std::fill_n(data.begin() + (pair + 1) * rate, rate / 5, Frame{});
}

struct Match
{
    size_t start = 0, frames = 0;
};

struct Packet
{
    size_t start;
    std::int64_t timeUs;
    bool gap = false;
};

struct CaptureStamp
{
    std::uint64_t position = 0, qpc100ns = 0;
    Word frames = 0;
    bool valid = false;

    const char* stepFrom(const CaptureStamp& previous) const noexcept
    {
        if (!valid || !previous.valid)
            return "unknown";
        if (position < previous.position || position - previous.position < previous.frames)
            return "overlap";
        return position - previous.position == previous.frames ? "continuous" : "gap";
    }
};

// Each measurement tracks the first frame of one submitted block to its capture packet.
inline std::vector<std::int64_t> transit(std::span<const Packet> writes, std::span<const Packet> reads,
                                         Match match)
{
    std::vector<std::int64_t> delays;
    size_t r = 0;
    for (const auto& write : writes)
    {
        if (write.start >= match.frames)
            break;
        const auto frame = match.start + write.start;
        while (r + 1 < reads.size() && reads[r + 1].start <= frame)
            ++r;
        if (reads.empty() || reads[r].start > frame || reads[r].timeUs < write.timeUs)
            return {};
        delays.push_back(reads[r].timeUs - write.timeUs);
    }
    return delays;
}

// Shared-mode volume may attenuate the pattern. Check polarity and reject silence/dither.
inline bool same(Frame a, Frame b)
{
    for (Word c = 0; c < channels; ++c)
        if (a[c] == 0 ? (b[c] < -4 || b[c] > 4) : (a[c] > 0 ? b[c] < 8 : b[c] > -8))
            return false;
    return true;
}

// Two independent cursors generate and check the same stream without retaining packet history.
struct StressSignal
{
    static constexpr Word length = stressSeconds * rate;
    Word position = 0;
    Word quietStart;
    std::minstd_rand generator;

    explicit StressSignal(Word pair)
        : quietStart((pair + 1) * rate)
        , generator(42000u + pair)
    {
    }

    Frame next()
    {
        const auto phase = position++ % (60 * rate);
        Frame frame;
        for (auto& sample : frame)
            sample = generator() > generator.max() / 2 ? 1024 : -1024;
        return phase >= quietStart && phase < quietStart + rate / 5 ? Frame{} : frame;
    }

    void write(void* dest, size_t count)
    {
        auto* bytes = static_cast<std::byte*>(dest);
        for (size_t i = 0; i < count; ++i)
        {
            const auto frame = next();
            std::memcpy(bytes + i * frameBytes, &frame, frameBytes);
        }
    }

    // A null packet represents WASAPI silence. On failure position is the first unmatched frame.
    const char* packetError(const void* data, size_t count, bool gap)
    {
        const auto* bytes = static_cast<const std::byte*>(data);
        for (size_t i = 0; i < count && position < length; ++i)
        {
            Frame frame{};
            if (bytes)
                std::memcpy(&frame, bytes + i * frameBytes, frameBytes);
            if (!position && same({}, frame))
                continue;
            if (gap && !i)
                return "discontinuity";
            const auto expected = next();
            if (!same(expected, frame))
            {
                --position; // The checker is discarded after the first error.
                if (expected == Frame{})
                    return "quiet_window";
                if (same({}, frame))
                    return "unexpected_silence";
                for (Word c = 0; c < channels; ++c)
                    if (frame[c] > -8 && frame[c] < 8)
                        return "low_level";
                return "polarity";
            }
        }
        return nullptr;
    }
};

// Inspect the exact block published by the host, without rereading a live ring.
struct StressMonitor
{
    StressSignal signal;
    Word length;
    const char* error = nullptr;

    explicit StressMonitor(Word pair, Word frames = StressSignal::length)
        : signal(pair)
        , length(frames)
    {
    }

    void observe(const Period& block)
    {
        if (!error && signal.position < length)
            error = signal.packetError(block.data(), std::min(periodFrames, length - signal.position), false);
    }

    bool complete() const { return !error && signal.position == length; }
};

inline Match compare(std::span<const Frame> expected, std::span<const Frame> recorded)
{
    Match best;
    for (size_t i = 0; i + best.frames < recorded.size(); ++i)
    {
        const auto limit = std::min(expected.size(), recorded.size() - i);
        size_t n = 0;
        while (n < limit && same(expected[n], recorded[i + n]))
            ++n;
        if (n > best.frames)
            best = {i, n};
        if (n == expected.size() || n >= 32)
            break; // A unique prefix followed by an error is a broken stream.
    }
    return best;
}

// In the two-process test the left channel carries A+B and the right carries B as a reference.
inline std::vector<Frame> sharedPattern(bool captureFirst, size_t writer, bool sum = false)
{
    auto signal = pattern(captureFirst, writer);
    for (auto& frame : signal)
        frame.at(1 - writer) = sum && writer == 1 ? frame[1] : 0;
    return signal;
}

struct MixLevels
{
    int first = 0, average = 0, maxError = 0, maxFromFirst = 0;
};

inline Match sharedMatch(size_t writer, std::span<const Frame> expected, std::span<const Frame> recorded,
                         std::span<const Packet> packets, MixLevels* levels = nullptr)
{
    std::vector<Frame> isolated(recorded.begin(), recorded.end());
    for (auto& frame : isolated)
    {
        if (levels && writer == 0)
            frame[0] = static_cast<std::int16_t>(std::clamp(frame[0] - frame[1], -32768, 32767));
        frame.at(1 - writer) = 0;
    }
    auto result = compare(expected, isolated);
    // A sign match alone would miss a gain change when the other source joins or goes quiet.
    if (levels && result.frames)
    {
        *levels = {};
        const auto level = [&](size_t i) { return std::abs(int(isolated[result.start + i][writer])); };
        // Both channels carry rounding noise. Estimate the gain over all active frames.
        const auto n = result.frames;
        std::int64_t total = 0, count = 0;
        for (size_t i = 0; i < n; ++i)
            if (expected[i][writer])
            {
                total += level(i);
                ++count;
            }
        levels->first = level(0);
        levels->average = count ? int((total + count / 2) / count) : 0;
        for (size_t i = 0; i < n; ++i)
            if (expected[i][writer])
            {
                const auto error = std::abs(level(i) - levels->average);
                levels->maxError = std::max(levels->maxError, error);
                levels->maxFromFirst = std::max(levels->maxFromFirst, std::abs(level(i) - levels->first));
                if (error > 4)
                    result.frames = std::min(result.frames, i);
            }
    }
    for (const auto& packet : packets)
        if (packet.gap && packet.start >= result.start && packet.start < result.start + result.frames)
            result.frames = packet.start - result.start;
    return result;
}

// Diagnostic only. Look for a fresh stereo signature after a continuous pattern diverges.
struct Recovery
{
    size_t quiet = 0;
    std::ptrdiff_t offset = 0;
    bool found = false;
};

inline Recovery diagnoseTail(std::span<const Frame> expected, std::span<const Frame> tail, size_t matched)
{
    Recovery result;
    if (matched < 32 || matched >= expected.size())
        return result;
    while (result.quiet < tail.size() && same({}, tail[result.quiet]))
        ++result.quiet;
    constexpr size_t window = rate / 10, signature = 64;
    for (size_t n = 0; n <= window && n + signature <= tail.size(); n += periodFrames)
    {
        if (same({}, tail[n]))
            continue; // Silence cannot identify a position in the source.
        const auto center = matched + n;
        const auto begin = center > window ? center - window : 0;
        const auto end = std::min(expected.size(), center + window + signature);
        for (size_t i = begin; i + signature <= end; ++i)
        {
            if (std::equal(expected.data() + i, expected.data() + i + signature, tail.data() + n, same))
                return {result.quiet, std::ptrdiff_t(i) - std::ptrdiff_t(center), true};
        }
    }
    return result;
}

inline Recovery diagnose(std::span<const Frame> expected, std::span<const Frame> recorded, Match match)
{
    return diagnoseTail(expected, recorded.subspan(match.start + match.frames), match.frames);
}

// Keep only generator states. Recreate the reference around a fault once, on the failing packet.
struct StressHistory
{
    static constexpr Word window = rate / 10;
    StressSignal previous, current;

    explicit StressHistory(const StressSignal& signal)
        : previous(signal)
        , current(signal)
    {
    }

    void remember(const StressSignal& signal)
    {
        if (signal.position - current.position >= window)
        {
            previous = current;
            current = signal;
        }
    }

    Recovery diagnosePacket(Word start, Word fault, const void* data, size_t frames) const
    {
        // The first non-silent packet can have an unknown leading silence length.
        if (!start || !data || start < previous.position || fault < start || fault >= StressSignal::length ||
            fault - start >= frames || frames > window)
            return {};
        const auto offset = fault - start;
        std::vector<Frame> tail(frames - offset);
        std::memcpy(tail.data(), static_cast<const std::byte*>(data) + offset * frameBytes,
                    tail.size() * frameBytes);
        auto cursor = previous;
        const auto end = std::min<size_t>(StressSignal::length, fault + window + tail.size());
        std::vector<Frame> reference(end - cursor.position);
        cursor.write(reference.data(), reference.size());
        return diagnoseTail(reference, tail, fault - previous.position);
    }
};
} // namespace sar
