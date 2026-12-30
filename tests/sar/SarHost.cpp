#include "SarReconnect.h"
#include "SarSignal.h"
#include "audio/SarDriver.h"

#include <windows.h>

#include <cfgmgr32.h>
#include <psapi.h>
#include <timeapi.h>

#include <chrono>
#include <cstdio>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
using namespace sar;

Section& createPair(HANDLE device, const TestPair& pair)
{
    auto endpoints = Endpoints::make(pair.playbackId, pair.recordingId, pair.name + L" - Playback",
                                     pair.name + L" - Recording");
    if (!endpoints)
        throw std::runtime_error("Invalid SAR test endpoints");
    return createPair(device, *endpoints);
}

struct Cable
{
    explicit Cable(const TestPair& pair)
        : gate(pair.gate)
        , section(createPair(device.get(), pair))
    {
    }

    void process(bool transfer, Word nowUs)
    {
        Period block;
        const auto result = tick(section, transfer, block);
        events.signal(0, result.playback);
        events.signal(1, result.recording);
        if (monitor && transfer && result.recording.advanced)
            monitor->observe(block);
        read += result.playback.advanced;
        written += result.recording.advanced;
        if (!transfer || !result.playback.advanced || !result.recording.advanced)
        {
            playbackTiming.last = recordingTiming.last = 0;
            return;
        }
        playbackTiming.observe(result.playback, nowUs);
        recordingTiming.observe(result.recording, nowUs);
        if (++paired == 1)
        {
            playbackFrames = load(section.playback.size) / frameBytes;
            recordingFrames = load(section.recording.size) / frameBytes;
            playbackNotifications = load(section.playback.notifications);
            recordingNotifications = load(section.recording.notifications);
        }
    }

    ProbeGate gate;
    Handle device = openControl();
    Section& section;
    Events events{device.get()};
    std::optional<StressMonitor> monitor;
    Word read = 0, written = 0, paired = 0;
    Word playbackFrames = 0, recordingFrames = 0;
    Word playbackNotifications = 0, recordingNotifications = 0;
    struct Boundaries
    {
        Word last = 0, count = 0, shortest = UINT32_MAX, longest = 0;
        void observe(Update update, Word now)
        {
            if (!update.notify)
                return;
            if (last)
            {
                ++count;
                shortest = std::min(shortest, now - last);
                longest = std::max(longest, now - last);
            }
            last = now;
        }
    } playbackTiming, recordingTiming;
};

std::uint64_t cpuTime()
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        fail("Read SAR host CPU time");
    const auto ticks = [](FILETIME t) { return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return ticks(kernel) + ticks(user);
}

