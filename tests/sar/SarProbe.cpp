#include "SarReconnect.h"
#include "SarSignal.h"

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <propsys.h>
#include <wrl.h>

#include <chrono>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace
{
using namespace sar;
using Microsoft::WRL::ComPtr;

void require(HRESULT hr, const char* action)
{
    if (FAILED(hr))
    {
        std::fprintf(stderr, "%s: HRESULT 0x%08lX\n", action, static_cast<unsigned long>(hr));
        throw std::runtime_error("Windows audio operation failed");
    }
}

bool hasId(IMMDevice* device, std::wstring_view id)
{
    // SAR 0.14.0, section 7: the host's id, independent of the user-visible Windows name.
    constexpr PROPERTYKEY key{{0xf4b15b6f, 0x8c3f, 0x48b6, {0xa1, 0x15, 0x42, 0xfd, 0xe1, 0x9e, 0xf0, 0x5b}},
                              0};
    ComPtr<IPropertyStore> store;
    require(device->OpenPropertyStore(STGM_READ, &store), "Open endpoint properties");
    PROPVARIANT value{};
    require(store->GetValue(key, &value), "Read SAR endpoint id");
    const bool match = value.vt == VT_LPWSTR && value.pwszVal && id == value.pwszVal;
    PropVariantClear(&value);
    return match;
}

ComPtr<IMMDevice> findTestDevice(IMMDeviceEnumerator* devices, EDataFlow flow, const wchar_t* id)
{
    ComPtr<IMMDeviceCollection> active;
    require(devices->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &active), "Enumerate active endpoints");
    UINT count = 0;
    require(active->GetCount(&count), "Count endpoints");
    ComPtr<IMMDevice> result;
    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IMMDevice> device;
        require(active->Item(i, &device), "Get endpoint");
        if (!hasId(device.Get(), id))
            continue;
        if (result)
            throw std::runtime_error("Ambiguous SAR test id");
        result = device;
    }
    if (!result)
        throw std::runtime_error(flow == eRender ? "Missing SAR test playback"
                                                 : "Missing SAR test recording");
    for (auto role : {eConsole, eMultimedia, eCommunications})
    {
        ComPtr<IMMDevice> current;
        require(devices->GetDefaultAudioEndpoint(flow, role, &current), "Check Windows defaults");
        if (hasId(current.Get(), id))
            throw std::runtime_error("Test device is a Windows default; check audio settings");
    }
    return result;
}

std::wstring windowsId(IMMDevice* device)
{
    LPWSTR value = nullptr;
    require(device->GetId(&value), "Read Windows endpoint ID");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return value;
}

ComPtr<IAudioClient> open(IMMDevice* endpoint, bool capture, HANDLE wake = nullptr)
{
    ComPtr<IAudioClient> client;
    const auto hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(client.GetAddressOf()));
    if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
        throw InvalidatedActivation(capture ? "Activate recording: 0x88890004"
                                            : "Activate playback: 0x88890004");
    require(hr, capture ? "Activate recording" : "Activate playback");
    WAVEFORMATEX* mix = nullptr;
    require(client->GetMixFormat(&mix), "Read mix format");
    const bool supported = mix->nChannels == channels && mix->nSamplesPerSec == rate;
    CoTaskMemFree(mix);
    if (!supported)
        throw std::runtime_error("Expected a 48 kHz stereo mix format");
    WAVEFORMATEX pcm{WAVE_FORMAT_PCM, channels, rate, rate * frameBytes, frameBytes, 16, 0};
    DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_NOPERSIST;
    if (wake)
        flags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    require(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &pcm, nullptr),
            "Initialize shared PCM16 stream");
    if (wake)
        require(client->SetEventHandle(wake), "Set shared playback event");
    return client;
}

