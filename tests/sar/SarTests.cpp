#include "SarReconnect.h"
#include "SarSignal.h"
#include "audio/CablePcm.h"
#include "audio/CableRepeats.h"
#include "audio/CableLatency.h"
#include "audio/ProfileRecovery.h"
#include "audio/CableProcessing.h"
#include "audio/CableMix.h"
#include "audio/CableBlock.h"

#include <cstdio>
#include <memory>
#include <span>
#include <stdexcept>
#include <string_view>

namespace
{
using namespace sar;

void check(bool pass, const char* message)
{
    if (!pass)
        throw std::runtime_error(message);
}

Registers running(Word offset, Word frames, Word notifications = 2)
{
    return {3, 0, 0, offset, frames * frameBytes, notifications, channels};
}

// The simulated clients address individual stereo frames, independently of the host's block copies.
Frame signal(Word number)
{
    const int value = static_cast<int>(number % 32767) + 1;
    return {static_cast<std::int16_t>(value), static_cast<std::int16_t>(-value)};
}

void send(Section& section, Word start)
{
    const auto& r = section.playback;
    for (Word i = 0; i < periodFrames; ++i)
    {
        const auto value = signal(start + i);
        std::memcpy(section.audio.data() + r.offset + (r.position + i * frameBytes) % r.size, &value,
                    frameBytes);
    }
}

void receive(const Section& section, Word position, Word start, bool silent = false)
{
    const auto& r = section.recording;
    for (Word i = 0; i < periodFrames; ++i)
    {
        Frame value{};
        std::memcpy(&value, section.audio.data() + r.offset + (position + i * frameBytes) % r.size,
                    frameBytes);
        check(value == (silent ? Frame{} : signal(start + i)), "unexpected stereo frame or stale audio");
    }
}

void connections(Section& section)
{
    auto& p = section.playback;
    auto& r = section.recording;
    section.audio.fill(std::byte{0x55});
    p = {};
    r = running(cell, 192);
    check(tick(section, true).recording.advanced && p.position == 0, "capture first");
    receive(section, 0, 0, true);

    p = running(0, 192);
    send(section, 100);
    tick(section, true);
    receive(section, periodBytes, 100);
    p.generation = 2;
    tick(section, true);
    receive(section, 2 * periodBytes, 0, true);
    check(p.position == periodBytes, "paused playback moved");

    r = {};
    p = running(0, 192);
    send(section, 200);
    check(tick(section, true).playback.advanced && r.position == 0, "playback first");
    r = running(cell, 192);
    send(section, 300);
    tick(section, true);
    receive(section, 0, 300);
    send(section, 350);
    const auto muted = tick(section, false);
    check(muted.playback.advanced && muted.recording.advanced, "gate stalled the streams");
    receive(section, periodBytes, 0, true);
    p.generation = r.generation = 2;
    p.position = r.position = 0;
    const auto stopped = tick(section, true);
    check(!stopped.playback.advanced && !stopped.recording.advanced, "stopped pair moved");
    p.generation = r.generation = 5;
    send(section, 400);
    tick(section, true);
    receive(section, 0, 400);
}

void notifications(Section& section)
{
    auto& p = section.playback;
    p = running(0, 192, 1);
    section.recording = running(cell, 192, 2);
    for (int i = 1; i <= 4; ++i)
    {
        const auto result = tick(section, true);
        check(result.playback.notify == (i == 4), "end notification");
        check(result.recording.notify == (i % 2 == 0), "half and end notifications");
        check(result.recording.matches(2) == (i % 2 == 0) && !result.recording.matches(5),
              "event delivered to wrong generation");
    }
    const Stream old{p};
    p.generation = 5;
    check(!old.advance().advanced && p.position == 0, "replaced stream committed");
    const Stream beforeReset{p};
    p.position = periodBytes;
    check(!beforeReset.advance().advanced && p.position == periodBytes, "overwrote a position change");
}

void invalidRegisters(Section& section)
{
    auto& p = section.playback;
    auto& r = section.recording;
    for (auto bad : {Registers{3, 0, 0, 0xffff0000, 384, 2, 2}, Registers{3, 0, 0, cell, 0xfffffffc, 2, 2},
                     Registers{3, 0, 0, 1, 384, 2, 2}, Registers{3, 384, 0, 0, 384, 2, 2},
                     Registers{3, 1, 0, 0, 384, 2, 2}, Registers{3, 0, 0, 0, 385, 2, 2},
                     Registers{3, 0, 0, 0, 0, 2, 2}, Registers{3, 0, 0, 0, 192, 2, 2},
                     Registers{3, 0, 0, 0, 384, 3, 2}, Registers{3, 0, 0, 0, 384, 2, 1}})
    {
        p = bad;
        r = running(2 * cell, 192);
        std::memset(section.audio.data() + r.offset, 0x55, periodBytes);
        const auto result = tick(section, true);
        check(!result.playback.advanced && result.recording.advanced, "bad playback register accepted");
        receive(section, 0, 0, true);
        r = bad;
        p = running(2 * cell, 192);
        check(!tick(section, true).recording.advanced && r.position == bad.position,
              "bad capture register accepted");
    }
    p = r = running(0, 192);
    const auto overlap = tick(section, true);
    check(!overlap.playback.advanced && !overlap.recording.advanced, "overlapping rings accepted");
}

void verifyPattern(Section& section)
{
    static_assert(refill(4800, 0, 1440) == 1440 && refill(4800, 960, 1440) == 480);
    static_assert(refill(4800, 1440, 1440) == 0 && refill(4800, 1920, 1440) == 0);
    static_assert(refill(960, 480, 1440) == 480 && refill(4800, 960, UINT32_MAX) == 3840);
    static_assert(refill(4800, 480, 960) == 480 && refill(4800, 0, 960) == 960);
    const Packet writes[] = {{0, 1000}, {100, 2000}, {480, 3000}, {960, 4000}};
    const Packet reads[] = {{0, 900}, {317, 5100}, {797, 7500}};
    check(transit(writes, reads, {317, 960}) == std::vector<std::int64_t>{4100, 3100, 4500},
          "packet alignment or transit time");
    check(transit(writes, reads, {0, 960}).empty(), "accepted negative transit time");
    for (const bool captureFirst : {true, false})
    {
        const auto expected = pattern(captureFirst);
        std::vector<Frame> recorded(317);
        auto& p = section.playback;
        auto& r = section.recording;
        p = running(0, 192);
        r = running(cell, 288);
        for (size_t i = 0; i < expected.size(); i += periodFrames)
        {
            std::memcpy(section.audio.data() + p.offset + p.position, expected.data() + i, periodBytes);
            const auto position = r.position;
            tick(section, true);
            const auto start = recorded.size();
            recorded.resize(start + periodFrames);
            std::memcpy(recorded.data() + start, section.audio.data() + r.offset + position, periodBytes);
        }
        for (auto& frame : recorded)
        {
            frame[0] /= 2;
            frame[1] /= 4;
        }
        const auto match = compare(expected, recorded);
        check(match.start == 317 && match.frames == rate, "misaligned or attenuated pattern");
        check(compare(pattern(!captureFirst), recorded).frames < rate, "accepted previous run");
        auto bad = recorded;
        for (auto& frame : bad)
            std::swap(frame[0], frame[1]);
        check(compare(expected, bad).frames < rate, "accepted swapped stereo");
        bad = recorded;
        bad[match.start + 2000] = {};
        check(compare(expected, bad).frames == 2000, "missed silent frame");
        bad.erase(bad.begin() + match.start + 2000);
        check(compare(expected, bad).frames < rate, "missed dropped frame");
        std::fill(bad.begin(), bad.end(), Frame{1, -1});
        check(compare(expected, bad).frames == 0, "accepted dither");
    }
    std::puts("PASS: both 48000-frame probes, attenuation, stale data, swaps, silence and drops");
}

void sharedClients()
{
    const auto prefix = L"Local\\VstcSarShared" + std::to_wstring(GetCurrentProcessId());
    std::array<Handle, 4> events;
    size_t index = 0;
    for (const auto order : {L"CaptureFirst", L"PlaybackFirst"})
        for (const auto side : {L"Left", L"Right"})
        {
            auto& event = events[index++];
            event.reset(CreateEventW(nullptr, TRUE, FALSE, (prefix + order + side).c_str()));
            check(event && GetLastError() != ERROR_ALREADY_EXISTS, "shared event creation");
        }
    for (const bool captureFirst : {true, false})
    {
        const SharedReady aReady(prefix, false, captureFirst), bReady(prefix, true, captureFirst);
        check(!aReady.ready() && !bReady.ready(), "shared startup used stale readiness");
        aReady.announce();
        check(!aReady.ready() && bReady.ready(), "shared client saw its own event");
        bReady.announce();
        check(aReady.ready() && bReady.ready(), "shared clients missed peer readiness");
        const auto left = sharedPattern(captureFirst, 0), right = sharedPattern(captureFirst, 1);
        std::vector<Frame> mix(rate + 960);
        for (size_t i = 0; i < rate; ++i)
        {
            check(!left[i][1] && !right[i][0], "shared writer leaked into other channel");
            mix[i + 480][0] = left[i][0] / 2;
            mix[i + 960][1] = right[i][1] / 4;
        }
        const auto a = sharedMatch(0, left, mix, {});
        const auto b = sharedMatch(1, right, mix, {});
        check(a.start == 480 && b.start == 960 && a.frames == rate && b.frames == rate,
              "shared mix alignment");
        const Packet gap[] = {{1440, 0, true}};
        check(sharedMatch(0, left, mix, gap).frames == 960, "shared capture discontinuity");
        mix[1500][1] = 0;
        check(sharedMatch(0, left, mix, {}).frames == rate && sharedMatch(1, right, mix, {}).frames == 540,
              "missed fault on one shared channel");
        const auto stereo = sharedPattern(captureFirst, 1, true);
        for (size_t i = 0; i < rate; ++i)
        {
            check(stereo[i][0] == right[i][1] && stereo[i][1] == right[i][1], "bad reference channel");
            mix[i + 960][0] += stereo[i][0] / 4;
            mix[i + 960][1] = stereo[i][1] / 4;
        }
        MixLevels aLevels, bLevels;
        check(sharedMatch(0, left, mix, {}, &aLevels).frames == rate &&
                  sharedMatch(1, right, mix, {}, &bLevels).frames == rate,
              "failed to recover both sources from the sum");
        mix[480][0] += left[0][0] > 0 ? 3 : -3;
        mix[481][0] += left[1][0] > 0 ? -3 : 3;
        check(sharedMatch(0, left, mix, {}, &aLevels).frames == rate && aLevels.maxFromFirst == 6 &&
                  aLevels.maxError == 3 && aLevels.average == 512,
              "rounding error on first frame biased the entire mix");
        mix[1500][0] -= stereo[540][0] / 4;
        check(sharedMatch(0, left, mix, {}, &aLevels).frames == 1020,
              "missing summand passed polarity check");
    }
}

void isolation(Section& first)
{
    auto other = std::make_unique<Section>();
    Section* sections[]{&first, other.get()};
    for (auto* s : sections)
    {
        s->playback = running(0, 192);
        s->recording = running(cell, 288);
    }
    for (const bool captureFirst : {true, false})
    {
        const auto a = pattern(captureFirst, 0), b = pattern(captureFirst, 1);
        std::vector<Frame> left(rate), right(rate);
        for (size_t i = 0; i < rate; i += periodFrames)
        {
            for (auto* s : sections)
            {
                const auto& p = s->playback;
                const auto& r = s->recording;
                const auto at = r.offset + r.position;
                const auto& src = s == &first ? a : b;
                auto& dest = s == &first ? left : right;
                std::memcpy(s->audio.data() + p.offset + p.position, src.data() + i, periodBytes);
                tick(*s, true);
                std::memcpy(dest.data() + i, s->audio.data() + at, periodBytes);
            }
        }
        check(left == a && right == b && compare(a, right).frames < rate, "wrong cable");
        check(compare(a, left).frames == rate && compare(b, right).frames == rate, "dual signal");
        for (size_t i = 0; i < rate; ++i)
            left[i][1] += right[i][1] / 128;
        check(compare(a, left).frames == rate / 5, "missed low-level bleed into silence");
    }
    std::puts("PASS: two isolated pairs, both patterns and injected crosstalk");
}

void awaitPhase(const Reconnect& change, Reconnect::Phase expected)
{
    const auto deadline = GetTickCount64() + 2000;
    while (change.phase != expected)
    {
        check(GetTickCount64() < deadline, "timed out waiting for reconnect worker");
        Sleep(1);
    }
}

void reconnectActivation()
{
    EndpointReadiness state;
    check(!state.ready(true, 0) && !state.ready(true, 250) && !state.ready(false, 350) &&
              !state.ready(true, 500) && !state.ready(true, 999) && state.ready(true, 1000),
          "accepted transient endpoint activation");
    unsigned attempts = 0, delay = 0;
    const auto pause = [&](const char*, unsigned ms) { delay += ms; };
    const auto attempt = [&]
    {
        if (++attempts < 3)
            throw InvalidatedActivation("recording");
    };
    verifyRestored(attempt, pause);
    check(attempts == 3 && delay == 300, "failed to retry transient activation");

    delay = 0;
    try
    {
        verifyRestored([] { throw InvalidatedActivation("playback"); }, pause);
        check(false, "accepted permanent device loss");
    }
    catch (const InvalidatedActivation&)
    {
        check(delay == 1500, "activation retry limit");
    }
    delay = 0;
    try
    {
        verifyRestored([] { throw std::logic_error("identity changed"); }, pause);
        check(false, "accepted identity change");
    }
    catch (const std::logic_error&)
    {
        check(delay == 0, "retried another error");
    }
}

void reconnectFailure()
{
    TransferGates ordinary{false, true}, interrupted{true, true};
    ordinary.include(changingPair, false);
    interrupted.include(changingPair, true);
    interrupted.include(6, false);
    for (size_t i = 0; i < maxPairs; ++i)
        check(!ordinary.allows(i) && !interrupted.allows(i), "transfer continued after group gate loss");

    const auto prefix = L"Local\\VstcSarFailure" + std::to_wstring(GetCurrentProcessId());
    const ReconnectEvents host(prefix, true), probe(prefix, false);
    auto cable = std::make_unique<int>(1);
    const auto fail = []() -> std::unique_ptr<int> { throw std::runtime_error("create failed"); };
    check(SetEvent(probe.remove.get()), "cannot send remove command");
    {
        Reconnect cancelled;
        auto worker = cancelled.start(host, cable, fail);
        awaitPhase(cancelled, Reconnect::requested);
    }
    check(cable && *cable == 1, "worker closed cable before clock released it");
    Reconnect change;
    auto worker = change.start(host, cable, fail);
    awaitPhase(change, Reconnect::requested);
    check(!change.connected() && SetEvent(probe.restore.get()), "missing detach acknowledgement");
    awaitPhase(change, Reconnect::failed);
    check(!cable, "failed reconnect kept old cable alive");
    try
    {
        change.connected();
    }
    catch (const std::runtime_error& e)
    {
        check(std::string_view(e.what()) == "create failed", "lost driver error");
        return;
    }
    throw std::runtime_error("worker error went unnoticed");
}

void cableFormats()
{
    for (unsigned hz : { 8000u, 44100u, 48000u, 192000u })
    {
        const std::array markers { LatencyMarker (123), LatencyMarker (124), LatencyMarker (125) };
        const std::array sent { 100.0, 400.0, 700.0 };
        LatencyTrace trace;
        trace.audio.resize (hz);
        for (unsigned i = 1; i <= 100; ++i) trace.packets.push_back ({ i * hz / 100, i * 10.0 });
        check (trace.measure (hz, markers, sent) < 0, "silence cannot establish latency");
        for (size_t j = 0; j < markers.size(); ++j)
        {
            const auto start = hz * (135 + j * 300 + (j == 1 ? 10 : 0)) / 1000;
            for (unsigned i = 0; i < LatencyMarker::length (hz); ++i)
            {
                const auto x = markers[j].sample (i, hz);
                check (std::abs (x) <= 0.015625f, "probe too loud");
                trace.audio[start + i] = -0.5f * x + 0.001f;
            }
        }
        check (trace.measure (hz, markers, sent) == 40, "median delivery delay with polarity inversion");
        auto mixed = trace;
        for (unsigned i = 0; i < hz; ++i)
            mixed.audio[i] += 0.005f * static_cast<float> (std::sin (i * 1700.0 / hz));
        check (mixed.measure (hz, markers, sent) == 40, "latency during quiet playback");
        for (unsigned i = 0; i < hz; ++i)
            mixed.audio[i] += 0.2f * static_cast<float> (std::sin (i * 1700.0 / hz));
        check (mixed.measure (hz, markers, sent) < 0, "loud playback masks markers");
        check (trace.measure (hz, markers, { 100, 350, 700 }) < 0, "inconsistent measurements");
        for (unsigned i = 0; i < LatencyMarker::length (hz); ++i)
            trace.audio[hz / 2 + i] = markers[0].sample (i, hz);
        check (trace.measure (hz, markers, sent) < 0, "ambiguous echo");
        std::fill (trace.audio.begin(), trace.audio.end(), 0.0f);
        for (size_t j = 0; j < markers.size(); ++j)
        {
            const auto boundary = trace.packets[12 + 30 * j].end;
            for (unsigned i = 0; i < 4 * (hz / 100); ++i)
            {
                trace.audio[boundary + i] = markers[j].sample (i, hz);
                if (i >= LatencyMarker::length (hz))
                    check (trace.audio[boundary + i] == 0, "marker padding must be silent");
            }
        }
        check (trace.measure (hz, markers, sent) == 40, "marker starts in the next capture packet");
    }
    {
        ProfileRecovery retry;
        std::uint64_t now = 100;
        for (auto delay : { 2000u, 5000u, 30000u })
        {
            retry.failed (-8, now);
            now += delay;
            check (! retry.restart (now - 1, true) && ! retry.restart (now, false), "early restart or stopped host");
            check (retry.restart (now, true) && ! retry.restart (now, true), "one profile retry at deadline");
            retry.healthy (now);
            retry.healthy (now += 3000);
        }
        retry.failed (-7, now);
        check (! retry.restart (now + 600000, true) && retry.recovered == 3, "bounded crash loop");
        retry = {};
        for (int code = -2; code >= -6; --code)
        {
            retry.failed (code, now);
            check (! retry.due, "configuration errors need user action");
        }
        retry.failed (-1, now);
        check (retry.restart (now += 2000, true), "retry launch failure");
        retry.healthy (now);
        retry.healthySince = 0;
        retry.healthy (now += 1000);
        check (retry.recovered == 1, "a late heartbeat is not a second recovery");
        retry.healthy (now += 60000);
        retry.failed (-7, now);
        check (retry.due == now + 2000 && retry.attempts == 0 && retry.recovered == 1, "stable host resets budget");
    }
    {
        RepeatCounter counter (48000, 4);
        check (counter.storageBytes() == 1920, "48 kHz stereo repeat ring");
        std::array<std::byte, 480> wave {};
        for (size_t n = 0; n < wave.size(); ++n) wave[n] = static_cast<std::byte> (n % 187);
        check (! counter.observe (wave.data(), 480, 1, 48000), "first input");
        check (! counter.observe (wave.data(), 97, 1, 48000) && ! counter.observe (wave.data() + 97, 383, 1, 48000),
               "match crosses the block boundary");
        check (counter.observe (wave.data() + 1, 1, 1, 48000) == 1, "one possible repeated input");
        counter.reset();
        for (int i = 0; i < 10; ++i) check (! counter.observe (wave.data(), 480, 1, 48000), "steady tone");
        wave.fill (std::byte {});
        for (int i = 0; i < 5; ++i) check (! counter.observe (wave.data(), 480, 1, 48000), "silence");
        wave[0] = std::byte {1};
        check (! counter.observe (wave.data(), 1, 1, 48000), "silence ended");
    }
    for (auto deviceHz : FormatRange::rates)
    {
        float peak = 0;
        for (unsigned i = 0; i < deviceHz / 3; ++i)
            peak = std::max (peak, std::abs (testSample (i, deviceHz)));
        check (peak > 0.015f && peak <= 0.015625f && testSample (0, deviceHz) == 0
               && testSample (deviceHz / 3 - 1, deviceHz) == 0 && testSample (deviceHz, deviceHz) == 0, "bounded test signal");
    }
    {
        BlockSender sender;
        CableBlock block;
        block.requested = block.ready = 1;
        block.channels = 8;
        block.blockFrames = 1;
        check (block.accepts (1, 8, 1) && ! block.accepts (1, 2, 1) && ! block.accepts (1, 8, 2)
               && ! block.accepts (2, 8, 1), "isolated block format and session must match");
        struct { int busy = 0, late = 0; } packets;
        int requests = 0;
        auto send = [&] (unsigned session, bool strict)
        {
            std::array<float, 8> bus { 1, 2, 3, 4, 5, 6, 7, 8 };
            sender.process (block, session, 8, 1, bus.data(), strict, packets, [&] { ++requests; });
            return bus;
        };
        check (send (1, false)[7] == 0 && requests == 1, "isolated first block");
        block.samples[7][0] = 0.25f;
        block.phase = CableBlock::answered;
        check (send (1, false)[7] == 0 && send (1, false)[7] == 0.25f, "isolated eight-channel reply");
        check (send (1, false)[7] == 8 && send (1, true)[7] == 0 && packets.busy == 3 && packets.late == 1,
               "late isolated reply uses delayed dry input or silence");
        block.phase = CableBlock::answered;
        check (send (2, false)[7] == 0 && send (2, false)[7] == 0, "discard stale session");
    }
    ClockReference reference;
    check(reference.measure(1, 1, 48000) == 1000, "clock needs a measurement window");
    check(reference.measure(480049, 100000001, 48000) == 1000, "no early drift estimate");
    check(reference.measure(960097, 200000001, 48000) == 100, "device runs 100 ppm fast");
    check(reference.measure(1920001, 400000001, 48000) == 50, "clock drift smoothing");
    check(reference.measure(1920001, 600000001, 48000) == 1000, "stalled reference");
    check(reference.measure(2890000, 800000001, 48000) == 1000, "outlier falls back to manual");
    for (unsigned ms : {5u, 10u, 20u, 40u})
        check(Format{}.framesPerBlock(ms) * 2 == 48 * ms, "two-block cable latency");
    auto section = std::make_unique<Section>();
    std::array<std::byte, 193 * 8 * 4> block;
    constexpr Word capture = 3 * cell;
    for (int ppm : {-500, 0, 100, 500})
    {
        FrameClock clock;
        Word frames = 0;
        for (int i = 0; i < 10000; ++i)
            frames += clock.next(192000, ppm);
        check(frames == 1920000u + ppm * 192 / 100, "ppm clock");
    }
    for (Word interval = 1; interval <= 4; ++interval)
    {
        Clock clock;
        clock.paced = true;
        Word ticks = 0;
        for (Word i = 1; i <= 600; ++i)
        {
            const auto batch = interval == 4 && i % 3 == 0 ? 2u : interval;
            ticks += batch;
            const auto time = ticks * 1000;
            check(clock.nextUs(interval) == time && clock.due(time, true, clock.lastUs, time, interval) == batch,
                  "planned clock batch");
        }
        check(!clock.probe.catchUps && !clock.probe.skipped && !clock.queued, "planned batches are not late");
    }
    std::vector<unsigned> rates(FormatRange::rates.begin(), FormatRange::rates.end());
    rates.insert(rates.end(), {8001, 47999, 96001, 191999});
    for (auto hz : rates)
        for (auto bits : FormatRange::depths)
            for (auto width : FormatRange::widths)
            {
                const Format format{hz, bits, width};
                check(format.framesPerBlock() <= 1024, "private exchange block limit");
                check(format.autoBufferMs() == 10u
                      && format.framesPerBlock() == format.framesPerBlock(format.autoBufferMs()), "automatic VST buffer");
                const auto size = 2 * ((hz + 99) / 100) * format.stride();
                const auto start = size - 7 * format.stride();
                section->playback = {3, start, 0, 0, size, 2, width};
                section->recording = {5, start, 0, capture, size, 2, width};
                for (Word i = 0; i < size; ++i)
                    section->audio[i] = static_cast<std::byte>((i * 193 + 17) & 255);
                std::fill_n(section->audio.data() + capture, size + 1, std::byte{0xaa});
                Word total = 0, boundaries = 0;
                for (Word tick = 0; tick < 1000; ++tick)
                {
                    const auto frames = format.framesAt(tick);
                    total += frames;
                    const auto result = transferPeriod(*section, true, block, frames, format.bytes(), width,
                                                       width, [](const Stream&, const Stream&) {});
                    check(result.playback.advanced && result.recording.advanced, "variable PCM stride");
                    boundaries += result.recording.notify;
                }
                const auto end = start + hz * format.stride();
                check(total == hz && boundaries == end / (size / 2) - start / (size / 2) &&
                          section->recording.position == end % size,
                      "exact one-second cable clock");
                check(std::memcmp(section->audio.data(), section->audio.data() + capture, size) == 0 &&
                          section->audio[capture + size] == std::byte{0xaa},
                      "bit-perfect PCM ring and wrap");
                for (const float sample : {-1.0f, -0.5f, 0.0f, 0.25f, 0.75f})
                {
                    pack(block.data(), format.bytes(), sample);
                    check(unpack(block.data(), format.bytes()) == sample, "PCM round trip");
                }
                pack(block.data(), format.bytes(), 1.5f);
                check(unpack(block.data(), format.bytes()) >= 127.0f / 128, "positive PCM clipping");
                section->recording.position = 0;
                transferPeriod(*section, false, block, 8, format.bytes(), width, width,
                               [](const Stream&, const Stream&) {});
                for (Word i = 0; i < 8 * width; ++i)
                    check(unpack(section->audio.data() + capture + i * format.bytes(), format.bytes()) == 0,
                          "muted recording must be silent even for unsigned 8-bit PCM");

                section->recording.generation = 0;
                const auto stoppedAt = section->recording.position;
                for (bool allowed : {false, true})
                {
                    section->playback.position = start;
                    bool metered = false;
                    const auto result = transferPeriod(*section, allowed, block, 8, format.bytes(), 1, width,
                        [](const Stream&, const Stream&) { check(false, "processing without a recording client"); },
                        [&](const Stream& source)
                        {
                            metered = true;
                            check(source.width == width &&
                                  std::memcmp(block.data(), section->audio.data() + start, 7 * format.stride()) == 0 &&
                                  std::memcmp(block.data() + 7 * format.stride(), section->audio.data(), format.stride()) == 0,
                                  "playback meter must read the current block across wrap");
                        });
                    check(metered == allowed && result.playback.advanced && !result.recording.advanced &&
                          section->recording.position == stoppedAt, "playback meter must respect the safety gate");
                }
            }
}

void processingFormats()
{
    CableMix mix;
    check(!mix.active(), "default mix must bypass PCM conversion");
    const auto testMix = [&](Mix settings, float a, float b)
    {
        mix.set(settings, 0);
        float left = 0.75f, right = -0.25f;
        mix.process(left, right);
        check(left == a && right == b, "channel matrix");
    };
    testMix({0, 0, Mix::swap}, -0.25f, 0.75f);
    testMix({0, 0, Mix::mono}, 0.25f, 0.25f);
    testMix({0, -100, Mix::rightOnly}, -0.25f, 0);
    testMix({0, 100, Mix::leftOnly}, 0, 0.75f);
    testMix({0, 0, Mix::stereo, true}, 0, 0);
    mix.set({}, 240);
    for (int i = 1; i <= 240; ++i)
    {
        float left = 1, right = -1;
        mix.process(left, right);
        check(std::abs(left - static_cast<float>(i) / 240) < 0.00001f && left == -right, "smooth unmute");
    }
    check(!mix.active(), "return to bit-exact bypass");
    check(!CableProcessing::make({}, {}) && !CableProcessing::make({}, Format{}), "identical PCM must bypass");
    check(!CableProcessing::make({}, Format{96000, 8, 2}), "reject processing above device rate");
    auto depth = CableProcessing::make({}, Format{48000, 8, 2});
    float l = 0.509f, r = -0.003f;
    depth->process(l, r);
    check(l == 65.0f / 128 && r == 0, "8-bit quantisation without rate conversion");
    auto mono = CableProcessing::make({}, Format{48000, 16, 1});
    l = 0.75f;
    r = -0.25f;
    mono->process(l, r);
    check(l == 0.25f && l == r, "mono mix on both output channels");

    for (auto hz : {44100u, 48000u, 192000u})
    {
        auto effect = CableProcessing::make(Format{hz, 16, 2}, Format{8000, 8, 2});
        double energy = 0, rejected = 0;
        unsigned crossings = 0;
        float previous = 0;
        for (unsigned i = 0; i < hz / 5; ++i)
        {
            const auto time = 2 * std::numbers::pi * i / hz;
            l = static_cast<float>(0.5 * std::sin(1000 * time));
            r = static_cast<float>(0.5 * std::sin(6500 * time));
            effect->process(l, r);
            if (i >= hz / 10)
            {
                energy += l * l;
                rejected += r * r;
                crossings += l > 0 && previous <= 0;
            }
            previous = l;
        }
        check(crossings == 100 && std::abs(energy * 10 / hz - 0.125) < 0.004, "preserve pitch and passband level");
        check(rejected * 10 / hz < 0.00001, "reject aliasing into 8 kHz audio");
        effect->reset();
        for (unsigned i = 0; i < hz / 100; ++i)
        {
            l = r = 0;
            effect->process(l, r);
            check(l == 0 && r == 0, "no old signal after reconnect");
        }
    }
}

void sevenPairs()
{
    static_assert(maxPairs == 7);
    std::array<std::unique_ptr<Section>, maxPairs> pairs;
    for (size_t i = 0; i < pairs.size(); ++i)
    {
        const TestPair pair(i);
        std::vector<Frame> samples(8 * rate, Frame{1024, -1024});
        quietWindow(samples, i);
        check(std::count(samples.begin(), samples.end(), Frame{}) == rate / 5, "invalid quiet duration");
        for (size_t j = 0; j < maxPairs; ++j)
            check((samples[(j + 1) * rate] == Frame{}) == (i == j), "overlapping quiet windows");
        auto leaked = samples;
        const auto start = (i + 1) * rate;
        leaked[start][0] = 8;
        const auto match = compare(samples, leaked);
        check(match.frames == start && !diagnose(samples, leaked, match).found,
              "mistook silence for a recovery signature");
        const auto suffix = std::array{L"", L"2", L"3", L"4", L"5", L"6", L"7"}[i];
        check(pair.playbackId == std::wstring(L"VstcSarTestPlayback") + suffix &&
                  pair.recordingId == std::wstring(L"VstcSarTestRecording") + suffix &&
                  pair.gate == std::wstring(L"Local\\VstcSarTestPair") + (i ? suffix : L"1") &&
                  pair.name == std::wstring(L"VST Connector Test") + (i ? L" " : L"") + suffix,
              "unexpected SAR test pair identity");
    }
    const auto connect = []
    {
        auto pair = std::make_unique<Section>();
        pair->playback = running(0, 960);
        pair->recording = running(cell, 960);
        return pair;
    };
    for (auto& pair : pairs)
        pair = connect();

    // Remove a pair mid-buffer, then reconnect out of phase with the six survivors.
    const auto prefix = L"Local\\VstcSarCycle" + std::to_wstring(GetCurrentProcessId());
    const ReconnectEvents host(prefix, true), probe(prefix, false);
    Reconnect change;
    auto worker = change.start(host, pairs[changingPair], connect);
    constexpr Word removed = 317, restored = 562;
    for (Word ms = 0; ms < 1000; ++ms)
    {
        if (ms == removed)
        {
            check(SetEvent(probe.remove.get()), "cannot request removal");
            awaitPhase(change, Reconnect::requested);
        }
        if (ms == restored)
        {
            check(SetEvent(probe.restore.get()), "cannot request restoration");
            awaitPhase(change, Reconnect::restored);
        }
        const bool present = change.connected();
        check(present == (ms < removed || ms >= restored), "unexpected reconnect state");
        const bool fourthReady = ms < removed - 10 || ms >= restored + 10;
        TransferGates gates{true, true};
        for (Word i = 0; i < pairs.size(); ++i)
            if (present || i != changingPair)
            {
                gates.include(i, i != changingPair || fourthReady);
                send(*pairs[i], ms * periodFrames + i * 4096);
            }
        for (Word i = 0; i < pairs.size(); ++i)
        {
            if (!present && i == changingPair)
                continue;
            auto& pair = *pairs[i];
            const auto local = i == changingPair && ms >= restored ? ms - restored : ms;
            const auto position = local % 20 * periodBytes;
            check(pair.playback.position == position && pair.recording.position == position,
                  "another pair changed the ring position");
            const auto result = tick(pair, gates.allows(i));
            const bool notify = (local + 1) % 10 == 0;
            check(result.playback.advanced && result.recording.advanced && result.playback.notify == notify &&
                      result.recording.notify == notify,
                  "unexpected event after pair removal");
            receive(pair, position, ms * periodFrames + i * 4096, i == changingPair && !fourthReady);
        }
    }
    worker.join();
    // Keep the control open while one application stops and a new client gets a different ring.
    for (auto& pair : pairs)
        pair = connect();
    auto& changing = *pairs[3];
    Clock clock;
    clock.paced = true;
    Word ticks = 0;
    while (ticks < 300)
    {
        // Starting 700 us after a grid boundary makes this gap cross 41 deadlines.
        const auto now = ticks == 31 ? clock.lastUs + 40429 : clock.nextUs() + (ticks == 30 ? 700 : 0);
        const auto due = clock.due(now, true, clock.lastUs, now);
        for (Word n = 0; n < due; ++n, ++ticks)
        {
            if (ticks == 23)
                changing.playback.generation = 2;
            if (ticks == 76)
            {
                changing.playback = running(2 * cell, 960);
                changing.playback.generation = 5;
            }
            if (ticks == 137)
                changing.recording.generation = 2;
            if (ticks == 189)
            {
                changing.recording = running(3 * cell, 960);
                changing.recording.generation = 5;
            }
            for (Word i = 0; i < maxPairs; ++i)
            {
                auto& pair = *pairs[i];
                const bool play = i != 3 || ticks < 23 || ticks >= 76;
                const bool record = i != 3 || ticks < 137 || ticks >= 189;
                const auto frame = ticks * periodFrames + i * 4096;
                if (play)
                    send(pair, frame);
                const auto pos = pair.recording.position;
                const auto result = tick(pair, true);
                check(result.playback.advanced == play && result.recording.advanced == record,
                      "client restart changed another stream");
                if (record)
                    receive(pair, pos, frame, !play);
                const auto p = i == 3 && ticks >= 76 ? ticks - 76 : ticks;
                const auto r = i == 3 && ticks >= 189 ? ticks - 189 : ticks;
                check(result.playback.notify == (play && p % 10 == 9) &&
                          result.recording.notify == (record && r % 10 == 9),
                      "client restart changed notification timing");
                if (i == 3 && ticks >= 189)
                    check(!result.playback.matches(3) && !result.recording.matches(3),
                          "stale notification after reconnect");
            }
        }
    }
    check(clock.probe.maxPending == 41 && clock.skipped == 31 && ticks == clock.elapsed - 31,
          "stall during client restart");
    std::puts("PASS: seven pairs, removal, client restarts and 40.429 ms modelled pause");
}

void manualStop()
{
    const auto prefix = L"Local\\VstcSarOffline" + std::to_wstring(GetCurrentProcessId());
    const auto engine = TestPair::engine(prefix);
    const auto replacement = TestPair::engine(prefix, true);
    check(engine.playbackId != replacement.playbackId && engine.recordingId != replacement.recordingId &&
              engine.name != replacement.name && engine.gate == replacement.gate,
          "replacement must get new IDs under the same supervisor");
    MeterTail tail;
    check(!tail.silent(0) && !tail.silent(0) && !tail.silent(0.001f) && !tail.silent(0) && tail.silent(0),
          "meter must settle for two full intervals");
    ProbeGate gate(engine.gate);
    check(!gate.enabled(), "gate open without a probe");
    {
        std::jthread probe(
            [&]
            {
                Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, engine.gate.c_str()));
                if (mutex)
                    WaitForSingleObject(mutex.get(), 500); // Exit without releasing the mutex.
            });
    }
    bool abandoned = false;
    try
    {
        gate.enabled();
    }
    catch (const std::runtime_error&)
    {
        abandoned = true;
    }
    check(abandoned && !gate.enabled(), "abandoned probe gate did not fail closed");
    Handle event(CreateEventW(nullptr, TRUE, FALSE, (prefix + L"Stop").c_str()));
    check(event && GetLastError() != ERROR_ALREADY_EXISTS, "cannot create offline stop event");
    const auto probe = openStop(prefix), host = openStop(prefix);
    check(!stopRequested(probe) && !stopRequested(host), "unexpected stop");
    check(SetEvent(event.get()) && stopRequested(probe) && stopRequested(host), "stop was consumed");
    check(!stopRequested(Handle{}), "unsupervised test stopped");
    try
    {
        openStop(prefix + L"Missing");
    }
    catch (const std::runtime_error&)
    {
        return;
    }
    throw std::runtime_error("missing stop event accepted");
}

