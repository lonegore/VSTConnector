#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace sar
{
// One outstanding block. The clock never waits for a plugin, including during shutdown.
struct CableBlock
{
    using Audio = std::array<std::array<float, 1024>, 8>;
    enum Phase : unsigned { idle, queued, processing, answered };
    std::atomic<unsigned> phase { idle }, requested { 0 }, ready { 0 }, latency { 0 };
    std::atomic<unsigned> channels { 0 }, blockFrames { 0 };
    std::atomic<std::uint64_t> heartbeat { 0 };
    std::atomic<float> load { 0 }, maximum { 0 };
    std::atomic<bool> bypass { true };
    unsigned token = 0, sequence = 0;
    Audio samples {};
    bool accepts (unsigned session, unsigned width, unsigned frames) const noexcept
    {
        return session && ready == session && requested == session && channels == width && blockFrames == frames;
    }
};

struct BlockSender
{
    CableBlock::Audio input {}, output {}, dry {};
    unsigned cursor = 0, token = 0, sequence = 0;
    bool waiting = false, first = true, dryOutput = false;
    void reset() noexcept { cursor = token = 0; waiting = false; first = true; }

    template <class Packets, class Notify>
    void process (CableBlock& block, unsigned session, unsigned width, unsigned frames, float* samples,
                  bool strict, Packets& packets, Notify notify) noexcept
    {
        if (token != session)
        {
            reset();
            token = session;
        }
        for (unsigned ch = 0; ch < width; ++ch)
        {
            input[ch][cursor] = samples[ch];
            samples[ch] = first || (strict && dryOutput) ? 0 : output[ch][cursor];
        }
        if (++cursor != frames)
            return;
        cursor = 0;
        auto phase = block.phase.load();
        const bool reply = waiting && phase == CableBlock::answered && block.token == session && block.sequence == sequence;
        if (waiting && ! reply)
            ++packets.late;
        for (unsigned ch = 0; ch < width; ++ch)
            for (unsigned frame = 0; frame < frames; ++frame)
            {
                const auto sample = reply ? block.samples[ch][frame] : strict || first ? 0.0f : dry[ch][frame];
                output[ch][frame] = std::isfinite (sample) ? sample : 0;
                dry[ch][frame] = input[ch][frame];
            }
        dryOutput = ! reply;
        first = false;
        waiting = false;
        if (phase == CableBlock::answered || phase == CableBlock::idle)
        {
            for (unsigned ch = 0; ch < width; ++ch)
                std::copy_n (input[ch].data(), frames, block.samples[ch].data());
            block.token = session;
            block.sequence = ++sequence;
            waiting = true;
            block.phase = CableBlock::queued;
            notify();
        }
        else
            ++packets.busy;
    }
};
}
