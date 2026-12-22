// Measures whether the host answers within one packet when nobody waits for it. Opens no audio device.
//
//   vstc_capture_bench [seconds per case] [effect time in percent of a packet] [full]
//
// "full" adds five seconds per case with every core busy. That can interrupt all sound on the computer.
//
// The client is a second process whose real-time thread calls CaptureBridge at the pace of a device. The host
// is the one of the program. One effect stands in for the plugins and takes a fixed time. The result does not
// apply to audiodg.exe, which has other rights and another Windows session.

#include "CaptureTest.h"
#include "TestSupport.h"
#include "apo/CaptureHost.h"
#include "effects/PlainEffect.h"

#include <avrt.h>
#include <intrin.h>

#include <algorithm>
#include <iostream>

namespace
{

constexpr auto maxPackets = 40000;

std::int64_t ticks() noexcept
{
    LARGE_INTEGER now;
    QueryPerformanceCounter (&now);
    return now.QuadPart;
}

double ticksPerSecond() noexcept
{
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency (&frequency);
    return static_cast<double> (frequency.QuadPart);
}

/** Both processes note times here; the counter is the same for all of them. Zero: did not happen. */
struct Log
{
    std::int64_t called[maxPackets];     // the client enters the callback
    std::int64_t returned[maxPackets];   // the client leaves it, after SetEvent
    std::int64_t answered[maxPackets];   // the effect has finished
    bool hostWasBusy[maxPackets];        // at that call, so this packet and the one before are lost
    int wrongReplies;
};

using LogView = std::unique_ptr<Log, apo::ViewCloser>;

LogView mapLog (HANDLE mapping) noexcept
{
    return LogView (static_cast<Log*> (MapViewOfFile (mapping, FILE_MAP_WRITE, 0, 0, sizeof (Log))));
}

/** The first sample of a packet is its number plus one, so the reply can be matched without a protocol. */
class Probe final : public PlainEffect
{
public:
    Probe (Log& target, double seconds) : log (target), workTicks (static_cast<std::int64_t> (seconds * ticksPerSecond())) {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        const auto end = ticks() + workTicks;
        const auto packet = static_cast<int> (buffer.getSample (0, 0)) - 1;
        while (ticks() < end)
            YieldProcessor();
        if (packet >= 0 && packet < maxPackets)
            log.answered[packet] = ticks();
    }

private:
    Log& log;
    const std::int64_t workTicks;
};

/** High resolution, because the usual timer is as coarse as 15 ms. */
apo::Handle createTimer() noexcept
{
    return apo::Handle (CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
}

/** Keeps cores busy with threads that give way to all normal programs. */
class BackgroundLoad
{
public:
    explicit BackgroundLoad (int cores)
    {
        for (int i = 0; i < cores; ++i)
            threads.emplace_back ([this]
            {
                SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                while (! stopped.load (std::memory_order_relaxed))
                    YieldProcessor();
            });
    }

    ~BackgroundLoad()
    {
        stopped = true;
        for (auto& thread : threads)
            thread.join();
    }

private:
    std::atomic<bool> stopped { false };
    std::vector<std::thread> threads;
};

/** --client <session> <frames> <packets> <busy cores> */
int runClient (const juce::StringArray& arguments)
{
    const auto& name = arguments[1];
    const apo::BlockFormat format { static_cast<std::uint32_t> (arguments[2].getIntValue()), 2, 48000 };
    const auto packets = arguments[3].getIntValue();
    const apo::Handle logMapping (OpenFileMappingW (FILE_MAP_WRITE, FALSE, (name + "log").toWideCharPointer()));
    const auto log = logMapping ? mapLog (logMapping.get()) : nullptr;
    const auto timer = createTimer();
    apo::SessionPlace place;
    (name + captureTest::microphone).copyToUTF16 (place.name, sizeof (place.name));
    apo::CaptureSession session;

    if (! log || ! timer || packets > maxPackets || session.open (place, captureTest::microphone, format) != S_OK)
        return 1;

    const BackgroundLoad load (arguments[4].getIntValue());
    apo::CaptureBridge capture (*session.exchange(), format, session.requestEvent());
    std::vector<float> samples (format.maxFrames * 2);
    DWORD taskIndex = 0;
    const auto task = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);
    if (task == nullptr)
        return 2;

    const auto period = ticksPerSecond() * format.maxFrames / format.sampleRate;
    const auto start = ticks();
    const auto warmUp = static_cast<int> (format.sampleRate / format.maxFrames); // one second for the host to join

    for (int call = 0; call < warmUp + packets; ++call)
    {
        const auto packet = call - warmUp;
        const auto due = start + static_cast<std::int64_t> (call * period);
        LARGE_INTEGER wait;
        wait.QuadPart = -static_cast<std::int64_t> (static_cast<double> (due - ticks()) * 1.0e7 / ticksPerSecond());
        if (wait.QuadPart < 0)
        {
            SetWaitableTimer (timer.get(), &wait, 0, nullptr, nullptr, FALSE);
            WaitForSingleObject (timer.get(), INFINITE);
        }

        std::fill (samples.begin(), samples.end(), static_cast<float> (juce::jmax (0, packet + 1)));
        APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (samples.data()), format.maxFrames, BUFFER_VALID, 0 };

        if (packet < 0)
        {
            capture.process (buffer, buffer);
            continue;
        }

        // A host that is still busy now has missed the previous packet, and this one cannot be handed over.
        log->hostWasBusy[packet] = session.exchange()->state.load() == apo::Exchange::State::input;
        log->called[packet] = ticks();
        capture.process (buffer, buffer);
        log->returned[packet] = ticks();

        if (packet > 0 && buffer.u32BufferFlags == BUFFER_VALID && samples.back() != static_cast<float> (packet))
            ++log->wrongReplies;
    }