void stressChecks()
{
    const CaptureStamp old{10000, 0, 480, true};
    CaptureStamp packetStamp{10480, 0, 240, true};
    check(std::string_view(packetStamp.stepFrom(old)) == "continuous", "wrong previous packet size");
    for (Word pos : {9520u, 10000u, 10479u, 10481u})
    {
        packetStamp.position = pos;
        check(std::string_view(packetStamp.stepFrom(old)) == (pos < 10480 ? "overlap" : "gap"),
              "wrong capture position step");
    }
    packetStamp.valid = false;
    check(std::string_view(packetStamp.stepFrom(old)) == "unknown" &&
              std::string_view(old.stepFrom(packetStamp)) == "unknown",
          "trusted invalid capture stamp");
    StressSignal writer(0), reader(0);
    StressHistory history(reader);
    check(!reader.packetError(nullptr, 317, true) && reader.position == 0, "stress lead-in");
    std::array<Frame, 480> packet{};
    const auto reference = pattern(true, 0, true);
    for (Word i = 0; i < 101; ++i)
    {
        history.remember(reader);
        writer.write(packet.data(), packet.size());
        if (i < 100)
            check(std::equal(packet.begin(), packet.end(), reference.begin() + i * packet.size()),
                  "stress source differs from continuous signal");
        else
            check(std::all_of(packet.begin(), packet.end(), [](Frame f) { return f == Frame{}; }),
                  "stress isolation window missing");
        auto bad = packet;
        if (i == 30)
        {
            for (const int shift : {-4800, -960, 48, 4800})
            {
                auto shifted = packet;
                std::copy_n(reference.begin() + reader.position + 176 + shift, 304, shifted.begin() + 176);
                auto copy = reader;
                check(copy.packetError(shifted.data(), shifted.size(), false) != nullptr,
                      "shifted stress packet accepted");
                const auto result =
                    history.diagnosePacket(reader.position, copy.position, shifted.data(), shifted.size());
                check(result.found && result.offset == shift, "wrong stress packet offset");
            }
            check(!history.diagnosePacket(reader.position, reader.position + 417, packet.data(), 480).found,
                  "short signature accepted");
        }
        const auto reject = [&](bool gap, std::string_view reason)
        {
            auto broken = reader;
            const auto error = broken.packetError(bad.data(), bad.size(), gap);
            check(error && error == reason && broken.position == reader.position + (gap ? 0 : 479),
                  "wrong stress fault or frame");
        };
        reject(true, "discontinuity");
        if (i == 100)
        {
            bad.back()[0] = 8;
            reject(false, "quiet_window");
        }
        else
        {
            bad.back()[0] = -bad.back()[0];
            reject(false, "polarity");
            bad.back()[0] = 0;
            reject(false, "low_level");
            bad.back() = {};
            reject(false, "unexpected_silence");
        }
        check(!reader.packetError(packet.data(), 71, false) &&
                  !reader.packetError(packet.data() + 71, 409, false),
              "stress packet split");
    }
    check(reader.position == writer.position && reader.position < StressSignal::length, "early stress end");
    writer.position = reader.position = StressSignal::length - 480;
    writer.write(packet.data(), packet.size());
    auto broken = reader;
    check(broken.packetError(packet.data() + 1, packet.size() - 1, false) != nullptr,
          "missed late stress drop");
    check(!reader.packetError(packet.data(), packet.size(), false) &&
              reader.position == StressSignal::length && !reader.packetError(nullptr, 480, true) &&
              reader.position == StressSignal::length,
          "stress length or trailing silence");
}