struct Defaults final
    : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                   IMMNotificationClient>
{
    std::atomic<bool> changed{false};
    STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override
    {
        changed = true;
        return S_OK;
    }
    STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    STDMETHODIMP OnDeviceAdded(LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

    void check() const
    {
        if (changed)
            throw std::runtime_error("Windows defaults changed, stopping test");
    }
};

struct Watch
{
    IMMDeviceEnumerator* devices;
    ComPtr<Defaults> callback = Microsoft::WRL::Make<Defaults>();
    explicit Watch(IMMDeviceEnumerator* enumerator)
        : devices(enumerator)
    {
        if (!callback)
            throw std::bad_alloc();
        require(devices->RegisterEndpointNotificationCallback(callback.Get()), "Watch defaults");
    }
    ~Watch() { devices->UnregisterEndpointNotificationCallback(callback.Get()); }
};

struct Probe
{
    Handle playbackReady;
    ComPtr<IMMDevice> output, input;
    std::vector<Frame> expected, recorded;
    std::optional<StressSignal> source, checker;
    std::optional<StressHistory> history;
    size_t number = 0;
    ComPtr<IAudioClient> playback, recording;
    ComPtr<IAudioRenderClient> writer;
    ComPtr<IAudioCaptureClient> reader;
    HANDLE gate = nullptr;
    bool held = false;
    UINT32 capacity = 0, captureCapacity = 0;
    Word queueLimit = UINT32_MAX;
    UINT32 minPadding = UINT32_MAX, maxPadding = 0, emptyWrites = 0;
    UINT32 lastPadding = 0;
    std::int64_t lastWriteUs = 0, lastReadUs = 0;
    CaptureStamp previous;
    size_t sent = 0;
    std::vector<Packet> writes, packets;

    static std::int64_t nowUs()
    {
        using namespace std::chrono;
        return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    }

    ~Probe()
    {
        mute();
        if (gate)
            CloseHandle(gate);
    }

    void prepare(IMMDeviceEnumerator* devices, size_t index, bool captureFirst, Word seconds, bool seven,
                 bool engine)
    {
        TestPair pair(index);
        if (engine)
        {
            const auto prefix = sessionPrefix();
            Handle change(OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"Rename").c_str()));
            if (!change && GetLastError() != ERROR_FILE_NOT_FOUND)
                throw std::runtime_error("Cannot check engine replacement stage");
            pair = TestPair::engine(prefix, stopRequested(change));
        }
        output = findTestDevice(devices, eRender, pair.playbackId.c_str());
        input = findTestDevice(devices, eCapture, pair.recordingId.c_str());
        number = index + 1;
        if (seconds == stressSeconds)
        {
            source.emplace(static_cast<Word>(index));
            checker.emplace(static_cast<Word>(index));
            history.emplace(*checker);
        }
        else
        {
            expected = pattern(captureFirst, index, seconds == continuousSeconds);
            if (seven)
                quietWindow(expected, index);
            recorded.reserve(expected.size() + 2 * rate);
            writes.reserve(expected.size() / periodFrames);
            packets.reserve((expected.size() + 2 * rate) / periodFrames);
        }
        gate = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, pair.gate.c_str());
        if (!gate)
            throw std::runtime_error("Test host unavailable");
    }

    void enable()
    {
        const auto status = WaitForSingleObject(gate, 100);
        held = status == WAIT_OBJECT_0 || status == WAIT_ABANDONED;
        if (status != WAIT_OBJECT_0)
            throw std::runtime_error("Cannot enable probe transfer");
    }

    void mute()
    {
        if (held)
            ReleaseMutex(gate);
        held = false;
    }

    void write(bool sendPattern)
    {
        UINT32 used = 0;
        require(playback->GetCurrentPadding(&used), "Playback padding");
        const auto frames = refill(capacity, used, queueLimit);
        if (!frames)
            return;
        const auto length = source ? StressSignal::length : expected.size();
        const auto count = sendPattern ? std::min<size_t>(frames, length - sent) : 0;
        BYTE* data = nullptr;
        require(writer->GetBuffer(frames, &data), "Get playback buffer");
        if (source)
            source->write(data, count);
        else if (count)
            std::memcpy(data, expected.data() + sent, count * frameBytes);
        std::memset(data + count * frameBytes, 0, (frames - count) * frameBytes);
        const auto submitted = nowUs();
        require(writer->ReleaseBuffer(frames, 0), "Release playback buffer");
        lastPadding = used;
        lastWriteUs = submitted;
        if (count)
        {
            minPadding = std::min(minPadding, used);
            maxPadding = std::max(maxPadding, used);
            emptyWrites += used == 0;
            if (!source)
                writes.push_back({sent, submitted});
        }
        sent += count;
    }

    void read()
    {
        for (;;)
        {
            BYTE* data = nullptr;
            DWORD flags = 0;
            UINT32 frames = 0;
            CaptureStamp stamp;
            const auto hr = reader->GetBuffer(&data, &frames, &flags, checker ? &stamp.position : nullptr,
                                              checker ? &stamp.qpc100ns : nullptr);
            if (hr == AUDCLNT_S_BUFFER_EMPTY)
                return;
            require(hr, "Get capture packet");
            if (checker)
            {
                const auto received = nowUs();
                stamp.frames = frames;
                stamp.valid = (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) == 0;
                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                const bool gap = (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0;
                const auto start = checker->position;
                history->remember(*checker);
                const bool valid = frames && frames <= captureCapacity && (silent || data);
                const auto error =
                    valid ? checker->packetError(silent ? nullptr : data, frames, gap) : "invalid_packet";
                Recovery recovery;
                if (error && valid && !silent)
                    recovery = history->diagnosePacket(start, checker->position, data, frames);
                require(reader->ReleaseBuffer(frames), "Release stress packet");
                if (error)
                {
                    std::fprintf(stderr,
                                 "Pair %zu error=%s frame=%u flags=%lu frames=%u received_us=%lld "
                                 "read_interval_us=%lld write_age_us=%lld last_padding=%u empty_writes=%u\n",
                                 number, error, checker->position, flags, frames, received,
                                 lastReadUs ? received - lastReadUs : -1,
                                 lastWriteUs ? received - lastWriteUs : -1, lastPadding, emptyWrites);
                    std::fprintf(stderr,
                                 "Pair %zu position_step=%s previous_frames=%u "
                                 "device_frame=%llu/%llu qpc_100ns=%llu/%llu valid=%d/%d\n",
                                 number, stamp.stepFrom(previous), previous.frames, previous.position,
                                 stamp.position, previous.qpc100ns, stamp.qpc100ns, previous.valid,
                                 stamp.valid);
                    if (recovery.found)
                        std::fprintf(stderr, "Pair %zu in_packet_source_offset_frames=%td\n", number,
                                     recovery.offset);
                    throw std::runtime_error("Stress check failed");
                }
                lastReadUs = received;
                previous = stamp;
                continue;
            }
            const auto start = recorded.size();
            if (!frames || frames > expected.size() + 2 * rate - start)
                throw std::runtime_error("Unexpected capture length");
            packets.push_back({start, nowUs(), (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0});
            recorded.resize(start + frames);
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                std::memcpy(recorded.data() + start, data, frames * frameBytes);
            require(reader->ReleaseBuffer(frames), "Release capture packet");
        }
    }

    void startStream(bool capture)
    {
        if (capture)
        {
            recording = open(input.Get(), true);
            require(recording->GetService(IID_PPV_ARGS(&reader)), "Get capture service");
            require(recording->GetBufferSize(&captureCapacity), "Capture buffer size");
            require(recording->Start(), "Start capture");
        }
        else
        {
            playback = open(output.Get(), false, playbackReady.get());
            require(playback->GetService(IID_PPV_ARGS(&writer)), "Get playback service");
            require(playback->GetBufferSize(&capacity), "Playback buffer size");
            write(false);
            require(playback->Start(), "Start playback");
        }
    }

    bool finish(size_t index)
    {
        require(playback->Stop(), "Stop playback");
        require(recording->Stop(), "Stop capture");
        if (checker)
        {
            const bool pass = sent == StressSignal::length && checker->position == StressSignal::length;
            std::printf(
                "Pair %zu stress %s: sent=%zu matched=%u padding_before_write=%u..%u empty_writes=%u\n",
                number, pass ? "PASS" : "FAIL", sent, checker->position, minPadding, maxPadding, emptyWrites);
            return pass;
        }
        const auto match = compare(expected, recorded);
        const auto end = match.start + expected.size();
        size_t gaps = 0;
        std::int64_t first = 0, last = 0, mismatch = 0;
        for (const auto& packet : packets)
        {
            if (packet.start >= end)
                break;
            if (packet.start <= match.start)
                first = packet.timeUs;
            last = packet.timeUs;
            if (packet.start <= match.start + match.frames && match.start + match.frames < recorded.size())
                mismatch = packet.timeUs;
            if (!packet.gap || packet.start < match.start)
                continue;
            if (++gaps <= 16)
                std::printf("Pair %zu gap frame=%zu received_us=%lld\n", index + 1,
                            packet.start - match.start, packet.timeUs);
        }
        std::printf("Pair %zu WASAPI_frames=%u/%u received_us=%lld..%lld gaps=%zu\n", index + 1, capacity,
                    captureCapacity, first, last, gaps);
        if (!writes.empty())
            std::printf("Pair %zu target_frames=%u padding_before_write=%u..%u empty_writes=%u\n", index + 1,
                        refill(capacity, 0, queueLimit), minPadding, maxPadding, emptyWrites);
        if (match.frames < expected.size())
        {
            std::printf("Pair %zu first_unmatched=%zu received_us=%lld\n", index + 1, match.frames, mismatch);
            if (expected.size() == rate * continuousSeconds)
            {
                const auto recovery = diagnose(expected, recorded, match);
                std::printf("Pair %zu quiet_frames=%zu aligned_again=%d source_offset_frames=%td\n",
                            index + 1, recovery.quiet, recovery.found, recovery.offset);
            }
        }
        const bool broken = gaps != 0;
        const bool pass = sent == expected.size() && match.frames == expected.size() && !broken;
        if (pass)
        {
            auto delays = transit(writes, packets, match);
            if (delays.empty())
                throw std::runtime_error("Invalid WASAPI timing data");
            const auto initial = delays.front(), finalUs = delays.back();
            std::sort(delays.begin(), delays.end());
            const auto n = delays.size();
            std::printf("Pair %zu submit_to_read_us blocks=%zu first=%lld last=%lld p50=%lld p95=%lld "
                        "max=%lld\n",
                        index + 1, n, initial, finalUs, delays[(n - 1) / 2], delays[(95 * n - 1) / 100],
                        delays.back());
        }
        std::printf("Pair %zu %s: sent=%zu captured=%zu matched=%zu gap_in_pattern=%d\n", index + 1,
                    pass ? "PASS" : "FAIL", sent, recorded.size(), match.frames, broken);
        return pass;
    }
};

using QueueLimits = std::array<Word, maxPairs>;
using EndpointIds = std::array<std::wstring, 2>;

enum class Group
{
    all,
    engine,
    shared,
    left,
    right,
    survivors,
    fourth
};

bool finishShared(std::span<Probe> clients, bool captureFirst, size_t side)
{
    bool pass = true;
    const bool sum = clients.size() == 1;
    const std::array signals{sharedPattern(captureFirst, 0), sharedPattern(captureFirst, 1)};
    for (size_t r = 0; r < clients.size(); ++r)
    {
        auto& receiver = clients[r];
        require(receiver.playback->Stop(), "Stop shared playback");
        require(receiver.recording->Stop(), "Stop shared capture");
        size_t first = SIZE_MAX, last = 0;
        std::printf("Shared writer=%zu sent=%zu empty_writes=%u\n", side + r + 1, receiver.sent,
                    receiver.emptyWrites);
        pass &= receiver.sent == rate && !receiver.emptyWrites;
        for (size_t w = 0; w < signals.size(); ++w)
        {
            MixLevels levels;
            const auto match =
                sharedMatch(w, signals[w], receiver.recorded, receiver.packets, sum ? &levels : nullptr);
            if (sum)
                std::printf("Mix reader=%zu writer=%zu first=%d mean=%d max_error=%d max_from_first=%d\n",
                            side + 1, w + 1, levels.first, levels.average, levels.maxError,
                            levels.maxFromFirst);
            first = std::min(first, match.start);
            last = std::max(last, match.start);
            std::printf("Shared reader=%zu writer=%zu start=%zu matched=%zu\n", side + r + 1, w + 1,
                        match.start, match.frames);
            pass &= match.frames == rate;
            if (sum && w == side && match.frames == rate)
            {
                auto delays = transit(receiver.writes, receiver.packets, match);
                if (delays.empty())
                    throw std::runtime_error("Invalid shared timing data");
                std::sort(delays.begin(), delays.end());
                const auto n = delays.size();
                std::printf("Mix writer=%zu queue_ms=%u padding=%u..%u blocks=%zu "
                            "p50_us=%lld p95_us=%lld max_us=%lld\n",
                            side + 1, receiver.queueLimit / periodFrames, receiver.minPadding,
                            receiver.maxPadding, n, delays[(n - 1) / 2], delays[(95 * n - 1) / 100],
                            delays.back());
            }
        }
        pass &= last - first <= rate / 10;
    }
    return pass;
}

void checkReconnect(std::stop_token stop, const Defaults& defaults, const QueueLimits& limits);

int run(IMMDeviceEnumerator* devices, size_t count, bool captureFirst, Word signalSeconds,
        const QueueLimits& limits, const Handle& stop, Group group = Group::all,
        EndpointIds* fourthIds = nullptr)
{
    using namespace std::chrono;
    std::printf("Testing %s first\n", captureFirst ? "recording" : "playback");
    std::optional<SharedReady> peer;
    if (group == Group::left || group == Group::right)
        peer.emplace(sessionPrefix(), group == Group::right, captureFirst);
    const bool shared = group == Group::shared || peer.has_value();
    const size_t side = group == Group::right ? 1 : 0;
    Watch watch(devices);
    Probe storage[maxPairs];
    std::span<Probe> probes(storage, count);
    std::atomic<bool> failed{false}, finished{false};
    std::jthread fourth;
    for (size_t i = 0; i < count; ++i)
    {
        size_t index = i;
        if (shared)
            index = 0;
        else if (group == Group::fourth)
            index = changingPair;
        else if (group == Group::survivors && i >= changingPair)
            ++index;
        probes[i].queueLimit = limits.at(index);
        probes[i].prepare(devices, index, captureFirst, signalSeconds,
                          count == maxPairs || group == Group::survivors, group == Group::engine);
        if (shared)
            probes[i].expected = sharedPattern(captureFirst, side + i, peer.has_value());
        if (peer)
        {
            probes[i].queueLimit = (captureFirst == (side == 0) ? 30u : 20u) * periodFrames;
            probes[i].playbackReady.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (!probes[i].playbackReady)
                throw std::runtime_error("Cannot create playback event");
        }
        if (group == Group::fourth)
        {
            const EndpointIds ids{windowsId(probes[i].output.Get()), windowsId(probes[i].input.Get())};
            if (!fourthIds || (!captureFirst && *fourthIds != ids))
                throw std::runtime_error("Fourth pair changed Windows IDs");
            if (captureFirst)
                *fourthIds = ids;
        }
    }
    for (const bool capture : {captureFirst, !captureFirst})
    {
        watch.callback->check();
        for (auto& probe : probes)
            probe.startStream(capture);
        const bool both = capture != captureFirst;
        if (both)
        {
            watch.callback->check();
            if (group == Group::fourth && !captureFirst)
                std::puts("Pair 4: both original Windows IDs active again");
            if (!shared)
                for (auto& probe : probes)
                    probe.enable();
            else if (!peer)
                probes.front().enable();
            if (peer)
                peer->announce();
        }
        auto start = steady_clock::now();
        const auto deadline = start + 500ms;
        bool waiting = both && peer.has_value();
        const auto duration = both ? seconds(signalSeconds + 1) : 250ms;
        while (steady_clock::now() - start < duration)
        {
            watch.callback->check();
            if (failed)
                throw std::runtime_error("Fourth pair verification failed");
            if (both && group == Group::survivors && !fourth.joinable() && steady_clock::now() - start >= 2s)
            {
                const auto verify = [&](std::stop_token token)
                {
                    try
                    {
                        checkReconnect(token, *watch.callback.Get(), limits);
                        finished = true;
                    }
                    catch (const std::exception& e)
                    {
                        std::fprintf(stderr, "SAR reconnect: %s\n", e.what());
                        failed = true;
                    }
                };
                fourth = std::jthread(verify);
            }
            if (waiting)
            {
                start = steady_clock::now();
                if (start >= deadline)
                    throw std::runtime_error("Shared client readiness timeout");
                waiting = !peer->ready();
                if (!waiting && !side)
                    probes.front().enable();
            }
            const auto send = both && !waiting && steady_clock::now() - start >= 250ms;
            for (auto& probe : probes)
            {
                if (probe.writer)
                    probe.write(send);
                if (probe.reader)
                    probe.read();
            }
            if (both && stopRequested(stop))
            {
                watch.callback->check();
                for (const auto& probe : probes)
                    std::printf("Pair %zu stress PARTIAL: sent=%zu matched=%u empty_writes=%u\n",
                                probe.number, probe.sent, probe.checker->position, probe.emptyWrites);
                if (std::fflush(stdout))
                    throw std::runtime_error("Cannot save partial probe statistics");
                return partialExit; // The destructors release the gates after the last verified packet.
            }
            if (peer && probes.front().writer)
            {
                if (WaitForSingleObject(probes.front().playbackReady.get(), 100) != WAIT_OBJECT_0)
                    throw std::runtime_error("Shared playback event timeout");
            }
            else
                Sleep(2);
        }
    }
    for (auto& probe : probes)
        probe.mute();
    watch.callback->check();
    if (shared)
        return finishShared(probes, captureFirst, side) ? 0 : 1;
    if (group == Group::survivors && !finished)
        throw std::runtime_error("Reconnect incomplete during continuous signal");
    bool pass = true;
    for (auto& probe : probes)
        pass &= probe.finish(probe.number - 1);
    return pass ? 0 : 1;
}

// Keep enumeration, device activation and the two short signals off the six clients' thread.
void checkReconnect(std::stop_token stop, const Defaults& defaults, const QueueLimits& limits)
{
    using namespace std::chrono;
    require(CoInitializeEx(nullptr, COINIT_MULTITHREADED), "Initialize reconnect worker");
    struct Apartment
    {
        ~Apartment() { CoUninitialize(); }
    } apartment;
    const ReconnectEvents commands(sessionPrefix(), false);
    ComPtr<IMMDeviceEnumerator> devices;
    require(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)),
            "Open reconnect enumerator");
    const auto check = [&]
    {
        defaults.check();
        if (stop.stop_requested())
            throw std::runtime_error("Reconnect cancelled");
    };
    check();
    EndpointIds original;
    if (run(devices.Get(), 1, true, 1, limits, {}, Group::fourth, &original))
        throw std::runtime_error("Fourth pair failed before removal");
    const auto waitForEndpoints = [&](bool active)
    {
        const auto started = steady_clock::now();
        EndpointReadiness readiness;
        for (;;)
        {
            check();
            if (steady_clock::now() - started >= 8s)
                throw std::runtime_error("Windows did not change both original endpoints in time");
            bool ready = true;
            for (const auto& id : original)
            {
                ComPtr<IMMDevice> device;
                DWORD state = DEVICE_STATE_NOTPRESENT;
                const auto hr = devices->GetDevice(id.c_str(), &device);
                if (hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                {
                    require(hr, "Find original Windows endpoint");
                    require(device->GetState(&state), "Read reconnect endpoint state");
                }
                const DWORD expected = active ? DEVICE_STATE_ACTIVE : DEVICE_STATE_NOTPRESENT;
                ready &= state == expected;
            }
            if (active && !ready && readiness.tracking)
                std::puts("Pair 4: lost an active endpoint during stabilization");
            if (active ? readiness.ready(ready, GetTickCount64()) : ready)
                break;
            Sleep(25);
        }
        std::printf("Pair 4: waited %lld ms for %s\n",
                    duration_cast<milliseconds>(steady_clock::now() - started).count(),
                    active ? "stable activation" : "removal");
    };
    check();
    if (!SetEvent(commands.remove.get()))
        throw std::runtime_error("Cannot request SAR pair removal");
    waitForEndpoints(false);
    std::puts("Pair 4: both original Windows IDs absent");
    check();
    if (!SetEvent(commands.restore.get()))
        throw std::runtime_error("Cannot request SAR pair recreation");
    const auto attempt = [&]
    {
        waitForEndpoints(true);
        check();
        if (run(devices.Get(), 1, false, 1, limits, {}, Group::fourth, &original))
            throw std::runtime_error("Fourth pair failed after reconnect");
    };
    verifyRestored(attempt,
                   [](const char* reason, unsigned delay)
                   {
                       std::printf("Pair 4: %s; retry in %u ms\n", reason, delay);
                       Sleep(delay);
                   });
}
} // namespace

