#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

// SAR 0.14.0, driver/docs/behavior.md, sections 6 and 9 and appendix A.
namespace sar
{
using Word = std::uint32_t;
constexpr Word cell = 65536, audioBytes = 16 * cell;
constexpr Word rate = 48000, channels = 2, sampleBytes = 2, periodFrames = rate / 1000;
constexpr Word frameBytes = channels * sampleBytes, periodBytes = periodFrames * frameBytes;
using Period = std::array<std::byte, periodBytes>;

// Use elapsed milliseconds since start, so timer jitter does not accumulate as clock drift.
struct Clock
{
    Word elapsed = 0, skipped = 0;
    struct Timing
    {
        Word longestUs = 0, catchUps = 0, stalls = 0, skipped = 0, maxPending = 0;
        Word beforeWaitUs = 0, waitUs = 0, afterWaitUs = 0;
    };
    Timing idle, probe;
    Word lastUs = 0;
    bool paced = false;
    // At 48 kHz, half of the observed 960-frame ring lasts ten ticks.
    static constexpr Word windowUs = 8250;
    static constexpr Word burst = 4;
    std::array<Word, 10> recent{};
    Word queued = 0;
    size_t cursor = 0;

    // Keep the 32-bit microsecond clock on the same grid across long sessions.
    bool rebase() noexcept
    {
        constexpr Word hour = 3600000000u;
        if (lastUs < hour + 1000000)
            return false;
        elapsed -= hour / 1000;
        lastUs -= hour;
        for (auto& time : recent)
            time = time > hour ? time - hour : 0;
        return true;
    }

    Word plannedTicks(Word interval) const noexcept
    {
        if (queued)
            return 1;
        // Uniform 4 ms batches revisit some positions after 8 ms, below the 8.25 ms refill window.
        if (paced && interval == 4)
            return std::min(interval, static_cast<Word>(recent.size() - cursor));
        return interval;
    }

    Word nextUs(Word interval = 1) const noexcept
    {
        const auto grid = (elapsed + plannedTicks(interval)) * 1000;
        return paced && recent[cursor] ? std::max(grid, recent[cursor] + windowUs) : grid;
    }

    Word due(Word nowUs, bool transferring, Word waitStartUs, Word waitEndUs, Word interval = 1) noexcept
    {
        auto& timing = transferring ? probe : idle;
        if (nowUs - lastUs > timing.longestUs)
        {
            timing.longestUs = nowUs - lastUs;
            timing.beforeWaitUs = waitStartUs - lastUs;
            timing.waitUs = waitEndUs - waitStartUs;
            timing.afterWaitUs = nowUs - waitEndUs;
        }
        lastUs = nowUs;
        const auto now = nowUs / 1000;
        if (now < elapsed || (now == elapsed && !queued))
            return 0;
        const auto newlyDue = now - elapsed;
        const auto pending = newlyDue + queued;
        elapsed = now;
        // Keep at most half a ring of work, still copying at most four periods per wake.
        const auto count = std::min(pending, paced ? static_cast<Word>(recent.size()) : burst);
        timing.maxPending = std::max(timing.maxPending, pending);
        timing.catchUps += newlyDue > plannedTicks(interval);
        timing.stalls += pending > count;
        timing.skipped += pending - count;
        skipped += pending - count;
        if (!paced)
            return count;
        // Keep a minimum interval between corresponding positions in consecutive half rings.
        queued = count;
        while (queued && count - queued < burst && (!recent[cursor] || nowUs - recent[cursor] >= windowUs))
        {
            recent[cursor] = nowUs;
            cursor = (cursor + 1) % recent.size();
            --queued;
        }
        return count - queued;
    }
};

struct Registers
{
    Word generation, position, reserved, offset, size, notifications, activeChannels;
};
static_assert(sizeof(Registers) == 28 && offsetof(Registers, offset) == 12);
static_assert(std::atomic_ref<Word>::is_always_lock_free);

struct Section
{
    std::array<std::byte, audioBytes> audio;
    Registers playback, recording;
};
static_assert(offsetof(Section, playback) == audioBytes && offsetof(Section, recording) == audioBytes + 28);

struct Update
{
    bool advanced = false, notify = false;
    Word generation = 0;