void repeatedPacket(Section& s, bool beforeHost)
{
    StressSignal writer(0), reader(0);
    StressHistory history(reader);
    StressMonitor monitor(0);
    s.playback = running(0, 960);
    s.recording = running(cell, 960);
    Period block;
    for (Word start = 0; start <= 470400; start += 480)
    {
        const auto offset = start % 960 * frameBytes;
        auto* playback = s.audio.data() + offset;
        auto* capture = playback + cell;
        writer.write(playback, 480);
        // Repeat from frame 470768. The first two stereo signs happen to match.
        const auto repeat = [](std::byte* ring)
        { std::memcpy(ring + 368 * frameBytes, ring + (480 + 368) * frameBytes, 112 * frameBytes); };
        if (start == 470400 && beforeHost)
            repeat(playback);
        for (Word i = 0; i < 10; ++i)
        {
            check(tick(s, true, block).recording.advanced, "repeat test stalled");
            monitor.observe(block);
        }
        if (start == 470400 && !beforeHost)
            repeat(capture);
        history.remember(reader);
        const auto error = reader.packetError(capture, 480, false);
        if (start < 470400)
            check(!error && !monitor.error, "early repeat detection");
        else
        {
            const auto result = history.diagnosePacket(start, reader.position, capture, 480);
            check(error && std::string_view(error) == "polarity" && reader.position == 470770 &&
                      result.found && result.offset == -480,
                  "repeat not identified at capture");
            check(beforeHost ? monitor.error && monitor.signal.position == reader.position
                             : !monitor.error && monitor.signal.position == writer.position,
                  "repeat assigned to wrong side of host");
        }
    }
}

