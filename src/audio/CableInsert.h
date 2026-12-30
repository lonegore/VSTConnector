#pragma once

#include "apo/CaptureBridge.h"
#include "audio/CableFormat.h"
#include "audio/CableService.h"
#include "audio/SarHandle.h"
#include "audio/SarPair.h"

#include <optional>

// One render route, one SAR clock producer, one CaptureHost consumer. Never run a
// plugin on the shared cable clock. Collect a block, then allow one block for the reply.
class CableInsert
{
public:
    explicit CableInsert (std::shared_ptr<cableService::Link> output = {}) : producer (std::move (output)) {}
    std::atomic<std::shared_ptr<cableService::Link>> remote;
    const std::shared_ptr<cableService::Link> producer;
    apo::BlockFormat format() const noexcept
    {
        const auto rate = sampleRate.load();
        return { length.load(), 2, rate };
    }
    const sar::Handle event { CreateEventW (nullptr, FALSE, FALSE, nullptr) };
    apo::Exchange exchange;

    // Only the route's audio thread can grant access. A Windows APO takes priority.
    void enable (bool on) noexcept
    {
        const auto old = version.load();
        if (static_cast<bool> (old & 1) != on)
            version.store (old + 1);
    }

    // SAR clock only. Discard partial inputs and queued replies on a break in either stream.
    void reset() noexcept
    {
        bridge.reset();
        cursor = 0;
    }

    bool begin (unsigned rate, sar::Word source, sar::Word sink, unsigned ms = 0) noexcept
    {
        auto* shared = producer ? producer->data : nullptr;
        const auto current = shared ? shared->version.load() : version.load();
        if (shared && (! shared->host || GetTickCount64() > shared->host.load() + 750))
        {
            reset();
            return false;
        }
        if (! (current & 1))
        {
            reset();
            return false;
        }
        const auto frames = sar::Format { rate }.framesPerBlock (ms);
        if (! frames || frames > apo::Exchange::maxFrames)
            return false;
        if (! bridge || current != seen || source != playback || sink != recording || rate != sampleRate.load() || frames != blockFrames)
        {
            reset();
            seen = current;
            playback = source;
            recording = sink;
            sampleRate.store (rate);
            length = blockFrames = frames;
            if (shared)
            {
                shared->rate = rate;
                shared->frames = frames;
            }
            bridge.emplace (shared ? shared->exchange : exchange, format(), shared ? producer->event.get() : event.get());
            samples.fill (0);
        }
        return true;
    }

    void process (float& left, float& right, apo::CaptureBridge::Packets& packets) noexcept
    {
        std::swap (left, samples[cursor++]);
        std::swap (right, samples[cursor++]);
        if (cursor == 2 * blockFrames)
        {
            APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (samples.data()), blockFrames, BUFFER_VALID, 0 };
            bridge->processTracked (buffer, buffer, packets);
            cursor = 0;
        }
    }

private:
    std::atomic<unsigned> version { 0 };
    unsigned seen = 0;
    sar::Word playback = 0, recording = 0;
    size_t cursor = 0;
    std::atomic<unsigned> sampleRate { sar::rate };
    std::atomic<unsigned> length { sar::Format { sar::rate }.framesPerBlock() };
    unsigned blockFrames = 0;
    std::array<float, apo::Exchange::maxFrames * 2> samples {};
    std::optional<apo::CaptureBridge> bridge;
};