int run(size_t count, bool paced = false, bool stress = false, bool reconnect = false)
{
    Handle ready, cancel;
    const auto prefix = sessionPrefix();
    std::optional<ReconnectEvents> commands;
    if (reconnect)
        commands.emplace(prefix, true);
    const auto stop = stress ? openStop(prefix) : Handle{};
    if (stopRequested(stop))
    {
        std::puts("No devices opened. Stress run stopped before discovery.");
        return partialExit;
    }
    if (!prefix.empty())
    {
        ready.reset(OpenEventW(EVENT_MODIFY_STATE, FALSE, (prefix + L"Ready").c_str()));
        cancel.reset(OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"Cancel").c_str()));
        if (!ready || !cancel)
            fail("Open SAR supervisor events");
    }
    const auto cancelled = [&] { return cancel && WaitForSingleObject(cancel.get(), 0) != WAIT_TIMEOUT; };
    const TimerResolution resolution;
    std::vector<std::unique_ptr<Cable>> cables;
    for (size_t i = 0; i < count; ++i)
    {
        if (cancelled())
            throw std::runtime_error("SAR run cancelled by supervisor");
        cables.push_back(std::make_unique<Cable>(TestPair{i}));
        if (count == maxPairs && !(reconnect && i == changingPair))
            cables.back()->monitor.emplace(static_cast<Word>(i),
                                           (stress ? stressSeconds : continuousSeconds) * rate);
    }
    Reconnect change;
    std::jthread worker;
    if (commands)
        worker = change.start(*commands, cables[changingPair],
                              [] { return std::make_unique<Cable>(TestPair{changingPair}); });
    Handle timer(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE));
    if (!timer)
        fail("Create SAR period timer");
    if (ready && !SetEvent(ready.get()))
        fail("Signal SAR host ready");

    constexpr Word stressLimit = stressSeconds + 20;
    static_assert(stressLimit < UINT32_MAX / 1000000);
    const Word secondsLimit = stress ? stressLimit : count == 1 && paced ? 15 : 60;
    const Word limitUs = secondsLimit * 1000000;
    std::printf("Test pairs: %zu for %u s. Only connect synthetic test clients.\n", count, secondsLimit);
    using namespace std::chrono;
    const auto cpuStart = cpuTime();
    ULONG64 cyclesStart = 0, cyclesEnd = 0;
    const auto hasCycles = QueryProcessCycleTime(GetCurrentProcess(), &cyclesStart);
    const auto start = steady_clock::now();
    const auto sample = [start, limitUs](steady_clock::time_point time)
    {
        const auto us = duration_cast<microseconds>(time - start).count();
        return static_cast<Word>(std::min<std::int64_t>(us, limitUs));
    };
    struct Stall
    {
        Word begin, end, skipped, queued;
        bool transfer;
        Word target, before, armed, after;
        std::array<Word, maxPairs> matchedBefore{};
    };
    std::array<Stall, 64> stalls{};
    size_t logged = 0;
    Clock clock;
    clock.paced = paced;
    Word processed = 0;
    Word transferStartUs = 0;
    const char* stopped = nullptr;
    bool partial = false;
    while (clock.elapsed < secondsLimit * 1000)
    {
        // Anchor each wake to the original start, even after a late wake or a slow callback.
        const auto next = start + microseconds(std::min(clock.nextUs(), limitUs));
        const auto before = steady_clock::now();
        auto armed = before;
        const auto remaining = duration_cast<nanoseconds>(next - before).count();
        if (remaining > 0)
        {
            LARGE_INTEGER due{};
            due.QuadPart = -((remaining + 99) / 100);
            if (!SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE))
                fail("Arm SAR period timer");
            armed = steady_clock::now();
            if (WaitForSingleObject(timer.get(), 2000) != WAIT_OBJECT_0)
                throw std::runtime_error("SAR timer wait failed or timed out");
        }
        const auto after = remaining > 0 ? steady_clock::now() : before;
        if (cancelled())
        {
            stopped = "SAR run cancelled by supervisor";
            break;
        }
        const bool fourthPresent = !reconnect || change.connected();
        TransferGates gates{reconnect, count != 0};
        for (size_t i = 0; i < count; ++i)
        {
            if (!fourthPresent && i == changingPair)
                continue;
            auto& cable = cables[i];
            cable->events.poll();
            gates.include(i, cable->gate.enabled());
        }
        const bool transfer = gates.group;
        const auto previous = clock.lastUs, skipped = clock.skipped, elapsed = clock.elapsed;
        const auto periods = clock.due(sample(steady_clock::now()), transfer, sample(before), sample(after));
        if (stress)
        {
            if (!transferStartUs && clock.lastUs > 17000000)
                stopped = "Stress probe did not start in time";
            else if (transfer && !transferStartUs)
                transferStartUs = clock.lastUs;
            // Stop belongs to the probe. Keep endpoints alive until it has saved its counts.
            else if (!transfer && transferStartUs && stopRequested(stop))
                partial = true;
            else if (!transfer && transferStartUs && clock.lastUs - transferStartUs < stressSeconds * 1000000)
                stopped = "Stress probe disconnected early";
        }
        if (clock.skipped != skipped || clock.elapsed - elapsed > Clock::burst)
        {
            auto& stall = stalls[logged++ % stalls.size()];
            stall = {previous,     clock.lastUs,   clock.skipped - skipped, clock.queued, transfer,
                     sample(next), sample(before), sample(armed),           sample(after)};
            for (size_t i = 0; i < count; ++i)
                if ((fourthPresent || i != changingPair) && cables[i]->monitor)
                    stall.matchedBefore[i] = cables[i]->monitor->signal.position;
        }
        if (stopped || partial)
            break;
        processed += periods;
        for (Word period = 0; period < periods; ++period)
            for (size_t i = 0; i < count; ++i)
                if (fourthPresent || i != changingPair)
                    cables[i]->process(gates.allows(i), clock.lastUs);
    }
    if (worker.joinable())
    {
        worker.request_stop();
        worker.join();
        if (!stopped && change.phase != Reconnect::restored)
            stopped = "Fourth pair was not recreated";
    }
    if (stopped)
        std::fprintf(stderr, "SAR host: %s (partial statistics)\n", stopped);
    const auto seconds = duration<double>(steady_clock::now() - start).count();
    const auto cpuSeconds = static_cast<double>(cpuTime() - cpuStart) / 1e7;
    PROCESS_MEMORY_COUNTERS memory{sizeof(memory)};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
        fail("Read SAR host memory usage");
    std::printf("Host wall_s=%.3f peak_working_set_KiB=%zu\n", seconds, memory.PeakWorkingSetSize / 1024);
    if (cpuSeconds > 0)
        std::printf("Host cpu_s=%.3f one_core_pct=%.3f\n", cpuSeconds, 100 * cpuSeconds / seconds);
    else
        std::puts("Host CPU time unavailable (zero reported by Windows)");
    if (hasCycles && QueryProcessCycleTime(GetCurrentProcess(), &cyclesEnd))
        std::printf("Host cpu_cycles=%llu\n", cyclesEnd - cyclesStart);
    std::printf("Clock paced=%d processed=%u queued=%u skipped=%u\n", paced, processed, clock.queued,
                clock.skipped);
    bool pass = !stopped && processed == secondsLimit * 1000 && !clock.queued && !clock.skipped;
    bool localError = false;
    for (size_t i = 0; i < count; ++i)
    {
        if (!cables[i])
            continue;
        const auto& c = *cables[i];
        std::printf("Pair %zu: playback=%u recording=%u paired_in_probe=%u ring_frames=%u/%u\n", i + 1,
                    c.read, c.written, c.paired, c.playbackFrames, c.recordingFrames);
        for (const auto* b : {&c.playbackTiming, &c.recordingTiming})
            std::printf("Pair %zu %s boundary_intervals=%u min_us=%u max_us=%u\n", i + 1,
                        b == &c.playbackTiming ? "playback" : "recording", b->count,
                        b->count ? b->shortest : 0, b->longest);
        pass &= c.paired != 0;
        if (c.monitor)
        {
            std::printf("Pair %zu notifications=%u/%u\n", i + 1, c.playbackNotifications,
                        c.recordingNotifications);
            const auto& m = *c.monitor;
            std::printf("Pair %zu host_matched=%u host_status=%s\n", i + 1, m.signal.position,
                        m.error        ? m.error
                        : m.complete() ? "complete"
                                       : "partial");
            pass &= m.complete();
            localError |= m.error != nullptr;
        }
    }
    std::printf("Peak pending periods: idle=%u probe=%u\n", clock.idle.maxPending, clock.probe.maxPending);
    for (const auto* t : {&clock.idle, &clock.probe})
        std::printf("%s: longest_us=%u (before=%u arm_wait=%u after=%u) catch_ups=%u stalls=%u skipped=%u\n",
                    t == &clock.idle ? "Idle" : "Probe", t->longestUs, t->beforeWaitUs, t->waitUs,
                    t->afterWaitUs, t->catchUps, t->stalls, t->skipped);
    const auto epoch = duration_cast<microseconds>(start.time_since_epoch()).count();
    for (size_t i = logged - std::min(logged, stalls.size()); i < logged; ++i)
    {
        const auto& s = stalls[i % stalls.size()];
        std::printf("Stall %s us=%lld..%lld skipped=%u queued=%u\n", s.transfer ? "Probe" : "Idle",
                    epoch + s.begin, epoch + s.end, s.skipped, s.queued);
        std::printf("  target_us=%lld work=%u arm=%u wait=%u checks=%u\n", epoch + s.target,
                    s.before - s.begin, s.armed - s.before, s.after - s.armed, s.end - s.after);
        if (s.transfer && count == maxPairs)
        {
            std::printf("  matched_before_wake:");
            for (const auto frames : s.matchedBefore)
                std::printf(" %u", frames);
            std::puts("");
        }
    }
    if (partial)
    {
        std::puts("SAR host: manual stop after probe release (partial statistics)");
        return localError || clock.skipped ? 1 : partialExit;
    }
    return pass ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string_view mode = argc == 2 ? argv[1] : "";
    try
    {
        if (mode == "--clock-only" || mode == "--clock-only-paced")
            return run(0, mode == "--clock-only-paced");
        if (mode == "--create-test-pair")
            return run(1);
        if (mode == "--create-shared-test-pair")
            return run(1, true);
        if (mode == "--create-two-test-pairs" || mode == "--create-two-test-pairs-paced")
            return run(2, mode == "--create-two-test-pairs-paced");
        if (mode == "--create-seven-test-pairs-paced")
            return run(maxPairs, true);
        if (mode == "--create-seven-test-pairs-reconnect")
            return run(maxPairs, true, false, true);
        if (mode == "--create-seven-test-pairs-30min")
            return run(maxPairs, true, true);
        std::puts("No devices opened. --create-test-pair publishes temporary Windows audio devices.");
        return 2;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "SAR host: %s\n", e.what());
        return 1;
    }
}