void simulateStress()
{
    struct Pair
    {
        Section section;
        StressSignal writer, reader;
        StressMonitor monitor;
        explicit Pair(Word i)
            : writer(i)
            , reader(i)
            , monitor(i)
        {
            section.playback = running(0, 960);
            section.recording = running(cell, 960);
        }
    };
    std::array<std::unique_ptr<Pair>, maxPairs> pairs;
    for (Word i = 0; i < maxPairs; ++i)
        pairs[i] = std::make_unique<Pair>(i);
    Clock clock;
    clock.paced = true;
    for (Word ms = 1; ms <= stressSeconds * 1000; ++ms)
    {
        const auto now = clock.nextUs();
        check(clock.due(now, true, clock.lastUs, now) == 1, "long clock drift");
        for (auto& pair : pairs)
        {
            auto& s = pair->section;
            const auto offset = ((ms - 1) / 10 % 2) * 480 * frameBytes;
            if (ms % 10 == 1)
                pair->writer.write(s.audio.data() + offset, 480);
            Period block;
            const auto result = tick(s, true, block);
            pair->monitor.observe(block);
            check(result.playback.notify == (ms % 10 == 0) &&
                      result.recording.notify == result.playback.notify,
                  "long notification drift");
            if (result.recording.notify)
                check(!pair->reader.packetError(s.audio.data() + cell + offset, 480, false),
                      "long stereo mismatch");
        }
    }
    for (const auto& pair : pairs)
        check(pair->reader.position == StressSignal::length &&
                  pair->writer.position == StressSignal::length && pair->monitor.complete(),
              "incomplete stress stream");
    std::printf("PASS: simulated %u s, %zu pairs x %u frames, %u ticks, %zu bytes per signal cursor\n",
                stressSeconds, maxPairs, StressSignal::length, clock.elapsed, sizeof(StressSignal));
}

