#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <windows.h>
#include <audioenginebaseapo.h>

namespace apo
{

struct BlockFormat
{
    std::uint32_t maxFrames = 0; // the largest packet; Windows may deliver shorter ones
    std::uint32_t channels = 0;
    std::uint32_t sampleRate = 0;

    bool operator== (const BlockFormat&) const = default;
};

/** The memory shared by one session: a header, then room for one packet. The client, inside Windows Audio,
    creates it with the format it was given and never reads the header again. The host works with its own
    copy. No pointers or offsets; both sides check every length against their own limit. */
struct Exchange
{
    static constexpr std::uint32_t currentVersion = 4;
    static constexpr unsigned maxFrames = 1024;
    static constexpr size_t maxIdLength = 128; // with the terminator

    // The client writes the header once. The version comes last and makes it valid.
    std::atomic<std::uint32_t> version { 0 };
    std::uint32_t size = 0;
    std::uint64_t session = 0; // tells one stream from the next
    BlockFormat format;
    wchar_t endpointId[maxIdLength] {};

    std::atomic<std::uint32_t> closed { 0 }; // the client has gone
    std::atomic<std::uint32_t> left { 0 };   // the host has gone on purpose, so waiting for it is pointless
    std::atomic<std::uint32_t> muted { 0 };  // by the user; stays when the host goes, however that happens
    std::atomic<std::uint32_t> lost { 0 };   // packets without a reply in time while a host was there

    enum class State : std::uint32_t { idle, input, output };
    std::atomic<State> state { State::idle };
    std::atomic<std::uint32_t> frames { 0 }; // of the request, set by the client before State::input
    float stereo[2][maxFrames] {};
    static_assert (std::atomic<State>::is_always_lock_free && std::atomic<std::uint32_t>::is_always_lock_free);
};

constexpr bool isSupported (const BlockFormat& format) noexcept
{
    return format.maxFrames > 0 && format.maxFrames <= Exchange::maxFrames
        && (format.channels == 1 || format.channels == 2)
        && format.sampleRate >= 8000 && format.sampleRate <= 192000;
}

/** Client: offers the sound of one endpoint. */
inline bool publish (Exchange& exchange, PCWSTR endpointId, const BlockFormat& format, std::uint64_t session) noexcept
{
    const auto length = std::wcslen (endpointId);
    if (length == 0 || length >= Exchange::maxIdLength || ! isSupported (format))
        return false;

    std::memcpy (exchange.endpointId, endpointId, (length + 1) * sizeof (wchar_t));
    exchange.format = format;
    exchange.session = session;
    exchange.size = sizeof (Exchange);
    exchange.version.store (Exchange::currentVersion, std::memory_order_release);
    return true;
}

/** Host: accepts a block and takes a copy of its format. Only one host at a time may do this. It can also be the
    second host of a running stream, so a request that the first one left open is dropped. */
inline bool attach (Exchange& exchange, PCWSTR endpointId, BlockFormat& format) noexcept
{
    const auto length = std::wcslen (endpointId);
    if (exchange.version.load (std::memory_order_acquire) != Exchange::currentVersion || exchange.size != sizeof (Exchange)
        || exchange.closed.load() != 0 || length >= Exchange::maxIdLength
        || std::memcmp (exchange.endpointId, endpointId, (length + 1) * sizeof (wchar_t)) != 0)
        return false;

    format = exchange.format;
    if (! isSupported (format))
        return false;

    auto stale = Exchange::State::input;
    exchange.state.compare_exchange_strong (stale, Exchange::State::idle);
    exchange.left.store (0);
    return true;
}

/** The capture side of APOProcess. The host owns the packet only during State::input.
    Never wait for it: only the reply to the immediately preceding packet is usable.

    Windows may change the packet length with every call, but the latency of an APO must stay constant.
    So every frame leaves exactly maxFrames after it came in. That is the shortest constant delay that
    always works: a reply arrives one call later, and the next packet can be up to maxFrames long.

    A late reply becomes silence. A microphone must not stay dead because a program was closed, so once the
    host has left, or after a second without any reply, the unprocessed signal fades in with the same delay.
    A new stream waits for that second too: the unprocessed voice must not be heard while the host connects.
    A microphone that the user has muted stays silent until a host says otherwise. */
class CaptureBridge
{
public:
    static constexpr double patienceSeconds = 1.0;

    /** The event wakes the host. It may be null if the caller does that itself. */
    CaptureBridge (Exchange& shared, const BlockFormat& supported, HANDLE requestEvent = nullptr) noexcept
        : exchange (shared), requested (requestEvent), maxFrames (supported.maxFrames), channels (supported.channels),
          patience (static_cast<unsigned> (supported.sampleRate * patienceSeconds)), dryStep (200.0f / static_cast<float> (supported.sampleRate))
    {
    }