int main(int argc, char** argv)
{
    const std::string_view mode = argc == 2 ? argv[1] : "";
    QueueLimits limits;
    limits.fill(UINT32_MAX);
    const bool stress = mode == "--stress-seven-test-pairs-30min";
    const bool engine = mode == "--verify-engine-pair";
    if ((stress || engine) && !GetEnvironmentVariableW(L"VSTC_SAR_SESSION", nullptr, 0))
    {
        std::puts("No devices opened. This run requires a supervisor.");
        return 2;
    }
    const bool reconnect = mode == "--verify-seven-test-pairs-reconnect";
    const bool left = mode == "--verify-shared-left", right = mode == "--verify-shared-right";
    const bool shared = mode == "--verify-shared-test-pair" || left || right;
    const bool seven = mode == "--verify-seven-test-pairs" || stress || reconnect;
    const bool compare = mode == "--compare-queues-two-test-pairs";
    const bool shorter = mode == "--short-queues-two-test-pairs";
    if (seven || shared || engine)
        limits.fill(30 * periodFrames);
    else if (compare)
        limits[1] = 30 * periodFrames;
    else if (shorter)
        limits = {30 * periodFrames, 20 * periodFrames};
    const bool continuous = seven || compare || shorter || mode == "--continuous-two-test-pairs";
    const bool single = mode == "--verify-test-pair" || engine || left || right;
    if (!single && mode != "--verify-two-test-pairs" && !continuous && !shared)
    {
        std::puts("No devices opened. --verify-test-pair requires the temporary SAR test pair.");
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        return 1;
    int result = 1;
    try
    {
        if (engine)
        {
            Handle safe(OpenEventW(SYNCHRONIZE, FALSE, (sessionPrefix() + L"Safe").c_str()));
            if (!safe || WaitForSingleObject(safe.get(), 0) != WAIT_OBJECT_0)
                throw std::runtime_error("Missing engine clearance");
        }
        if (reconnect)
            ReconnectEvents{sessionPrefix(), false};
        const auto stop = stress ? openStop(sessionPrefix()) : Handle{};
        if (stopRequested(stop))
        {
            std::puts("No devices opened. Stress run stopped before discovery.");
            CoUninitialize();
            return partialExit;
        }
        ComPtr<IMMDeviceEnumerator> devices;
        require(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices)),
                "Open Windows endpoint enumerator");
        const size_t count = seven ? maxPairs : single ? 1 : 2;
        const auto seconds = stress ? stressSeconds : continuous ? continuousSeconds : 1;
        const auto group = engine   ? Group::engine
                           : left   ? Group::left
                           : right  ? Group::right
                           : shared ? Group::shared
                                    : Group::all;
        if (reconnect)
            result = run(devices.Get(), count - 1, true, seconds, limits, stop, Group::survivors);
        else
            result = run(devices.Get(), count, true, seconds, limits, stop, group);
        if (!continuous)
            result |= run(devices.Get(), count, false, 1, limits, stop, group);
    }
    catch (const std::exception& e)
    {
        result = 1;
        std::fprintf(stderr, "SAR probe: %s\n", e.what());
    }
    CoUninitialize();
    return result;
}