void extendedPattern()
{
    const auto a = pattern(true, 0, true);
    auto b = pattern(true, 1, true);
    check(a.size() == 45 * rate && b.size() == a.size() && compare(a, b).frames < 32,
          "invalid continuous patterns");
    check(std::all_of(a.begin(), a.end(), [](Frame f) { return f[0] && f[1]; }), "unexpected quiet window");
    quietWindow(b, 1);
    StressMonitor monitor(1, continuousSeconds * rate);
    b.insert(b.begin(), 16, Frame{});
    b.resize(b.size() + 2 * periodFrames - 16);
    for (size_t i = 0; i < b.size(); i += periodFrames)
    {
        Period block;
        std::memcpy(block.data(), b.data() + i, periodBytes);
        monitor.observe(block);
    }
    check(monitor.complete(), "short host check failed with unaligned signal and trailing silence");
    b = a;
    b.insert(b.begin(), 317, Frame{});
    const auto match = compare(a, b);
    check(match.start == 317 && match.frames == a.size(), "continuous alignment");
    b.erase(b.end() - 96);
    const auto drop = diagnose(a, b, compare(a, b));
    check(drop.found && drop.offset == 1, "missed late drop");
    const auto pos = match.start + rate;
    b.insert(b.begin() + pos, a.begin() + rate - 480, a.begin() + rate);
    const auto repeat = diagnose(a, b, compare(a, b));
    check(repeat.found && repeat.offset == -480, "missed repeated block");
    std::fill_n(b.begin() + pos, 480, Frame{});
    const auto inserted = diagnose(a, b, compare(a, b));
    check(inserted.quiet == 480 && inserted.found && inserted.offset == -480, "missed inserted silence");
    b.erase(b.begin() + pos + 480, b.begin() + pos + 960);
    const auto replaced = diagnose(a, b, compare(a, b));
    check(replaced.quiet == 480 && replaced.found && replaced.offset == 0, "missed muted block");
    b.resize(pos + 480);
    check(!diagnose(a, b, compare(a, b)).found, "false recovery at end of recording");
    std::puts("PASS: 45 s continuous patterns, alignment and late drop");
}