    void process (const APO_CONNECTION_PROPERTY& input, APO_CONNECTION_PROPERTY& output) noexcept
    {
        // The connection descriptors and the sample buffers may both alias.
        const auto frames = input.u32ValidFrameCount;
        const auto* source = input.u32BufferFlags == BUFFER_VALID ? reinterpret_cast<const float*> (input.pBuffer) : nullptr;
        auto* destination = reinterpret_cast<float*> (output.pBuffer);
        output.u32ValidFrameCount = 0;
        output.u32BufferFlags = BUFFER_SILENT;

        // An empty or impossible packet takes no time, so it must not move the delay line either.
        if (frames == 0 || frames > maxFrames || destination == nullptr)
            return;

        receive();
        send (source, frames);
        output.u32ValidFrameCount = frames;
        if (play (destination, frames))
            output.u32BufferFlags = BUFFER_VALID;
    }

private:
    /** The previous packet left a gap of its own length in the delay line: its reply or silence goes there. */
    void receive() noexcept
    {
        const auto answered = sent && exchange.state.load (std::memory_order_acquire) == Exchange::State::output;
        auto finite = true;

        for (unsigned i = 0; answered && i < gapFrames; ++i)
            for (unsigned channel = 0; channel < 2; ++channel)
            {
                const auto sample = exchange.stereo[channel][i];
                delay[channel][wrapped (position + i)] = sample;
                finite = finite && std::isfinite (sample);
            }

        if (! answered || ! finite)
            for (unsigned i = 0; i < gapFrames; ++i)
                delay[0][wrapped (position + i)] = delay[1][wrapped (position + i)] = 0.0f;

        const auto hasLeft = exchange.left.load (std::memory_order_relaxed) != 0;
        unanswered = answered ? 0 : hasLeft ? patience : std::min (patience, unanswered + gapFrames);
        if (! answered && ! hasLeft && hostSeen && gapFrames > 0)
            exchange.lost.fetch_add (1, std::memory_order_relaxed);
        hostSeen = (hostSeen || answered) && unanswered < patience;
        addUnprocessed();
        position = wrapped (position + gapFrames);
    }

    void addUnprocessed() noexcept
    {
        const auto isMuted = exchange.muted.load (std::memory_order_relaxed) != 0;
        const auto target = isMuted || unanswered < patience ? 0.0f : 1.0f;

        for (unsigned i = 0; i < gapFrames && (dryLevel > 0.0f || target > 0.0f); ++i)
        {
            dryLevel = std::clamp (dryLevel + (target > 0.0f ? dryStep : -dryStep), 0.0f, 1.0f);
            for (unsigned channel = 0; channel < 2; ++channel)
                delay[channel][wrapped (position + i)] += dryLevel * unprocessed[channel][i];
        }
    }

    /** Without a source the host gets silence, so that the tails of the effects continue. */
    void send (const float* source, unsigned frames) noexcept
    {
        gapFrames = frames;
        for (unsigned i = 0; i < frames; ++i)
        {
            unprocessed[0][i] = source != nullptr ? source[i * channels] : 0.0f;
            unprocessed[1][i] = source != nullptr ? source[i * channels + channels - 1] : 0.0f;
        }

        sent = exchange.state.load (std::memory_order_acquire) != Exchange::State::input;
        if (! sent)
            return; // the host is late, this packet is lost

        for (unsigned channel = 0; channel < 2; ++channel)
            std::memcpy (exchange.stereo[channel], unprocessed[channel], frames * sizeof (float));
        exchange.frames.store (frames, std::memory_order_relaxed);
        exchange.state.store (Exchange::State::input, std::memory_order_release);

        // Does not wait. Measured inside Windows Audio: about 1 us, 4 us at worst.
        if (requested != nullptr)
            SetEvent (requested);
    }

    /** False if the packet is silent. */
    bool play (float* destination, unsigned frames) const noexcept
    {
        auto audible = false;

        for (unsigned i = 0; i < frames; ++i)
            for (unsigned channel = 0; channel < channels; ++channel)
            {
                const auto sample = delay[channel][wrapped (position + i)];
                destination[i * channels + channel] = sample;
                audible = audible || sample != 0.0f;
            }

        return audible;
    }

    unsigned wrapped (unsigned index) const noexcept { return index < maxFrames ? index : index - maxFrames; }

    Exchange& exchange;
    const HANDLE requested;
    const unsigned maxFrames, channels, patience;
    const float dryStep; // 5 ms from silence to full level
    float delay[2][Exchange::maxFrames] {};
    float unprocessed[2][Exchange::maxFrames] {}; // the previous packet
    unsigned position = 0;   // the oldest frame; outside a call the gap starts here
    unsigned gapFrames = 0;  // the length of the previous packet
    unsigned unanswered = 0; // frames since the last reply, at most "patience"
    float dryLevel = 0.0f;
    bool sent = false;       // the previous packet was handed to the host
    bool hostSeen = false;

public:
    // Keep diagnostics out of the Windows APO binary: its bytes determine the registered CLSID.
    struct Packets { std::uint64_t busy = 0, late = 0; };
    void processTracked (const APO_CONNECTION_PROPERTY& input, APO_CONNECTION_PROPERTY& output, Packets& packets) noexcept
    {
        const bool waiting = sent;
        process (input, output);
        if (output.u32ValidFrameCount == 0)
            return;
        if (waiting && unanswered != 0)
            ++packets.late;
        if (! sent)
            ++packets.busy;
    }
};

} // namespace apo
