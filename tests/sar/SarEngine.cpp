#include "SarPair.h"
#include "SarSession.h"
#include "audio/CableEngine.h"
#include "audio/AppOutputs.h"

#include <chrono>
#include <cstdio>

namespace
{
using namespace sar;

int verify(bool rename)
{
    const auto prefix = sessionPrefix();
    if (prefix.empty())
        return 2;
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, (prefix + L"Ready").c_str()));
    Handle safe(OpenEventW(EVENT_MODIFY_STATE, FALSE, (prefix + L"Safe").c_str()));
    Handle cancel(OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"Cancel").c_str()));
    const auto stop = openStop(prefix);
    if (!ready || !safe || !cancel || stopRequested(cancel) || stopRequested(stop))
        return 2;
    Handle change;
    if (rename)
    {
        change.reset(OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"Rename").c_str()));
        if (!change || stopRequested(change))
            return 2;
    }

    const auto pair = TestPair::engine(prefix);
    VirtualCable cable{juce::String(pair.name.c_str()), juce::String(engineId)};
    const auto ids = cable.endpoints();
    if (!ids || ids->playback.id != pair.playbackId || ids->recording.id != pair.recordingId)
        throw std::runtime_error("Unexpected engine IDs");
    ProbeGate gate(pair.gate);
    CableEngine engine(std::nullopt,
                       [&] { return !stopRequested(cancel) && !stopRequested(stop) && gate.enabled(); });
    engine.apply({cable});
    using namespace std::chrono;
    const auto end = steady_clock::now() + seconds(rename ? 30 : 20);
    bool published = false, cleared = false;
    MeterTail tail;
    int previous = 0;
    float peak = 0;
    unsigned initial = 0;
    while (steady_clock::now() < end && WaitForSingleObject(cancel.get(), 25) == WAIT_TIMEOUT)
    {
        const auto readings = engine.readings();
        if (readings.empty())
            continue;
        const auto& reading = readings.front();
        if (readings.size() != 1)
            throw std::runtime_error("Unexpected engine pair count");
        if (previous && reading.instance == previous)
            continue;
        if (reading.cable != cable || reading.state == CableEngine::State::failed)
            throw std::runtime_error("Cannot run one engine pair");
        if (!published)
        {
            if (!SetEvent(ready.get()))
                throw std::runtime_error("Cannot signal publication");
            published = true;
        }
        if (reading.state != CableEngine::State::ready)
        {
            if (cleared || reading.peak != 0)
                throw std::runtime_error("Pair lost clearance or passed unexpected audio");
            continue;
        }
        if (!cleared)
        {
            if (reading.peak != 0 || !SetEvent(safe.get()))
                throw std::runtime_error("Unexpected audio before probe or missing clearance event");
            initial = engine.skipped();
            cleared = true;
        }
        peak = std::max(peak, reading.peak);
        const bool replace = rename && !previous && stopRequested(change);
        if (replace || stopRequested(stop))
        {
            const auto silent = tail.silent(reading.peak);
            if (!silent && tail.reads < 20)
                continue;
            const auto skipped = engine.skipped();
            std::printf(
                "Engine peak=%.6f returned_to_silence=%d skipped_before_ready=%u skipped_after_ready=%u "
                "instance=%d last_peak=%.6f tail_reads=%u\n",
                peak, int(silent), initial, skipped - initial, reading.instance, reading.peak, tail.reads);
            if (peak == 0 || !silent || skipped != initial)
                return 1;
            if (!replace)
                return rename && !previous ? 1 : 0;
            if (stopRequested(stop) || stopRequested(cancel))
                return 1;
            previous = reading.instance;
            published = cleared = false;
            tail = {};
            peak = 0;
            const auto next = TestPair::engine(prefix, true);
            cable = {juce::String(next.name.c_str()), juce::String(replacementId)};
            engine.apply({cable});
        }
    }
    throw std::runtime_error("Engine verification cancelled or timed out");
}
} // namespace

int main(int argc, char** argv)
{
    const std::string_view mode = argc == 2 ? argv[1] : "";
    try
    {
        if (mode == "--check-app-outputs")
        {
            const auto apps = appOutputs::list();
            if (!apps)
                return 1;
            std::printf("Windows app outputs: %zu applications\n", apps->size());
            return 0;
        }
        if (mode == "--check-driver")
        {
            const bool available = CableEngine::driverAvailable();
            std::puts(available ? "Found SAR 0.14.0.433" : "Supported SAR interface unavailable");
            return available ? 0 : 1;
        }
        if (mode == "--create-engine-pair" || mode == "--create-engine-rename")
            return verify(mode == "--create-engine-rename");
        std::puts("No devices opened. Use --check-driver for read-only discovery.");
        return 2;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "SAR engine: %s\n", e.what());
        return 1;
    }
}