void continuous(Section& section)
{
    // Neither ring is a multiple of the period; their wrap points drift apart.
    auto& p = section.playback;
    auto& r = section.recording;
    p = running(0, 241, 0);
    r = running(audioBytes - cell, 314);
    Clock clock;
    Word frames = 0, events = 0;
    for (Word ms = 3; ms <= 60000; ms += 3)
    {
        const auto periods = clock.due(ms * 1000, true, clock.lastUs, ms * 1000);
        for (Word i = 0; i < periods; ++i)
        {
            const auto previous = r.position;
            send(section, frames);
            const auto result = tick(section, true);
            check(result.playback.advanced && !result.playback.notify && result.recording.advanced,
                  "continuous transfer interrupted");
            receive(section, previous, frames);
            frames += periodFrames;
            events += result.recording.notify;
            check(p.position == frames % 241 * frameBytes && r.position == frames % 314 * frameBytes,
                  "incorrect wrap position");
            check(events == frames / 157, "missed boundary crossing");
        }
    }
    check(frames == rate * 60 && clock.skipped == 0, "frame count drifted");
    check(clock.due(60000000, false, 60000000, 60000000) == 0 &&
              clock.due(60010000, false, 60000000, 60010000) == 4 && clock.skipped == 6 &&
              clock.due(60011000, true, 60010000, 60011000) == 1,
          "clock did not recover from a stall");
    check(clock.idle.skipped == 6 && clock.idle.longestUs == 10000 && clock.idle.catchUps == 1 &&
              clock.probe.skipped == 0 && clock.probe.longestUs == 3000 && clock.probe.catchUps == 20000,
          "incorrect timing diagnostics");
    std::printf("PASS: %u stereo frames, %u capture notifications (simulated 60 s)\n", frames, events);
}