    // Events can be registered before RUN. Only the upper 31 bits identify the stream.
    bool matches(Word registeredGeneration) const noexcept
    {
        return notify && (generation >> 1) == (registeredGeneration >> 1);
    }
};

inline Word load(Word& field) noexcept
{
    return std::atomic_ref(field).load(std::memory_order_acquire);
}

struct Stream
{
    Registers& reg;
    const Word generation = load(reg.generation);
    const Word position = load(reg.position);
    const Word offset = load(reg.offset);
    const Word size = load(reg.size);
    const Word notifications = load(reg.notifications);
    const Word width = load(reg.activeChannels);

    bool valid(Word frames, Word bytes, Word minimum, Word maximum) const noexcept
    {
        const auto stride = width * bytes;
        return (generation & 1) && width >= minimum && width <= maximum && notifications <= 2 &&
               offset % cell == 0 && offset < audioBytes && size <= audioBytes - offset &&
               size >= 2 * frames * stride && size % stride == 0 && position < size &&
               position % stride == 0 && load(reg.generation) == generation;
    }

    Update advance(Word amount = periodBytes) const noexcept
    {
        const auto end = position + amount;
        const auto wrap = end >= size;
        const auto half = position < size / 2 && end >= size / 2;
        auto expected = position;
        // A stop or a new connection during the copy invalidates this period.
        if (load(reg.generation) != generation ||
            !std::atomic_ref(reg.position).compare_exchange_strong(expected, wrap ? end - size : end))
            return {};
        return {true, (wrap && notifications != 0) || (half && notifications == 2), generation};
    }
};

struct Result
{
    Update playback, recording;
};

// Both sides run on the same clock, including when only one client is connected.
template <typename Process, typename Meter = std::nullptr_t>
inline Result transferPeriod(Section& section, bool transfer, std::span<std::byte> block, Word frames,
                             Word bytes, Word minimum, Word maximum, Process&& process, Meter meter = nullptr) noexcept
{
    constexpr bool meterPlayback = !std::is_same_v<Meter, std::nullptr_t>;
    if (!frames || bytes < 1 || bytes > 4 || minimum < 1 || maximum > 8 || minimum > maximum ||
        frames > block.size() / (maximum * bytes))
        return {};
    const auto silence = bytes == 1 ? std::byte{128} : std::byte{};
    std::fill_n(block.data(), frames * maximum * bytes, silence);
    Result result;
    const Stream source{section.playback};
    const Stream sink{section.recording};
    const bool read = source.valid(frames, bytes, minimum, maximum);
    const bool write = sink.valid(frames, bytes, minimum, maximum);
    if (read && write && source.offset < sink.offset + sink.size && sink.offset < source.offset + source.size)
        return {};

    if (read)
    {
        const auto length = frames * source.width * bytes;
        if (transfer && (write || meterPlayback))
        {
            const auto* ring = section.audio.data() + source.offset;
            const auto first = std::min(length, source.size - source.position);
            std::memcpy(block.data(), ring + source.position, first);
            std::memcpy(block.data() + first, ring, length - first);
        }
        result.playback = source.advance(length);
        if (!result.playback.advanced)
            std::fill_n(block.data(), length, silence);
    }
    if (transfer && result.playback.advanced)
    {
        if (write)
            process(source, sink);
        else if constexpr (meterPlayback)
            meter(source);
    }
    if (write && load(sink.reg.generation) == sink.generation)
    {
        auto* ring = section.audio.data() + sink.offset;
        const auto length = frames * sink.width * bytes;
        const auto first = std::min(length, sink.size - sink.position);
        std::memcpy(ring + sink.position, block.data(), first);
        std::memcpy(ring, block.data() + first, length - first);
        result.recording = sink.advance(length);
    }
    return result;
}

inline Result tick(Section& section, bool transfer, Period& block) noexcept
{
    return transferPeriod(section, transfer, block, periodFrames, sampleBytes, channels, channels,
                          [](const Stream&, const Stream&) {});
}

inline Result tick(Section& section, bool transfer) noexcept
{
    Period block;
    return tick(section, transfer, block);
}
} // namespace sar