    AvRevertMmThreadCharacteristics (task);
    return 0;
}

/** Counts cycles: GetProcessTimes() only samples and misses threads that wake up for microseconds. */
double processCycles() noexcept
{
    ULONG64 cycles = 0;
    QueryProcessCycleTime (GetCurrentProcess(), &cycles);
    return static_cast<double> (cycles);
}

juce::String summary (std::vector<double> values, int decimals)
{
    if (values.empty())
        return "-";

    std::sort (values.begin(), values.end());
    return juce::String (values[values.size() / 2], decimals) + " / " + juce::String (values[values.size() * 999 / 1000], decimals)
         + " / " + juce::String (values.back(), decimals);
}

void measure (std::uint32_t frames, int busyCores, int seconds, double effectShare)
{
    const apo::BlockFormat format { frames, 2, 48000 };
    const auto packets = juce::jmin (maxPackets, static_cast<int> (seconds * format.sampleRate / frames));
    const auto name = "Local\\VstcBench-" + juce::Uuid().toString() + "-";
    const apo::Handle logMapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Log),
                                                      (name + "log").toWideCharPointer()));
    const auto log = logMapping ? mapLog (logMapping.get()) : nullptr;

    if (! log)
        return;

    std::memset (log.get(), 0, sizeof (Log)); // no page faults while measuring
    const auto packetMs = 1000.0 * frames / format.sampleRate;
    Probe probe (*log, packetMs * 0.001 * effectShare);
    CaptureHost host (name);
    host.editChain ([&] (EffectChain& chain) { chain.setEffects ({ &probe }); });
    host.start (captureTest::microphone);
    juce::ChildProcess client;
    const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
    const auto cyclesBefore = processCycles();
    const auto clockBefore = __rdtsc();

    if (! client.start (juce::StringArray { self, "--client", name, juce::String (frames), juce::String (packets), juce::String (busyCores) }, 0)
        || ! test::pumpUntil ([&] { return ! client.isRunning(); }, seconds * 1000 + 20000) || client.getExitCode() != 0)
    {
        client.kill();
        std::cout << "The measurement failed.\n";
        return;
    }

    const auto cpu = (processCycles() - cyclesBefore) / static_cast<double> (__rdtsc() - clockBefore);
    host.stop();
    const auto microseconds = 1.0e6 / ticksPerSecond();
    std::vector<double> replies, callbacks, gaps;
    auto lost = 0, tooSlow = 0;

    for (int packet = 0; packet < packets; ++packet)
    {
        const auto called = log->called[packet];
        const auto next = juce::jmin (packet + 1, packets - 1);
        const auto missed = ! log->hostWasBusy[packet] && log->hostWasBusy[next];
        lost += log->hostWasBusy[packet] || missed ? 1 : 0;
        callbacks.push_back (static_cast<double> (log->returned[packet] - called) * microseconds);
        if (log->answered[packet] != 0)
        {
            // Counted apart from the losses: a client that has overslept calls again too soon for any host.
            replies.push_back (static_cast<double> (log->answered[packet] - called) * microseconds * 0.001);
            tooSlow += replies.back() > packetMs ? 1 : 0;
        }
        if (packet > 0)
            gaps.push_back (static_cast<double> (called - log->called[packet - 1]) * microseconds * 0.001);
    }

    std::cout << juce::String (packetMs, 2) << " ms, " << busyCores << " busy cores: " << packets
              << " packets, lost " << lost << ", replies longer than a packet " << tooSlow << ", wrong " << log->wrongReplies << "\n"
              << "    reply ms " << summary (std::move (replies), 3) << "   gap between calls ms " << summary (std::move (gaps), 3)
              << "\n    callback us " << summary (std::move (callbacks), 1) << "   host CPU " << juce::String (cpu * 100.0, 2) << " % of one core" << std::endl;
}

} // namespace

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const juce::StringArray arguments (argv + 1, argc - 1);

    if (arguments[0] == "--client")
        return arguments.size() == 5 ? runClient (arguments) : 1;

    const auto seconds = arguments.isEmpty() ? 10 : juce::jlimit (1, 600, arguments[0].getIntValue());
    const auto effectShare = arguments.size() < 2 ? 0.2 : juce::jlimit (0.0, 5.0, arguments[1].getDoubleValue() / 100.0);
    const auto cores = static_cast<int> (std::thread::hardware_concurrency());
    std::cout << "Median / 99.9 % / longest. The reply includes an effect of " << effectShare * 100.0 << " % of a packet.\n";

    for (const auto frames : { 480u, 128u })
        for (const auto busyCores : { 0, cores / 2, cores })
            if (busyCores < cores || arguments[2] == "full")
                measure (frames, busyCores, busyCores < cores ? seconds : 5, effectShare);

    return 0;
}