void stalledTransfer(Section& section)
{
    Clock clock;
    section.playback = running(0, 480);
    section.recording = running(cell, 480);
    // Model a late wake with five periods already in the playback ring.
    for (Word i = 0; i < 5; ++i)
    {
        section.playback.position = i * periodBytes;
        send(section, i * periodFrames);
    }
    section.playback.position = 0;
    const auto due = clock.due(38827, true, 20, 38817);
    check(due == 4 && clock.skipped == 34, "unexpected catch-up limit");
    for (Word i = 0; i < due; ++i)
        tick(section, true);
    check(clock.due(39000, true, 38900, 38900) == 1, "late wake shifted the next deadline");
    tick(section, true);
    const auto& t = clock.probe;
    check(t.longestUs == 38827 && t.beforeWaitUs == 20 && t.waitUs == 38797 && t.afterWaitUs == 10 &&
              t.stalls == 1 && t.skipped == 34 && clock.idle.stalls == 0,
          "wrong stall accounting");
    check(section.playback.position == 5 * periodBytes && section.recording.position == 5 * periodBytes,
          "skipped clock ticks moved audio positions");
    for (Word i = 0; i < 5; ++i)
        receive(section, i * periodBytes, i * periodFrames);
    std::puts("PASS: delayed wake, bounded catch-up and queued stereo data");
}

// Two notifications per ring. After the second event, delay just one client.
template <Word half = 480>
size_t firstBadFrame(Section& section, bool paced, Word pauseUs, Word refillUs, Word drainUs,
                     Word pauseAt = 19, std::span<const Word> subsequentGaps = {})
{
    constexpr Word ticksPerHalf = half / periodFrames;
    static_assert(half % periodFrames == 0);
    section.playback = running(0, 2 * half);
    section.recording = running(cell, 2 * half);
    const auto refill = [&](Word block)
    {
        std::array<Frame, half> data;
        for (Word i = 0; i < half; ++i)
            data[i] = signal(block * half + i);
        std::memcpy(section.audio.data() + block % 2 * sizeof(data), data.data(), sizeof(data));
    };
    refill(0);
    refill(1);
    std::array<Frame, 6 * half> captured{};
    Word notified = 0, filled = 0, drained = 0, secondEventUs = 0;
    Clock clock;
    clock.paced = paced;
    Word ticks = 0;
    while (ticks < 6 * ticksPerHalf)
    {
        auto now = ticks == pauseAt ? pauseAt * 1000 + pauseUs : clock.nextUs();
        if (ticks > pauseAt && !subsequentGaps.empty())
        {
            now = clock.lastUs + subsequentGaps.front();
            subsequentGaps = subsequentGaps.subspan(1);
        }
        // Service queued events before the next host wake, in order on each side.
        while (filled < notified && (filled == 0 || now >= secondEventUs + refillUs))
            refill(2 + filled++);
        while (drained < notified && (drained == 0 || now >= secondEventUs + drainUs))
        {
            const auto offset = cell + drained % 2 * half * frameBytes;
            std::memcpy(captured.data() + drained * half, section.audio.data() + offset, half * frameBytes);
            ++drained;
        }
        const auto due = clock.due(now, true, clock.lastUs, now);
        check(due >= 1 && due <= 4, "invalid wake");
        for (Word i = 0; i < due; ++i)
        {
            const auto result = tick(section, true);
            ++ticks;
            const bool notify = ticks % ticksPerHalf == 0;
            check(result.playback.notify == notify && result.recording.notify == notify, "wrong boundary");
            if (notify && ++notified == 2)
                secondEventUs = now;
        }
    }
    check(ticks == clock.elapsed - clock.skipped - clock.queued && drained == 5, "lost client event");
    for (Word i = 0; i < drained * half; ++i)
        if (captured[i] != signal(i))
            return i;
    return drained * half;
}

void delayedClients(Section& section)
{
    constexpr size_t intact = 5 * 480;
    for (bool paced : {false, true})
    {
        check(firstBadFrame(section, paced, 1000, 8000, 8000) == intact, "unexpected nominal failure");
        check(firstBadFrame(section, paced, 8329, 0, 0) == intact, "host pause alone damaged data");
        check(firstBadFrame(section, paced, 8329, 8000, 0) == (paced ? intact : 1440), "late refill");
        check(firstBadFrame(section, paced, 8329, 0, 8000) == (paced ? intact : 480), "late drain");
        check(firstBadFrame(section, paced, 8329, 12000, 0) == 1440, "missed late client overwrite");
    }
    for (Word phase = 10; phase < 20; ++phase)
    {
        check(firstBadFrame(section, true, 8329, 8000, 0, phase) == intact, "paced refill by phase");
        check(firstBadFrame(section, true, 8329, 0, 8000, phase) == intact, "paced drain by phase");
        constexpr Word gaps[] = {233, 8078};
        check(firstBadFrame(section, true, 5788, 8000, 0, phase, gaps) == intact, "two pauses: refill");
        check(firstBadFrame(section, true, 5788, 0, 8000, phase, gaps) == intact, "two pauses: drain");
    }
    // Independent client delays, not a reconstruction of Windows scheduling.
    for (Word delay : {12000u, 15412u})
    {
        check(firstBadFrame(section, true, 1000, delay, 0) == 1440 &&
                  firstBadFrame(section, true, 1000, 0, delay) == 480,
              "missed late client on 20 ms ring");
        check(firstBadFrame<960>(section, true, 1000, delay, 0) == 4800 &&
                  firstBadFrame<960>(section, true, 1000, 0, delay) == 4800,
              "late client damaged 40 ms ring");
    }
    check(firstBadFrame<960>(section, true, 1000, 22000, 0) == 2880 &&
              firstBadFrame<960>(section, true, 1000, 0, 22000) == 960,
          "missed late client on 40 ms ring");
    std::puts("PASS: 20/40 ms rings, host pause, delayed playback and capture clients");
}

void missedBoundary(Section& s)
{
    s.playback = running(0, 960);
    s.recording = running(cell, 960);
    Clock clock;
    clock.paced = true;
    Word ticks = 0, lastEvent = 0;
    const auto wake = [&](Word now)
    {
        const auto due = clock.due(now, true, clock.lastUs, now);
        for (Word i = 0; i < due; ++i)
        {
            send(s, ticks * periodFrames);
            const auto pos = s.recording.position;
            const auto result = tick(s, true);
            receive(s, pos, ticks * periodFrames, false);
            if (result.recording.notify)
                lastEvent = now;
            ++ticks;
        }
    };
    for (Word i = 1; i <= 20; ++i)
        wake(i * 1000);
    // Assume a half-ring boundary at the start of the two measured pauses.
    const auto boundary = lastEvent;
    check(boundary == 20000, "missing initial boundary");
    wake(boundary + 23093);
    check(clock.skipped == 13 && clock.queued == 6 && ticks == 24, "first pause accounting");
    wake(clock.lastUs + 10163);
    check(clock.skipped == 19 && clock.queued == 6 && ticks == 28 && lastEvent == boundary,
          "two pauses should leave the next half ring incomplete");
    wake(clock.nextUs());
    check(lastEvent - boundary == 34000, "unexpected notification gap");
    while (clock.elapsed < 150)
        wake(clock.nextUs());
    check(!clock.queued && ticks == 131 && clock.skipped == 19, "recovery after two long pauses");
    std::puts("PASS: delayed half-ring notification with ordered modelled audio");
}

void pacedClock()
{
    Clock clock;
    clock.paced = true;
    std::vector<Word> times;
    const auto wake = [&](Word now)
    {
        const auto due = clock.due(now, true, clock.lastUs, now);
        check(due <= 4 && clock.nextUs() > now, "oversized burst or overdue next wake");
        times.insert(times.end(), due, now);
        check(times.size() + clock.queued + clock.skipped == now / 1000, "paced tick accounting");
    };
    for (Word i = 1; i <= 20; ++i)
        wake(i * 1000 + 100);
    // Recorded gaps of 5788, 233 and 8078 us with an assumed initial phase of 100 us.
    wake(25888);
    check(!clock.skipped && clock.queued == 1 && times.size() == 24, "initial stall");
    wake(26121);
    wake(34199);
    check(!clock.skipped && clock.queued == 4 && clock.probe.maxPending == 8, "lost deferred ticks");
    wake(clock.nextUs());
    wake(clock.nextUs());
    check(!clock.queued && times.size() == 36 && clock.nextUs() == 42449, "half ring deadline");
    wake(41000);
    check(times.size() == 36 && clock.queued == 5 && clock.nextUs() == 42449, "early wake");
    while (clock.elapsed < 100)
        wake(clock.nextUs());
    check(!clock.queued && times.size() == 100 && clock.nextUs() == 101000, "failed to regain clock grid");
    wake(115412);
    check(clock.skipped == 5 && clock.queued == 6 && clock.probe.stalls == 1, "unbounded backlog");
    while (clock.elapsed < 200)
        wake(clock.nextUs());
    for (size_t i = 10; i < times.size(); ++i)
        check(times[i] - times[i - 10] >= Clock::windowUs, "short refill window");
    check(!clock.queued && times.size() == 195 && clock.nextUs() == 201000, "failed to drain backlog");
    const auto original = clock;
    for (int hour = 0; hour < 24; ++hour)
    {
        clock.lastUs += 3600000000u;
        clock.elapsed += 3600000;
        for (auto& time : clock.recent)
            time += 3600000000u;
        clock.lastUs += 1000000;
        check(clock.rebase(), "hourly clock rebase");
        clock.lastUs -= 1000000;
        check(clock.recent == original.recent && clock.nextUs() == original.nextUs() &&
                  clock.lastUs == original.lastUs && clock.skipped == original.skipped,
              "clock changed across an hour");
    }
}
} // namespace

int main(int argc, char** argv)
{
    try
    {
        if (argc == 2 && std::string_view(argv[1]) == "--simulate-30min")
        {
            simulateStress();
            return 0;
        }
        if (argc != 1)
            return 2;
        auto section = std::make_unique<sar::Section>();
        connections(*section);
        notifications(*section);
        invalidRegisters(*section);
        verifyPattern(*section);
        isolation(*section);
        sharedClients();
        cableFormats();
        processingFormats();
        sevenPairs();
        reconnectActivation();
        reconnectFailure();
        manualStop();
        stressChecks();
        repeatedPacket(*section, true);
        repeatedPacket(*section, false);
        extendedPattern();
        continuous(*section);
        stalledTransfer(*section);
        delayedClients(*section);
        missedBoundary(*section);
        pacedClock();
        std::puts("PASS: connection order, silence, restart, events and register validation");
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "SAR test failed: %s\n", e.what());
        return 1;
    }
}
