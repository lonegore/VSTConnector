#include "audio/CableEngine.h"
#include "audio/ApplicationSink.h"
#include "audio/CablePcm.h"
#include "audio/CableRepeats.h"
#include "audio/CableLatency.h"
#include "audio/ProfileRecovery.h"
#include "audio/CableProcessing.h"
#include "audio/CableDefaults.h"
#include "audio/CableGate.h"
#include "audio/SarDriver.h"
#include "audio/Wasapi.h"
#include "audio/CableProperties.h"
#include "audio/CableInsert.h"
#include "app/AppPaths.h"
#include "app/Log.h"
#include "app/StartupEntry.h"

#include <chrono>
#include <condition_variable>
#include <thread>
#include <avrt.h>
#include <initguid.h>
#include <devpkey.h>

namespace
{
using wasapi::ComPtr;
using State = CableEngine::State;
using namespace std::chrono;

// Only this driver build has been checked against the shared-memory ABI.
juce::String readDriverVersion (const std::wstring& path)
{
    DEVPROPTYPE type {};
    wchar_t instance[MAX_DEVICE_ID_LEN] {}, version[64] {};
    ULONG bytes = sizeof (instance);
    DEVINST node {};
    if (path.empty() || CM_Get_Device_Interface_PropertyW (path.c_str(), &DEVPKEY_Device_InstanceId, &type,
            reinterpret_cast<BYTE*> (instance), &bytes, 0) != CR_SUCCESS || type != DEVPROP_TYPE_STRING
        || CM_Locate_DevNodeW (&node, instance, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return {};
    bytes = sizeof (version);
    return CM_Get_DevNode_PropertyW (node, &DEVPKEY_Device_DriverVersion, &type,
               reinterpret_cast<BYTE*> (version), &bytes, 0) == CR_SUCCESS
           && type == DEVPROP_TYPE_STRING ? juce::String (version) : juce::String();
}

bool supportedDriver (const std::wstring& path) { return readDriverVersion (path) == CableEngine::driverBuild; }

// Invalidate the check immediately, even while the worker is in a driver call.
struct Watch final : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient>
{
    std::atomic<unsigned> defaults { 1 };
    std::atomic<bool> changed { true };
    std::mutex guard;
    std::vector<std::shared_ptr<cableService::Link>> links;
    void invalidate()
    {
        const std::lock_guard lock (guard);
        ++defaults;
        changed = true;
        for (auto& link : links)
            link->data->checked = 0;
    }
    STDMETHODIMP OnDefaultDeviceChanged (EDataFlow, ERole, LPCWSTR) override { invalidate(); return S_OK; }
    STDMETHODIMP OnDeviceStateChanged (LPCWSTR, DWORD) override { changed = true; return S_OK; }
    STDMETHODIMP OnDeviceAdded (LPCWSTR) override { changed = true; return S_OK; }
    STDMETHODIMP OnDeviceRemoved (LPCWSTR) override { changed = true; return S_OK; }
    STDMETHODIMP OnPropertyValueChanged (LPCWSTR, const PROPERTYKEY key) override
    {
        if (IsEqualPropertyKey (key, wasapi::sarIdentityKey))
        {
            invalidate();
        }
        if (IsEqualPropertyKey (key, cableProperties::listen) || IsEqualPropertyKey (key, PKEY_Device_DeviceDesc))
            changed = true;
        return S_OK;
    }
};

struct Devices
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<Watch> watch = Microsoft::WRL::Make<Watch>();
    bool watching = false;

    explicit Devices (bool simulate)
    {
        if (! simulate && watch && SUCCEEDED (wasapi::createEnumerator (enumerator)))
            watching = SUCCEEDED (enumerator->RegisterEndpointNotificationCallback (watch.Get()));
    }

    ~Devices()
    {
        if (watching)
            enumerator->UnregisterEndpointNotificationCallback (watch.Get());
    }

    static std::optional<juce::String> identity (IMMDevice& device)
    {
        ComPtr<IPropertyStore> store;
        if (FAILED (device.OpenPropertyStore (STGM_READ, &store)))
            return {};
        return wasapi::sarId (*store.Get());
    }

    CableDefaults restore;
    CableDefaults::Scan current;
    juce::StringArray defaults;
    struct End { juce::String identity, windowsId; ComPtr<IMMDevice> device; EDataFlow flow; };
    std::vector<End> ends;

    juce::String readRole (size_t index) const
    {
        ComPtr<IMMDevice> device;
        if (FAILED (enumerator->GetDefaultAudioEndpoint (index < 3 ? eRender : eCapture,
                                                         static_cast<ERole> (index % 3), &device)))
            return {};
        return wasapi::readId (*device.Get());
    }

    bool scan()
    {
        current = {};
        defaults.clear();
        ends.clear();
        for (auto flow : { eRender, eCapture })
        {
            // Compare Windows IDs first. The SAR property can still be missing on newly published endpoints.
            const size_t first = flow == eRender ? 0 : 3;
            for (size_t i = first; i < first + 3; ++i)
            {
                current.windows[i] = readRole (i);
                if (current.windows[i].isEmpty())
                    return false;
            }
            auto& active = current.active[first / 3];
            ComPtr<IMMDeviceCollection> devices;
            UINT count = 0;
            if (FAILED (enumerator->EnumAudioEndpoints (flow, DEVICE_STATE_ACTIVE, &devices)) || FAILED (devices->GetCount (&count)))
                return false;
            for (UINT i = 0; i < count; ++i)
            {
                ComPtr<IMMDevice> device;
                if (FAILED (devices->Item (i, &device)))
                    return false;
                const auto id = wasapi::readId (*device.Get());
                if (id.isEmpty())
                    return false;
                const auto sarId = identity (*device.Get());
                if (! sarId)
                    return false;
                active.add (id);
                if (sarId->isNotEmpty())
                {
                    current.identities.add (*sarId);
                    ends.push_back ({ *sarId, id, device, flow });
                }
                for (size_t role = first; role < first + 3; ++role)
                    if (current.windows[role].equalsIgnoreCase (id))
                        current.sar[role] = *sarId;
            }
            for (size_t i = first; i < first + 3; ++i)
            {
                if (! active.contains (current.windows[i], true))
                    return false;
                defaults.add (current.sar[i]);
            }
        }
        return true;
    }

    bool safeDestination (const juce::String& target) const
    {
        const auto id = target.isEmpty() ? readRole (1) : target;
        if (! current.active[0].contains (id, true))
            return false;
        ComPtr<IMMDevice> output;
        return SUCCEEDED (enumerator->GetDevice (id.toWideCharPointer(), &output))
            && identity (*output.Get()) == juce::String();
    }

    bool restoreDefaults()
    {
        auto policy = wasapi::audioPolicy();
        return restore.restore (current, steady_clock::now(), [this] (size_t i) { return readRole (i); },
            [&] (size_t i, const juce::String& target)
            {
                // A failed write is handled like any other remaining default by CableGate.
                if (policy)
                    policy->SetDefaultEndpoint (target.toWideCharPointer(), static_cast<ERole> (i % 3));
            });
    }
};

// Opt-in only. A silent shared render stream supplies paired device/QPC readings.
// Never read or record any of the user's audio here.
struct Reference
{
    juce::String id;
    ComPtr<IAudioClient3> client;
    ComPtr<IAudioRenderClient> render;
    ComPtr<IAudioClock> clock;
    UINT64 frequency = 0;
    UINT32 capacity = 0;
    sar::ClockReference estimate;
    ULONGLONG attempted = 0;

    int read (const juce::String& target)
    {
        if (target != id)
        {
            *this = {};
            id = target;
        }
        if (! client)
        {
            if (attempted && GetTickCount64() < attempted + 5000)
                return 1000;
            attempted = GetTickCount64();
            wasapi::MixFormat format;
            if (FAILED (wasapi::activateClient (target, client)) || wasapi::getMixFormat (*client.Get(), format).failed()
                || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
                                              10000000, 0, format.get(), nullptr))
                || FAILED (client->GetBufferSize (&capacity))
                || FAILED (client->GetService (IID_PPV_ARGS (&render)))
                || FAILED (client->GetService (IID_PPV_ARGS (&clock)))
                || FAILED (clock->GetFrequency (&frequency)) || ! fill() || FAILED (client->Start()))
                return disconnect();
        }
        UINT64 position {}, timestamp {};
        if (! fill())
            return disconnect();
        const auto hr = clock->GetPosition (&position, &timestamp);
        if (FAILED (hr))
            return disconnect();
        if (hr != S_OK || ! timestamp)
            return 1000;
        return estimate.measure (position, timestamp, frequency);
    }
    bool fill()
    {
        UINT32 used {};
        BYTE* data {};
        if (FAILED (client->GetCurrentPadding (&used)) || used > capacity)
            return false;
        const auto free = capacity - used;
        return ! free || (SUCCEEDED (render->GetBuffer (free, &data)) && SUCCEEDED (render->ReleaseBuffer (free, AUDCLNT_BUFFERFLAGS_SILENT)));
    }
    int disconnect()
    {
        clock.Reset();
        render.Reset();
        client.Reset();
        estimate = {};
        return 1000;
    }
};

struct Pair
{
    VirtualCable cable;
    int instance;
    sar::Handle device;
    std::unique_ptr<sar::Section, decltype (&UnmapViewOfFile)> model { nullptr, UnmapViewOfFile };
    sar::Section* section = nullptr;
    std::optional<sar::Events> events;
    CableGate gate;
    float inputPeak = 0, peak = 0;
    sar::CableMix mix;
    CableEngine::Diagnostics stats;
    apo::CaptureBridge::Packets packets;
    sar::FrameClock phase;
    float leftPeak = 0, rightPeak = 0;
    int clippedChannels = 0;
    bool playback = false, recording = false;
    juce::String renderId;
    std::shared_ptr<CableInsert> insert;
    std::unique_ptr<sar::BlockSender> profileSender;
    std::shared_ptr<cableService::Link> link;
    std::optional<Reference> reference;
    std::unique_ptr<sar::CableProcessing> processing, previousProcessing;
    unsigned fadeRemaining = 0;
    sar::Word lastSource = 0, lastSink = 0;
    sar::RepeatCounter repeats;
    const ULONGLONG created = GetTickCount64();

    void bind (const CableEngine::Outputs& outputs)
    {
        std::shared_ptr<CableInsert> next;
        for (const auto& [id, route] : outputs)
            if ((cable.range.selected().count <= 2 || cable.downmix) && renderId.equalsIgnoreCase (id))
            {
                next = route;
                break;
            }
        if (next != insert)
        {
            if (next)
                next->reset();
            insert = std::move (next);
        }
    }
    bool checkLabel = true, configureListen = true;
    std::atomic<int> listening { -1 };
    std::atomic<bool> listenFailed { false }, nameMismatch { false };

    Pair (VirtualCable value, int number) : cable (std::move (value)), instance (number),
        profileSender (number && cable.isolatedProfile.isNotEmpty() ? std::make_unique<sar::BlockSender>() : nullptr),
        processing (number ? sar::CableProcessing::make (cable.range.selected(), cable.processing) : nullptr),
        repeats (number ? cable.range.selected().hz : 0, cable.range.selected().stride())
    {
        updateMix (cable.mix, 0);
    }

    void updateMix (sar::Mix value, unsigned ramp)
    {
        cable.mix = value;
        if (cable.range.selected().count != 2)
        {
            value.balance = 0;
            value.mode = sar::Mix::stereo;
        }
        mix.set (value, ramp);
    }

    void settings (const Devices& devices, unsigned version)
    {
        if (! gate.allows (version) || version != devices.watch->defaults)
            return;
        bool mismatch = false;
        const auto ids = cable.endpoints().value();
        for (auto flow : { eRender, eCapture })
        {
            const juce::String id (flow == eRender ? ids.playback.id : ids.recording.id);
            const auto found = std::find_if (devices.ends.begin(), devices.ends.end(), [&] (const auto& end)
            {
                return end.flow == flow && end.identity.equalsIgnoreCase (id);
            });
            ComPtr<IPropertyStore> store;
            if (found == devices.ends.end() || FAILED (found->device->OpenPropertyStore (STGM_READ, &store)))
                return;
            const auto label = cableProperties::stringValue (*store.Get(), PKEY_Device_DeviceDesc);
            if (label && *label != cable.name)
            {
                ComPtr<IPropertyStore> writer;
                if (! checkLabel || ! cableProperties::genericLabel (*label)
                    || FAILED (found->device->OpenPropertyStore (STGM_READWRITE, &writer))
                    || ! cableProperties::repairLabel (*writer.Get(), id, cable.name))
                    mismatch = true;
            }
            if (flow != eCapture)
            {
                ComPtr<IPropertyStore> writer;
                if (checkLabel && SUCCEEDED (found->device->OpenPropertyStore (STGM_READWRITE, &writer)))
                    cableProperties::useLineIcon (*writer.Get(), id);
                continue;
            }
            listening = cableProperties::listening (*store.Get());
            if (link)
            {
                int measured = 1000;
                if (cable.autoClock && listening == 1)
                {
                    if (const auto dest = cableProperties::stringValue (*store.Get(), cableProperties::target);
                        dest && devices.safeDestination (*dest))
                    {
                        if (! reference)
                            reference.emplace();
                        measured = reference->read (dest->isEmpty() ? devices.readRole (1) : *dest);
                    }
                    else
                        reference.reset();
                }
                else
                    reference.reset();
                link->data->drift = measured;
            }
            if (configureListen && cable.listen)
            {
                ComPtr<IPropertyStore> writer;
                const auto old = cableProperties::stringValue (*store.Get(), cableProperties::target);
                const auto target = cable.destination.isEmpty() ? old.value_or (juce::String())
                                  : cable.destination == "*" ? juce::String() : cable.destination;
                const bool route = *cable.listen && cable.destination.isNotEmpty() && old != target;
                const bool change = listening != static_cast<int> (*cable.listen);
                bool ok = ! change && ! route;
                if (! ok && listening >= 0 && version == devices.watch->defaults
                    && (! *cable.listen || (old && devices.safeDestination (target)))
                    && SUCCEEDED (found->device->OpenPropertyStore (STGM_READWRITE, &writer))
                    && wasapi::sarId (*writer.Get()) == id && version == devices.watch->defaults)
                {
                    ok = ! route || cableProperties::writeText (*writer.Get(), cableProperties::target, target);
                    if (ok && change)
                        ok = cableProperties::writeListen (*writer.Get(), id, *cable.listen);
                    if (! ok && route && cableProperties::stringValue (*writer.Get(), cableProperties::target) == target)
                        cableProperties::writeText (*writer.Get(), cableProperties::target, *old);
                    listening = cableProperties::listening (*writer.Get());
                }
                listenFailed = ! ok;
            }
            else if (cable.destination.isEmpty() && cable.listen && listening == static_cast<int> (*cable.listen))
                listenFailed = false;
        }
        nameMismatch = mismatch;
        checkLabel = configureListen = false;
    }

    void open (const std::optional<juce::String>& simulationPrefix, bool watching)
    {
        if (simulationPrefix)
        {
            // A test client can preload the playback ring and inspect capture after the engine exits.
            const auto name = *simulationPrefix + "SAR-" + cable.id;
            renderId = "{0.0.0.00000000}.{" + juce::Uuid (cable.id).toDashedString() + "}";
            sar::Handle mapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                     sizeof (sar::Section), name.toWideCharPointer()));
            if (! mapping)
                sar::fail ("Create simulated SAR mapping");
            model.reset (static_cast<sar::Section*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (sar::Section))));
            if (! model)
                sar::fail ("Map simulated SAR rings");
            section = model.get();
            listening = cable.listen.value_or (false);
            const auto format = cable.range.selected();
            const auto size = 2 * ((format.hz + 99) / 100) * format.stride();
            section->playback = { 1, 0, 0, 0, size, 2, format.count };
            section->recording = { 1, 0, 0, size > sar::cell ? 3 * sar::cell : sar::cell, size, 2, format.count };
            return;
        }
        if (! watching)
            throw std::runtime_error ("Cannot monitor Windows devices");
        const auto path = sar::controlPath();
        if (! supportedDriver (path))
            throw std::runtime_error ("Unsupported SAR driver");
        auto handle = sar::openControl (path);
        section = &sar::createPair (handle.get(), cable.endpoints().value(), cable.range.selected());
        events.emplace (handle.get());
        device = std::move (handle);
    }

    void process (unsigned version, sar::Word count, bool permitted)
    {
        if (gate.state == State::failed)
            return;
        if (events)
            events->poll();
        const auto format = cable.range.selected();
        const auto bytes = format.bytes();
        while (count--)
        {
            constexpr auto maxFrames = sar::FormatRange::rates.back() / 1000 + 1;
            std::array<std::byte, maxFrames * 8 * 4> block;
            const auto drift = cable.autoClock && link ? link->data->drift.load() : 1000;
            stats.tracking = drift >= -500 && drift <= 500;
            stats.correction = stats.tracking ? drift : cable.ppm;
            const auto frames = phase.next (format.hz, stats.correction);
            const auto now = GetTickCount64();
            const auto transfer = permitted && (link ? link->data->allows (now) : model || gate.allows (version));
            float before = 0, after = 0;
            const auto update = sar::transferPeriod (*section, transfer, block, frames, bytes, 1, format.count,
                [&] (const sar::Stream& source, const sar::Stream& sink)
            {
                const bool processEffects = insert && (format.count <= 2 || cable.downmix)
                    && insert->begin (format.hz, source.generation, sink.generation, static_cast<unsigned> (cable.bufferMs));
                auto* profile = link && profileSender ? &link->data->profile : nullptr;
                const auto token = profile ? profile->requested.load() : 0u;
                const auto blockFrames = format.framesPerBlock (static_cast<unsigned> (cable.bufferMs));
                const bool separate = token && ! processEffects && ! profile->bypass
                    && profile->accepts (token, cable.downmix || format.count <= 2 ? 2 : format.count, blockFrames)
                    && now < profile->heartbeat.load() + 750 && (! link->data->native || now > link->data->host.load() + 750);
                const bool silent = cable.requireEffects && ! separate && (link ? (! processEffects && ! link->data->native)
                    || ! link->data->processed || now > link->data->processed.load() + 150 : ! processEffects);
                stats.vst = processEffects || separate;
                if (profileSender && (! separate || lastSource != source.generation || lastSink != sink.generation))
                    profileSender->reset();
                const auto isolated = [&] (float* samples, unsigned width)
                {
                    profileSender->process (*profile, token, width, blockFrames,
                        samples, cable.requireEffects, packets, [&] { SetEvent (link->profileEvent.get()); });
                };
                stats.sourceFrames = source.size / (source.width * bytes);
                stats.sinkFrames = sink.size / (sink.width * bytes);
                stats.sourceChannels = source.width;
                stats.sinkChannels = sink.width;
                if (lastSource != source.generation || lastSink != sink.generation)
                {
                    if (lastSource)
                        ++stats.breaks;
                    else
                        leftPeak = rightPeak = 0; // Discard input-only peaks before collecting output statistics.
                    mix.settle();
                    if (processing)
                        processing->reset();
                    fadeRemaining = 0;
                    lastSource = source.generation;
                    lastSink = sink.generation;
                    repeats.reset();
                }
                stats.repeats += repeats.observe (block.data(), frames, bytes * source.width, format.hz);
                std::array<std::byte, maxFrames * 8 * 4> expanded;
                const auto* input = block.data();
                if (source.width < sink.width)
                {
                    std::memcpy (expanded.data(), input, frames * bytes * source.width);
                    input = expanded.data();
                }
                for (unsigned i = 0; i < frames; ++i)
                {
                    const auto* in = input + i * source.width * bytes;
                    if (format.count > 2)
                    {
                        // First copy the entire frame; the source and output can alias during remapping.
                        std::array<float, 8> bus {};
                        std::array<float, 8> inputs {};
                        for (unsigned ch = 0; ch < source.width; ++ch)
                        {
                            const float sample = sar::unpack (in + ch * bytes, bytes);
                            inputs[ch] = sample;
                            before = std::max (before, std::abs (sample));
                        }
                        for (unsigned ch = 0; ch < format.count; ++ch)
                        {
                            const auto from = static_cast<unsigned> (cable.channels[ch]);
                            if (cable.matrix)
                            {
                                for (unsigned j = 0; j < source.width; ++j)
                                    bus[ch] += inputs[j] * static_cast<float> ((*cable.matrix)[ch][j]);
                                bus[ch] *= 0.01f;
                            }
                            else if (from && from <= source.width)
                                bus[ch] = inputs[from - 1];
                        }
                        if (cable.downmix)
                        {
                            // Explicit FL FR C LFE BL BR SL SR layout; omit LFE, normalise coherent inputs.
                            const float norm = source.width <= 2 ? 1.0f : source.width <= 6 ? 0.41421356f : 0.32037724f;
                            auto l = (bus[0] + 0.70710678f * (bus[2] + bus[4] + bus[6])) * norm;
                            auto r = (bus[1] + 0.70710678f * (bus[2] + bus[5] + bus[7])) * norm;
                            if (processEffects)
                                insert->process (l, r, packets);
                            bus = { l, r };
                            if (separate) isolated (bus.data(), 2);
                            if (sink.width == 1) bus[0] = (bus[0] + bus[1]) * 0.5f;
                        }
                        else if (separate)
                            isolated (bus.data(), format.count);
                        float gain = 1, other = 1;
                        if (mix.active())
                            mix.process (gain, other);
                        if (silent)
                            gain = 0;
                        bool clipped = false;
                        for (unsigned ch = 0; ch < sink.width; ++ch)
                        {
                            const auto sample = bus[ch];
                            auto* out = block.data() + (i * sink.width + ch) * bytes;
                            if (gain != 1 || ch >= source.width || cable.downmix || separate || cable.matrix || cable.channels[ch] != static_cast<int> (ch + 1))
                                sar::pack (out, bytes, sample * gain);
                            else if (out != in + ch * bytes)
                                std::memcpy (out, in + ch * bytes, bytes);
                            if (std::abs (sample * gain) > 1)
                            {
                                clippedChannels |= 1 << ch;
                                clipped = true;
                            }
                            const auto level = std::abs (sar::unpack (out, bytes));
                            stats.levels[ch] = std::max (stats.levels[ch], level);
                            after = std::max (after, level);
                            if (ch == 0) leftPeak = std::max (leftPeak, level);
                            if (ch == 1) rightPeak = std::max (rightPeak, level);
                        }
                        stats.clipped += clipped;
                        continue;
                    }
                    auto left = sar::unpack (in, bytes);
                    auto right = source.width == 2 ? sar::unpack (in + bytes, bytes) : left;
                    before = std::max ({ before, std::abs (left), std::abs (right) });
                    if (processEffects)
                        insert->process (left, right, packets);
                    if (separate)
                    {
                        float samples[] { left, right };
                        isolated (samples, 2);
                        left = samples[0];
                        right = samples[1];
                    }
                    if (silent || processEffects || separate || processing || fadeRemaining || mix.active() || source.width != sink.width)
                    {
                        if (fadeRemaining)
                        {
                            auto oldLeft = left, oldRight = right;
                            if (previousProcessing)
                                previousProcessing->process (oldLeft, oldRight);
                            if (processing)
                                processing->process (left, right);
                            const auto blend = static_cast<float> (--fadeRemaining) / static_cast<float> (format.hz / 100);
                            left += blend * (oldLeft - left);
                            right += blend * (oldRight - right);
                        }
                        else if (processing)
                            processing->process (left, right);
                        if (mix.active())
                            mix.process (left, right);
                        if (silent)
                            left = right = 0;
                        if (sink.width == 1)
                            left = right = (left + right) * 0.5f;
                        const int mask = (std::abs (left) > 1 ? 1 : 0) | (std::abs (right) > 1 ? 2 : 0);
                        if (mask)
                        {
                            clippedChannels |= mask;
                            ++stats.clipped;
                        }
                        auto* out = block.data() + i * sink.width * bytes;
                        sar::pack (out, bytes, left);
                        if (sink.width == 2)
                            sar::pack (out + bytes, bytes, right);
                        left = sar::unpack (out, bytes);
                        right = sink.width == 2 ? sar::unpack (out + bytes, bytes) : left;
                        after = std::max ({ after, std::abs (left), std::abs (right) });
                    }
                    else
                        after = std::max (after, before); // Preserve every PCM bit on a direct route.
                    leftPeak = std::max (leftPeak, std::abs (left));
                    rightPeak = std::max (rightPeak, std::abs (right));
                }
                stats.left = std::max (stats.left, leftPeak);
                stats.right = std::max (stats.right, rightPeak);
            }, [&] (const sar::Stream& source)
            {
                // With no recording client, meter the source without starting VST or opening a listener.
                for (unsigned i = 0; i < frames; ++i)
                    for (unsigned ch = 0; ch < source.width; ++ch)
                    {
                        const auto level = std::abs (sar::unpack (block.data() + (i * source.width + ch) * bytes, bytes));
                        inputPeak = std::max (inputPeak, level);
                        if (ch == 0) leftPeak = std::max (leftPeak, level);
                        if (ch == 1 || source.width == 1) rightPeak = std::max (rightPeak, level);
                    }
            });
            playback = update.playback.advanced;
            recording = update.recording.advanced;
            if (! transfer || ! playback || ! recording)
            {
                if (lastSource)
                    ++stats.breaks;
                stats.sourceFrames = stats.sinkFrames = stats.sourceChannels = stats.sinkChannels = 0;
                stats.vst = false;
                lastSource = lastSink = 0;
                if (insert)
                    insert->reset();
            }
            if (events)
            {
                events->signal (0, update.playback);
                events->signal (1, update.recording);
            }
            else
                gate.state = State::simulated;
            if (recording && playback)
            {
                inputPeak = std::max (inputPeak, before);
                peak = std::max (peak, after);
            }
        }
    }
};
}

struct CableEngine::Worker
{
    Worker (std::optional<juce::String> prefix, std::function<bool()> check, juce::String owner = {})
        : simulationPrefix (std::move (prefix)), permit (std::move (check)), serviceOwner (std::move (owner)) {}
    const std::optional<juce::String> simulationPrefix;
    const std::function<bool()> permit;
    const juce::String serviceOwner;
    const ULONGLONG launched = GetTickCount64();
    std::mutex requests, audio;
    std::condition_variable_any wake;
    std::optional<CableStore::List> pending;
    juce::String retryListen;
    std::array<std::unique_ptr<Pair>, CableStore::limit> slots;
    CableEngine::Outputs outputs;
    Timing timing;
    CableOptions options;
    std::atomic<bool> failed { false };
    int serial = 0;
    std::jthread manager { [this] (std::stop_token stop)
    {
        try { run (stop); }
        catch (const std::exception&) { failed = true; }
    } };

    void run (std::stop_token stop)
    {
        wasapi::ComScope com (COINIT_MULTITHREADED);
        const bool service = serviceOwner.isNotEmpty();
        Devices devices (simulationPrefix.has_value() || service);
        if (! devices.watch)
            throw std::bad_alloc();
        std::jthread clock;
        auto nextScan = steady_clock::time_point::max();
        std::vector<std::pair<juce::String, steady_clock::time_point>> retiring;
        CableStore::List desired;
        auto retryAt = steady_clock::now();
        while (! stop.stop_requested())
        {
            std::unique_lock lock (requests);
            wake.wait_for (lock, stop, milliseconds (250), [&] { return pending.has_value(); });
            auto list = std::exchange (pending, std::nullopt);
            const auto retry = std::exchange (retryListen, juce::String());
            lock.unlock();
            if (stop.stop_requested())
                break;
            if (service && steady_clock::now() >= retryAt)
            {
                retryAt = steady_clock::now() + seconds (5);
                for (auto& pair : slots)
                    if (pair && pair->gate.state == State::failed)
                    {
                        std::unique_ptr<Pair> retired;
                        {
                            const std::lock_guard guard (audio);
                            retired = std::move (pair);
                        }
                        retiring.emplace_back (retired->cable.id, steady_clock::now() + seconds (1));
                    }
            }
            if (list)
            {
                desired = std::move (*list);
                // Only this thread changes the slots. Never open or close a control handle under the clock lock.
                for (auto& pair : slots)
                    if (pair)
                    {
                        const auto keep = std::find_if (desired.begin(), desired.end(), [&] (const auto& c) { return pair->cable.samePair (c); });
                        if (keep != desired.end())
                        {
                            if (keep->mix != pair->cable.mix)
                            {
                                const std::lock_guard guard (audio);
                                pair->updateMix (keep->mix, keep->range.selected().hz / 200);
                            }
                            if (keep->processing != pair->cable.processing)
                            {
                                const auto format = keep->range.selected();
                                auto next = sar::CableProcessing::make (format, keep->processing);
                                // Swap under the clock lock; release retired filters after unlocking.
                                const std::lock_guard guard (audio);
                                pair->previousProcessing.swap (pair->processing);
                                pair->processing.swap (next);
                                pair->fadeRemaining = format.hz / 100;
                                pair->cable.processing = keep->processing;
                            }
                            if (keep->range != pair->cable.range || keep->ppm != pair->cable.ppm
                                || keep->bufferMs != pair->cable.bufferMs || keep->channels != pair->cable.channels || keep->matrix != pair->cable.matrix
                                || keep->downmix != pair->cable.downmix || keep->autoClock != pair->cable.autoClock
                                 || keep->requireEffects != pair->cable.requireEffects || keep->isolatedProfile != pair->cable.isolatedProfile)
                            {
                                const bool resetSender = keep->bufferMs != pair->cable.bufferMs || keep->downmix != pair->cable.downmix
                                                      || keep->isolatedProfile != pair->cable.isolatedProfile;
                                auto sender = resetSender && keep->isolatedProfile.isNotEmpty() ? std::make_unique<sar::BlockSender>() : nullptr;
                                const std::lock_guard guard (audio);
                                pair->cable.range = keep->range;
                                if (resetSender) pair->profileSender.swap (sender);
                                pair->cable.isolatedProfile = keep->isolatedProfile;
                                pair->cable.ppm = keep->ppm;
                                pair->cable.bufferMs = keep->bufferMs;
                                pair->cable.channels = keep->channels;
                                pair->cable.matrix = keep->matrix;
                                pair->cable.downmix = keep->downmix;
                                pair->cable.autoClock = keep->autoClock;
                                pair->cable.requireEffects = keep->requireEffects;
                                if (pair->link)
                                    pair->link->data->strict = keep->requireEffects;
                            }
                            if (keep->listenRequested (pair->cable, retry))
                            {
                                const std::lock_guard guard (audio);
                                pair->cable.listen = keep->listen;
                                pair->cable.destination = keep->destination;
                                pair->configureListen = true;
                                pair->listenFailed = false;
                                if (simulationPrefix)
                                    pair->listening = keep->listen.value_or (false);
                            }
                            continue;
                        }
                        std::unique_ptr<Pair> retired;
                        {
                            const std::lock_guard guard (audio);
                            retired = std::move (pair);
                        }
                        retiring.emplace_back (retired->cable.id, steady_clock::now() + (service ? seconds (1) : seconds (8)));
                        devices.restore.closed (retired->cable.endpoints().value());
                    }
                std::erase_if (retiring, [&] (const auto& entry)
                {
                    return std::none_of (desired.begin(), desired.end(), [&] (const auto& c) { return c.id == entry.first; });
                });
                if (service && desired.empty())
                    clock = {};
            }
            const bool replacing = ! retiring.empty();
            bool valid = simulationPrefix.has_value();
            if (devices.watching && (devices.watch->changed.exchange (false) || list || replacing || steady_clock::now() >= nextScan))
            {
                auto version = devices.watch->defaults.load();
                valid = devices.scan();
                if (valid && devices.restore.pending() && version == devices.watch->defaults && devices.restoreDefaults())
                {
                    version = devices.watch->defaults.load();
                    valid = devices.scan();
                }
                valid = valid && version == devices.watch->defaults;
                const auto now = steady_clock::now();
                nextScan = valid ? steady_clock::time_point::max() : now + seconds (2);
                if (devices.restore.pending() && valid)
                    nextScan = now;
                for (const auto& pair : slots)
                    if (pair && pair->gate.state != State::failed)
                    {
                        const auto ids = pair->cable.endpoints().value();
                        const juce::String playbackId (ids.playback.id);
                        juce::String renderId;
                        if (valid)
                            for (const auto& end : devices.ends)
                                if (end.flow == eRender && end.identity.equalsIgnoreCase (playbackId))
                                    renderId = end.windowsId;
                        if (pair->renderId != renderId)
                        {
                            const std::lock_guard guard (audio);
                            pair->renderId = renderId;
                            pair->bind (outputs);
                        }
                        if (pair->gate.check (ids, devices.current.identities, devices.defaults, version, valid, now))
                            nextScan = now;
                        else if (pair->gate.state == State::starting)
                            nextScan = std::min (nextScan, now + seconds (2));
                        if (valid)
                            pair->settings (devices, version);
                    }
            }
            if (list || replacing)
            {
                for (const auto& cable : desired)
                {
                    if (stop.stop_requested())
                        break;
                    if (std::any_of (slots.begin(), slots.end(), [&] (const auto& pair) { return pair && pair->cable == cable; }))
                        continue;
                    auto removal = CableGate::Removal::complete;
                    const auto old = std::find_if (retiring.begin(), retiring.end(), [&] (const auto& entry) { return entry.first == cable.id; });
                    // Power can be turned back on while Windows still lists the previous pair,
                    // including after the last cable's worker was destroyed.
                    if (old == retiring.end() && devices.watching
                        && ! CableGate::absent (cable.endpoints().value(), devices.current.identities, valid))
                    {
                        retiring.emplace_back (cable.id, steady_clock::now() + seconds (8));
                        continue;
                    }
                    if (old != retiring.end())
                    {
                        if (service && steady_clock::now() < old->second)
                            continue;
                        if (! service)
                            removal = CableGate::removal (cable.endpoints().value(), devices.current.identities, valid, steady_clock::now(), old->second);
                        if (removal == CableGate::Removal::waiting)
                            continue;
                        retiring.erase (old);
                    }
                    auto added = std::make_unique<Pair> (cable, ++serial);
                    if (removal == CableGate::Removal::timedOut)
                        added->gate.state = State::failed;
                    else
                    {
                        try
                        {
                            if (service)
                            {
                                added->link = cableService::Link::open (cable, GetCurrentProcessId(), serviceOwner);
                                if (! added->link)
                                    throw std::runtime_error ("Unable to create cable mapping");
                                added->link->data->strict = cable.requireEffects;
                                added->insert = std::make_shared<CableInsert> (added->link);
                            }
                            added->open (simulationPrefix, service || devices.watching);
                            if (valid && devices.watching)
                                devices.restore.opened (cable.endpoints().value(), devices.current, steady_clock::now());
                        }
                        catch (const std::exception&) { added->gate.state = State::failed; }
                    }
                    const std::lock_guard guard (audio);
                    if (! service)
                        added->bind (outputs);
                    *std::find (slots.begin(), slots.end(), nullptr) = std::move (added);
                    nextScan = steady_clock::time_point::min();
                }
                if (! clock.joinable() && std::any_of (slots.begin(), slots.end(), [] (const auto& p) { return p && p->gate.state != State::failed; }))
                    clock = std::jthread ([this, &devices] (std::stop_token token)
                    {
                        try { pump (token, *devices.watch.Get()); }
                        catch (const std::exception&) { failed = true; }
                    });
            }
        }
    }

    struct Priority
    {
        HANDLE task = nullptr;
        int mode = 0;
        ~Priority() { set (0); }
        bool set (int value)
        {
            if (mode != value)
            {
                if (task)
                    AvRevertMmThreadCharacteristics (task);
                DWORD index = 0;
                mode = value;
                task = mode ? AvSetMmThreadCharacteristicsW (mode == 1 ? L"Audio" : L"Pro Audio", &index) : nullptr;
            }
            return ! mode || task;
        }
    };

    struct Resolution
    {
        using Set = LONG (NTAPI*) (ULONG, BOOLEAN, PULONG);
        juce::DynamicLibrary library { "ntdll.dll" };
        Set request = reinterpret_cast<Set> (library.getFunction ("NtSetTimerResolution"));
        int active = 0;
        ~Resolution() { set (0); }
        void set (int us)
        {
            ULONG actual {};
            if (active == 1000)
                timeEndPeriod (1);
            else if (active && request)
                request (static_cast<ULONG> (active * 10), FALSE, &actual);
            active = 0;
            if (us == 1000 ? timeBeginPeriod (1) == TIMERR_NOERROR
                           : us && request && request (static_cast<ULONG> (us * 10), TRUE, &actual) >= 0)
                active = us;
        }
    };

    void processGroup (unsigned first, unsigned step, const Watch& watch, unsigned due, bool permitted)
    {
        for (size_t i = first; i < slots.size(); i += step)
            if (const auto& pair = slots[i])
            {
                try { pair->process (watch.defaults, due, permitted); }
                catch (const std::exception&) { pair->gate.state = State::failed; }
            }
    }

    // The clock holds the audio lock until all disjoint groups have finished the tick.
    struct Helper
    {
        std::atomic<int> state { 0 };
        unsigned step = 0, due = 0;
        bool permitted = false, priorityFailed = false;
        int priority = 0;
        std::jthread thread;
        void signal (int value)
        {
            state.store (value);
            state.notify_one();
        }
        ~Helper() { signal (-1); }
        void start (Worker& owner, const Watch& watch, unsigned group)
        {
            thread = std::jthread ([this, &owner, &watch, group]
            {
                Priority registration;
                for (;;)
                {
                    state.wait (0);
                    if (state < 0)
                        return;
                    priorityFailed = ! registration.set (priority);
                    owner.processGroup (group, step, watch, due, permitted);
                    signal (0);
                }
            });
        }
    };

    void pump (std::stop_token stop, const Watch& watch)
    {
        Resolution resolution;
        Priority registration;
        std::array<Helper, 3> helpers;
        int requestedUs = -1;
        unsigned step = 1;
        sar::Handle timer;
        if (! simulationPrefix)
        {
            timer.reset (CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE));
            if (! timer)
                sar::fail ("SAR timer");
        }
        sar::Clock clock;
        clock.paced = true;
        auto origin = steady_clock::now();
        while (! stop.stop_requested())
        {
            const auto next = origin + microseconds (clock.nextUs (step));
            const auto remaining = duration_cast<nanoseconds> (next - steady_clock::now()).count();
            if (simulationPrefix)
                std::this_thread::sleep_until (next);
            else if (remaining > 0)
            {
                LARGE_INTEGER due {};
                due.QuadPart = -((remaining + 99) / 100);
                if (! SetWaitableTimer (timer.get(), &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject (timer.get(), 2000) != WAIT_OBJECT_0)
                    sar::fail ("Wait for SAR timer");
            }
            const auto start = steady_clock::now();
            const auto us = duration_cast<microseconds> (start - origin).count();
            if (us > 4000000000LL)
            {
                origin = steady_clock::now();
                clock = {};
                clock.paced = true;
                const std::lock_guard guard (audio);
                ++timing.skipped;
                continue;
            }
            const auto now = static_cast<sar::Word> (us);
            const auto interval = now - clock.lastUs;
            const auto before = clock.probe;
            const auto due = clock.due (now, true, clock.lastUs, now, step);
            if (clock.rebase())
                origin += hours (1);
            const bool permitted = ! permit || permit();
            const std::lock_guard guard (audio);
            if (serviceOwner.isNotEmpty())
            {
                timing.servicePid = GetCurrentProcessId();
                timing.uptimeMs = static_cast<juce::int64> (GetTickCount64() - launched);
                if (! timing.startupMs)
                    timing.startupMs = static_cast<unsigned> (timing.uptimeMs + 1);
            }
            timing.skipped += clock.probe.skipped - before.skipped;
            timing.catchUps += clock.probe.catchUps - before.catchUps;
            timing.longestUs = std::max (timing.longestUs, interval);
            if (! simulationPrefix && requestedUs != options.timerUs)
            {
                requestedUs = options.timerUs;
                resolution.set (requestedUs);
                timing.timerRequested = resolution.active != 0;
            }
            step = static_cast<unsigned> (options.interval);
            const int priority = simulationPrefix ? 0 : options.priority;
            timing.priorityFailed = ! registration.set (priority);
            const auto groups = static_cast<unsigned> (options.workers);
            for (unsigned i = 1; i < groups; ++i)
                if (! helpers[i - 1].thread.joinable())
                    helpers[i - 1].start (*this, watch, i);
            for (unsigned i = groups; i <= helpers.size(); ++i)
                if (auto& h = helpers[i - 1]; h.thread.joinable())
                {
                    h.signal (-1);
                    h.thread.join();
                    h.state = 0;
                }
            timing.workers = groups;
            for (unsigned i = 1; i < groups; ++i)
            {
                auto& h = helpers[i - 1];
                h.step = groups;
                h.due = due;
                h.permitted = permitted;
                h.priority = priority;
                h.signal (1);
            }
            processGroup (0, groups, watch, due, permitted);
            for (unsigned i = 1; i < groups; ++i)
            {
                auto& h = helpers[i - 1];
                h.state.wait (1);
                timing.priorityFailed |= h.priorityFailed;
            }
            if (serviceOwner.isNotEmpty())
                publish();
            timing.workUs = std::max (timing.workUs, static_cast<unsigned> (duration_cast<microseconds> (steady_clock::now() - start).count()));
        }
    }

    void publish()
    {
        const auto now = GetTickCount64();
        for (auto& pair : slots)
            if (pair && pair->link)
            {
                auto& p = *pair;
                auto& data = *p.link->data;
                if (now - data.clock.load() < 15 || ! data.lock (static_cast<DWORD> (now)))
                    continue;
                if (data.resetClock.exchange (false))
                    timing.skipped = timing.longestUs = timing.workUs = timing.catchUps = 0;
                auto& s = data.snapshot;
                if (data.reset.exchange (false))
                {
                    p.stats.clipped = p.stats.breaks = p.stats.repeats = 0;
                    p.repeats.reset();
                    p.stats.left = p.stats.right = 0;
                    data.maxLoad = 0;
                    data.profile.maximum = 0;
                    p.packets = {};
                    s = {};
                }
                s.instance = p.instance;
                s.failed = p.gate.state == State::failed;
                s.playback = p.playback;
                s.recording = p.recording;
                const auto peaks = s.stats.levels;
                s.stats = p.stats;
                p.stats.levels.fill (0);
                for (size_t i = 0; i < peaks.size(); ++i)
                    s.stats.levels[i] = std::max (peaks[i], s.stats.levels[i]);
                s.stats.ageMs = static_cast<juce::int64> (now - p.created);
                s.stats.busy = static_cast<juce::int64> (p.packets.busy);
                s.stats.late = static_cast<juce::int64> (p.packets.late);
                s.timing = timing;
                s.input = std::max (s.input, std::exchange (p.inputPeak, 0.0f));
                s.output = std::max (s.output, std::exchange (p.peak, 0.0f));
                s.left = std::max (s.left, std::exchange (p.leftPeak, 0.0f));
                s.right = std::max (s.right, std::exchange (p.rightPeak, 0.0f));
                s.clipped |= std::exchange (p.clippedChannels, 0);
                data.clock = now;
                data.writing = 0;
            }
    }
};

struct CableEngine::Remote
{
    struct Processor
    {
        std::shared_ptr<cableService::Link> link;
        sar::Handle child;
        UsageSampler sampler;
        bool running() const { return child && WaitForSingleObject (child.get(), 0) != WAIT_OBJECT_0; }
        unsigned session = 0;
        ULONGLONG started = GetTickCount64();
        int status = 1;
        ~Processor()
        {
            if (link && session && link->data->profile.requested == session)
                link->data->profile.requested = 0;
        }
    };
    struct Entry
    {
        VirtualCable cable;
        std::shared_ptr<cableService::Link> link;
        cableService::Snapshot last;
        bool retry = false;
        std::unique_ptr<Processor> processor;
        sar::ProfileRecovery recovery;
    };
    std::vector<Entry> entries;
    Outputs outputs;
    Timing timing;
    bool bypass = true;
    DWORD pid = 0;
    ULONGLONG next = 0;
    void supervise (Entry& e, ULONGLONG now)
    {
        if (e.processor && e.processor->link != e.link)
        {
            e.processor.reset();
            e.recovery = {};
        }
        if (! e.link || e.cable.isolatedProfile.isEmpty()) return;
        auto& block = e.link->data->profile;
        block.bypass = bypass;
        if (std::ranges::any_of (outputs, [&] (const auto& pair) { return pair.first.equalsIgnoreCase (e.cable.id); }))
        {
            e.processor.reset();
            e.recovery = {};
            return;
        }
        if (e.processor && e.processor->status < 0
            && e.recovery.restart (now, ! bypass && ! e.processor->running()))
            e.processor.reset();
        if (! e.processor && ! bypass)
        {
            e.processor = std::make_unique<Processor>();
            auto& p = *e.processor;
            p.link = e.link;
            p.session = static_cast<unsigned> (juce::Random::getSystemRandom().nextInt()) | 1u;
            block.requested = p.session;
            block.ready = 0;
            block.maximum = block.load = 0;
            block.heartbeat = 0;
            const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
            const auto path = exe.getFullPathName();
            const juce::StringArray args { path.quoted(), cableService::processor, juce::String (GetCurrentProcessId()),
                                           e.cable.id, juce::String (p.session), e.cable.isolatedProfile };
            std::wstring command (args.joinIntoString (" ").toWideCharPointer());
            STARTUPINFOW startup {};
            startup.cb = sizeof (startup);
            PROCESS_INFORMATION info {};
            if (CreateProcessW (path.toWideCharPointer(), command.data(), nullptr, nullptr, FALSE,
                                CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info))
            {
                CloseHandle (info.hThread);
                p.child.reset (info.hProcess);
            }
            else
            {
                block.requested = 0;
                p.status = -1;
                e.recovery.failed (p.status, now);
            }
        }
        if (! e.processor) return;
        auto& p = *e.processor;
        if (p.status <= 0) return;
        if (! p.running() || (block.ready == p.session && block.heartbeat ? now > block.heartbeat.load() + 5000 : now > p.started + 60000))
        {
            block.requested = 0;
            if (p.running())
            {
                p.status = -7;
                TerminateProcess (p.child.get(), 1);
            }
            else
            {
                DWORD code = 0;
                GetExitCodeProcess (p.child.get(), &code);
                p.status = code >= 1 && code <= 6 && p.status == 1 ? -static_cast<int> (code) : -8;
            }
            e.recovery.failed (p.status, now);
        }
        else if (block.ready == p.session && block.heartbeat)
        {
            p.status = 2;
            if (now < block.heartbeat.load() + 750) e.recovery.healthy (now);
            else e.recovery.healthySince = 0;
        }
    }
    ~Remote() { for (auto& output : outputs) output.second->remote.store (nullptr); }

    void bind()
    {
        for (auto& [id, insert] : outputs)
        {
            const auto item = std::ranges::find_if (entries, [&] (const Entry& e)
                { return (e.cable.range.selected().count <= 2 || e.cable.downmix) && e.cable.id.equalsIgnoreCase (id); });
            insert->remote.store (item == entries.end() ? nullptr : item->link);
        }
    }

    void poll()
    {
        const auto now = GetTickCount64();
        if (now < next) return;
        next = now + 500;
        const auto current = cableService::process();
        bool changed = pid != current;
        if (changed)
        {
            if (pid) ++timing.recoveries;
            pid = current;
            timing.servicePid = pid;
            for (auto& e : entries) e.link.reset();
        }
        for (auto& e : entries)
        {
            if (e.link && e.link->data->closed)
            {
                e.link.reset();
                changed = true;
            }
            if (! e.link && pid)
            {
                e.link = cableService::Link::open (e.cable, pid);
                e.last = {};
                if (e.link) changed = true;
            }
            supervise (e, now);
        }
        if (changed) bind();
    }

    Readings read()
    {
        poll();
        const auto now = GetTickCount64();
        Readings result;
        result.reserve (entries.size());
        for (auto& e : entries)
        {
            if (! e.link || e.link->data->closed)
            {
                result.push_back ({ e.cable, pid ? State::starting : State::failed });
                continue;
            }
            auto& data = *e.link->data;
            if (std::exchange (e.retry, false))
                data.retry = true;
            if (data.lock (static_cast<DWORD> (now)))
            {
                auto& s = data.snapshot;
                e.last = s;
                s.stats.levels.fill (0);
                s.left = s.right = s.input = s.output = 0;
                s.clipped = 0;
                data.writing = 0;
            }
            auto& s = e.last;
            const auto tick = GetTickCount64();
            const bool alive = data.host && tick < data.host.load() + 750;
            s.stats.native = alive && data.native != 0;
            s.stats.processed = alive && data.processed && tick < data.processed.load() + 150;
            s.stats.hostMs = alive && data.hostStarted ? static_cast<juce::int64> (tick - data.hostStarted.load()) : 0;
            s.stats.load = s.stats.processed ? data.load.load() : 0;
            s.stats.maxLoad = data.maxLoad.load();
            if (e.cable.isolatedProfile.isNotEmpty())
            {
                s.stats.profileStatus = e.processor ? e.processor->status : 0;
                if (e.processor && e.processor->status == 2 && ! bypass && ! s.stats.native)
                {
                    s.stats.processed = s.stats.vst && tick < data.profile.heartbeat.load() + 750;
                    s.stats.load = data.profile.load;
                    s.stats.maxLoad = data.profile.maximum;
                    s.stats.hostMs = static_cast<juce::int64> (tick - e.processor->started);
                    s.stats.latency = static_cast<int> (data.profile.latency.load());
                }
            }
            const auto recoveries = timing.recoveries;
            if (s.timing.servicePid == pid)
                timing = s.timing;
            timing.recoveries = recoveries;
            auto state = static_cast<State> (data.gate.load());
            if (s.failed || (data.clock && GetTickCount64() > data.clock.load() + 2000))
                state = State::failed;
            else if (! data.clock || (state == State::ready && ! data.allows (GetTickCount64())))
                state = State::starting;
            result.push_back ({ e.cable, state, s.instance, s.output, s.playback, s.recording, data.listening.load(),
                                data.listenFailed.load(), data.nameMismatch.load(), s.input, s.stats, s.left, s.right, s.clipped });
            auto& row = result.back();
            if (e.processor && e.processor->status > 0)
                row.profileUsage = e.processor->sampler.read (e.processor->child.get());
            row.profileAttempts = e.recovery.attempts;
            row.profileRecoveries = e.recovery.recovered;
            row.lastProfileError = e.recovery.lastError;
            if (e.recovery.due)
                row.retrySeconds = e.recovery.due > now ? static_cast<unsigned> ((e.recovery.due - now + 999) / 1000) : 1;
        }
        return result;
    }
};

namespace cableService
{
constexpr auto agentMutex = L"Local\\VstConnectorCableAgent1";

void ensureAgent()
{
    static ULONGLONG next = 0;
    const auto now = GetTickCount64();
    if (now < next)
        return;
    next = now + 5000;
    if (! installed() || sar::Handle (OpenMutexW (SYNCHRONIZE, FALSE, agentMutex)))
        return;
    juce::File::getSpecialLocation (juce::File::currentExecutableFile)
        .startAsProcess (juce::String (agent) + " " + juce::String (GetCurrentProcessId()));
}

int monitor (DWORD parent)
{
    sar::Handle unique (CreateMutexW (nullptr, TRUE, agentMutex));
    if (! unique || GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;
    const auto paths = AppPaths::forCurrentUser();
    const auto executable = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    Log log (paths.root.getChildFile ("cable-agent.log.txt"));
    wasapi::ComScope com (COINIT_MULTITHREADED);
    Devices devices (false);
    if (! devices.watching)
        return 1;
    DWORD session {};
    if (! ProcessIdToSessionId (GetCurrentProcessId(), &session))
        return 1;
    sar::Handle host;
    DWORD pid = 0;
    ULONGLONG next = 0, restart = 0, reset = 0;
    unsigned attempts = 0;
    std::vector<std::unique_ptr<Pair>> pairs;
    CableStore::List current;
    CableOptions tuning;
    bool synced = false;
    ULONGLONG rescanAt = 0;
    unsigned scannedVersion = 0;
    log.write ("Monitoring Windows audio defaults");
    const auto monitoredBuild = build();
    for (;;)
    {
        const auto now = GetTickCount64();
        if (now >= next)
        {
            next = now + 1000;
            if (! installed() || build() != monitoredBuild)
                break;
            if (host && WaitForSingleObject (host.get(), 0) == WAIT_OBJECT_0)
            {
                DWORD code {};
                if (GetExitCodeProcess (host.get(), &code) && code != 0 && attempts < 3)
                {
                    restart = now + std::array { 2000, 5000, 30000 }[attempts++];
                    log.write ("Audio host exited " + juce::String (code) + "; recovery scheduled");
                }
                host.reset();
            }
            if (host && now >= reset)
                attempts = 0;
            if (! host)
            {
                const auto candidate = parent ? std::exchange (parent, 0u) : currentHost();
                DWORD other {};
                if (candidate && ProcessIdToSessionId (candidate, &other) && other == session)
                {
                    sar::Handle processHandle (OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, candidate));
                    wchar_t file[32768] {};
                    DWORD length = static_cast<DWORD> (std::size (file));
                    if (processHandle && QueryFullProcessImageNameW (processHandle.get(), 0, file, &length)
                        && executable.getFullPathName().equalsIgnoreCase (file)
                        && WaitForSingleObject (processHandle.get(), 0) == WAIT_TIMEOUT)
                    {
                        host = std::move (processHandle);
                        reset = now + 600000;
                        restart = 0;
                    }
                }
                if (! host && restart && now >= restart && ! GetSystemMetrics (SM_SHUTTINGDOWN))
                {
                    restart = 0;
                    // The normal entry point still checks the interrupted-plugin marker.
                    log.write (executable.startAsProcess (StartupEntry::engineArgument)
                        ? "Requested audio host recovery" : "Cannot restart audio host");
                }
            }
            const auto running = process();
            if (running != pid)
            {
                pid = running;
                for (auto& pair : pairs)
                    pair->link.reset();
                log.write ("Cable service PID " + juce::String (pid));
            }
        }
        if (WTSGetActiveConsoleSessionId() != session)
        {
            devices.watch->invalidate();
            Sleep (500);
            continue;
        }
        CableStore::List list;
        CableOptions options;
        const auto status = CableStore::loadWhenIdle (paths.cables(), list, &options);
        std::erase_if (list, [] (const auto& cable) { return ! cable.enabled; });
        auto version = devices.watch->defaults.load();
        const auto changed = devices.watch->changed.exchange (false);
        bool scan = changed || version != scannedVersion || now >= rescanAt || devices.restore.pending()
                 || ! synced || (status && current != list);
        // Verify all six Windows roles even when reusing the endpoint list.
        for (size_t role = 0; ! scan && role < devices.current.windows.size(); ++role)
            scan = devices.readRole (role) != devices.current.windows[role];
        bool valid = (status == CableStore::Status::loaded || (! status && synced))
                  && (! scan || devices.scan()) && version == devices.watch->defaults;
        if (scan)
        {
            rescanAt = valid ? now + 1000 : 0;
            scannedVersion = version;
        }
        if (status == CableStore::Status::loaded && (! synced || current != list || tuning != options))
        {
            std::erase_if (pairs, [&] (const auto& pair)
            {
                if (std::ranges::any_of (list, [&] (const auto& c) { return pair->cable.samePair (c); }))
                    return false;
                if (pair->link)
                    pair->link->data->checked = 0;
                devices.restore.closed (*pair->cable.endpoints());
                return true;
            });
            for (const auto& cable : list)
            {
                const auto it = std::ranges::find_if (pairs, [&] (const auto& p) { return p->cable.id == cable.id; });
                if (it != pairs.end())
                {
                    (*it)->configureListen |= cable.listenRequested ((*it)->cable, {});
                    (*it)->cable = cable;
                    continue;
                }
                if (valid)
                    devices.restore.opened (*cable.endpoints(), devices.current, steady_clock::now());
                pairs.push_back (std::make_unique<Pair> (cable, 0));
            }
            synced = sync (list, options);
            if (synced)
            {
                current = list;
                tuning = options;
                log.write ("Published " + juce::String (static_cast<int> (list.size())) + " cables");
            }
        }
        if (valid && devices.restore.pending() && devices.restoreDefaults())
        {
            version = devices.watch->defaults.load();
            valid = devices.scan();
        }
        std::vector<std::shared_ptr<Link>> live;
        for (auto& pair : pairs)
        {
            if (! pair->link || pair->link->data->closed)
            {
                pair->link = Link::open (pair->cable, pid);
                pair->checkLabel = pair->configureListen = true;
                pair->gate.since.reset();
            }
            if (! pair->link)
                continue;
            live.push_back (pair->link);
            auto& data = *pair->link->data;
            pair->configureListen |= data.retry.exchange (false);
            const auto old = pair->gate.state.load();
            pair->gate.check (*pair->cable.endpoints(), devices.current.identities, devices.defaults, version,
                              valid && synced && version == devices.watch->defaults, steady_clock::now());
            if (valid && (scan || pair->configureListen || pair->checkLabel || pair->cable.autoClock || pair->reference))
                pair->settings (devices, version);
            data.listening = pair->listening.load();
            data.nameMismatch = pair->nameMismatch.load();
            data.listenFailed = pair->listenFailed.load();
            data.gate = static_cast<unsigned> (pair->gate.state.load());
            if (old != pair->gate.state && pair->gate.allows (version))
                log.write (pair->cable.name + ": ready");
        }
        {
            const std::lock_guard lock (devices.watch->guard);
            devices.watch->links = std::move (live);
            for (auto& link : devices.watch->links)
                link->data->checked = version == devices.watch->defaults && valid && synced ? GetTickCount64() : 0;
        }
        Sleep (250);
    }
    devices.watch->invalidate();
    return 0;
}
}

bool CableEngine::hasSarPackage()
{
    return juce::WindowsRegistry::getValue (juce::String ("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\")
                                           + sarProduct + "\\DisplayVersion") == driverBuild;
}

bool CableEngine::driverAvailable() { return supportedDriver (sar::controlPath()); }
juce::String CableEngine::driverVersion() { return readDriverVersion (sar::controlPath()); }

struct ApplicationSink::Impl
{
    Devices devices { false };
    sar::Handle handle;
    juce::String identity;
    std::atomic<bool> failed { false };
    std::jthread clock;

    void pump (std::stop_token stop, sar::Section& section)
    {
        sar::Events events (handle.get());
        sar::Handle timer (CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                   TIMER_MODIFY_STATE | SYNCHRONIZE));
        if (! timer) sar::fail ("Application timer");
        auto next = steady_clock::now();
        while (! stop.stop_requested())
        {
            next += milliseconds (2);
            const auto remaining = duration_cast<nanoseconds> (next - steady_clock::now()).count();
            if (remaining > 0)
            {
                LARGE_INTEGER due {};
                due.QuadPart = -((remaining + 99) / 100);
                if (! SetWaitableTimer (timer.get(), &due, 0, nullptr, nullptr, FALSE)
                    || WaitForSingleObject (timer.get(), 1000) != WAIT_OBJECT_0) sar::fail ("Application clock");
            }
            else if (remaining < -8000000) next = steady_clock::now();
            events.poll();
            for (int i = 0; i < 2; ++i)
            {
                const sar::Stream stream { section.playback };
                if (stream.valid (sar::periodFrames, 2, 1, 2))
                    events.signal (0, stream.advance (sar::periodFrames * stream.width * 2));
            }
        }
    }
};

ApplicationSink::ApplicationSink (const juce::String& path, const juce::String& output) : impl (std::make_unique<Impl>())
{
    auto& d = impl->devices;
    const auto driver = sar::controlPath();
    impl->identity = "VstcApp" + juce::String::toHexString (path.toLowerCase().hashCode64());
    if (! supportedDriver (driver) || ! d.watching || ! d.scan() || ! d.safeDestination (output)
        || d.current.identities.contains (impl->identity, true))
        throw std::runtime_error ("Application endpoint unavailable");
    sar::Endpoints ids;
    wcscpy_s (ids.playback.id, impl->identity.toWideCharPointer());
    const auto name = nameFor (path);
    wcscpy_s (ids.playback.name, name.toWideCharPointer());
    impl->handle = sar::openControl (driver);
    auto& section = sar::createPlayback (impl->handle.get(), ids.playback);
    d.restore.opened (ids, d.current, steady_clock::now());
    impl->clock = std::jthread ([this, &section] (std::stop_token stop)
    {
        try { impl->pump (stop, section); }
        catch (...) { impl->failed = true; }
    });
}

ApplicationSink::~ApplicationSink() = default;

juce::String ApplicationSink::endpoint (const juce::String& output) const
{
    auto& d = impl->devices;
    const auto version = d.watch->defaults.load();
    if (impl->failed || ! d.scan() || version != d.watch->defaults || (d.restore.pending() && d.restoreDefaults())
        || d.defaults.contains (impl->identity, true) || output.isEmpty() || ! d.safeDestination (output)) return {};
    juce::String id;
    for (const auto& end : d.ends)
        if (end.identity.equalsIgnoreCase (impl->identity))
        {
            if (end.flow != eRender || id.isNotEmpty()) return {};
            id = end.windowsId;
        }
    return id;
}

namespace
{
bool playProbe (const VirtualCable& cable, double* measured)
{
    if (! cable.enabled || ! cable.endpoints() || cable.mix.muted)
        return false;
    wasapi::ComScope com (COINIT_MULTITHREADED);
    Devices devices (false);
    if (! devices.watching) return false;
    const auto generation = devices.watch->defaults.load();
    const auto safe = [&]
    {
        return devices.scan() && generation == devices.watch->defaults
            && ! devices.defaults.contains ("VstcOut" + cable.id, true)
            && ! devices.defaults.contains ("VstcIn" + cable.id, true);
    };
    if (! safe()) return false;
    juce::String target, receiver;
    for (const auto& ep : devices.ends)
        if (ep.flow == eRender && ep.identity.equalsIgnoreCase ("VstcOut" + cable.id))
        {
            if (target.isNotEmpty()) return false;
            target = ep.windowsId;
        }
        else if (measured && ep.flow == eCapture && ep.identity.equalsIgnoreCase ("VstcIn" + cable.id))
        {
            if (receiver.isNotEmpty()) return false;
            receiver = ep.windowsId;
        }
    // Open by the exact Windows ID. Never ask WASAPI for a fallback device.
    const sar::Handle renderReady (measured ? CreateEventW (nullptr, FALSE, FALSE, nullptr) : nullptr);
    const sar::Handle captureReady (measured ? CreateEventW (nullptr, FALSE, FALSE, nullptr) : nullptr);
    if (measured && (! renderReady || ! captureReady)) return false;
    const DWORD streamFlags = AUDCLNT_STREAMFLAGS_NOPERSIST | (measured ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0);
    ComPtr<IAudioClient3> client;
    ComPtr<IAudioRenderClient> render;
    wasapi::MixFormat format;
    UINT32 capacity {};
    if (target.isEmpty() || FAILED (wasapi::activateClient (target, client))
        || wasapi::getMixFormat (*client.Get(), format).failed()
        || FAILED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, streamFlags,
                                       5000000, 0, format.get(), nullptr))
        || (measured && FAILED (client->SetEventHandle (renderReady.get())))
        || FAILED (client->GetBufferSize (&capacity))
        || FAILED (client->GetService (IID_PPV_ARGS (&render))))
        return false;
    BYTE* buffer {};
    const auto rate = format->nSamplesPerSec;
    if (measured)
    {
        ComPtr<IAudioClient3> input;
        ComPtr<IAudioCaptureClient> capture;
        wasapi::MixFormat in;
        if (receiver.isEmpty() || FAILED (wasapi::activateClient (receiver, input))
            || wasapi::getMixFormat (*input.Get(), in).failed()
            || rate < 8000 || rate > 192000 || rate != in->nSamplesPerSec
            || FAILED (input->Initialize (AUDCLNT_SHAREMODE_SHARED, streamFlags,
                                           1000000, 0, in.get(), nullptr))
            || FAILED (input->SetEventHandle (captureReady.get()))
            || FAILED (input->GetService (IID_PPV_ARGS (&capture))) || ! safe())
            return false;
        const auto matches = [&] (const juce::String& id, const juce::String& name, EDataFlow flow)
        {
            return std::ranges::any_of (devices.ends, [&] (const auto& ep)
                { return ep.flow == flow && ep.windowsId == id && ep.identity.equalsIgnoreCase (name + cable.id); });
        };
        if (! matches (target, "VstcOut", eRender) || ! matches (receiver, "VstcIn", eCapture)) return false;
        const auto seed = static_cast<unsigned> (juce::Random::getSystemRandom().nextInt());
        const std::array markers { sar::LatencyMarker (seed), sar::LatencyMarker (seed + 1), sar::LatencyMarker (seed + 2) };
        std::array<double, 3> sent {};
        sar::LatencyTrace trace;
        trace.audio.reserve (2 * rate);
        trace.packets.reserve (2000);
        const HANDLE events[] { renderReady.get(), captureReady.get() };
        const auto silence = rate / 100;
        if (FAILED (render->GetBuffer (silence, &buffer))
            || FAILED (render->ReleaseBuffer (silence, AUDCLNT_BUFFERFLAGS_SILENT))
            || generation != devices.watch->defaults || FAILED (input->Start()) || FAILED (client->Start()))
            return false;
        const auto start = steady_clock::now();
        const auto elapsed = [start] { return duration<double, std::milli> (steady_clock::now() - start).count(); };
        size_t next = 0;
        while (elapsed() < 1600 && generation == devices.watch->defaults)
        {
            UINT32 count {};
            DWORD flags {};
            const auto hr = capture->GetBuffer (&buffer, &count, &flags, nullptr, nullptr);
            const auto received = elapsed();
            if (FAILED (hr)) return false;
            if (hr != AUDCLNT_S_BUFFER_EMPTY)
            {
                const bool valid = count && count <= 2 * rate - trace.audio.size()
                    && (! next || ! (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY));
                if (valid)
                {
                    const auto* samples = reinterpret_cast<const float*> (buffer);
                    for (unsigned i = 0; i < count; ++i)
                        trace.audio.push_back ((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0f : samples[i * in->nChannels]);
                    trace.packets.push_back ({ trace.audio.size(), received });
                }
                if (FAILED (capture->ReleaseBuffer (count)) || ! valid) return false;
                continue;
            }
            UINT32 pending {};
            if (FAILED (client->GetCurrentPadding (&pending))) return false;
            if (pending < silence)
            {
                const bool send = next < markers.size() && elapsed() >= 300.0 * static_cast<double> (next + 1);
                // Pad the marker with silence so the next shot starts at the same queue depth.
                const auto n = send ? 4 * silence : silence;
                if (FAILED (render->GetBuffer (n, &buffer))) return false;
                if (send)
                {
                    auto* out = reinterpret_cast<float*> (buffer);
                    for (unsigned i = 0; i < n; ++i)
                        for (unsigned ch = 0; ch < format->nChannels; ++ch)
                            *out++ = ch < 2 ? markers[next].sample (i, rate) : 0.0f;
                    sent[next++] = elapsed();
                }
                const bool changed = generation != devices.watch->defaults;
                if (FAILED (render->ReleaseBuffer (n, send && ! changed ? 0 : AUDCLNT_BUFFERFLAGS_SILENT)) || changed)
                    return false;
            }
            // A 1 ms sleep can hold up capture for a full Windows timer tick.
            if (WaitForMultipleObjects (2, events, FALSE, 100) >= WAIT_OBJECT_0 + 2) return false;
        }
        client->Stop();
        input->Stop();
        if (next != markers.size() || ! safe()) return false;
        *measured = trace.measure (rate, markers, sent);
        return true;
    }
    const auto frames = rate / 3;
    if (rate < 8000 || frames > capacity || FAILED (render->GetBuffer (frames, &buffer))) return false;
    auto* out = reinterpret_cast<float*> (buffer);
    for (unsigned i = 0; i < frames; ++i)
    {
        const auto value = sar::testSample (i, rate);
        for (unsigned channel = 0; channel < format->nChannels; ++channel)
            *out++ = channel < 2 ? value : 0.0f;
    }
    if (FAILED (render->ReleaseBuffer (frames, 0)) || ! safe()
        || std::ranges::none_of (devices.ends, [&] (const auto& ep)
            { return ep.windowsId == target && ep.identity.equalsIgnoreCase ("VstcOut" + cable.id); })
        || FAILED (client->Start()))
        return false;
    const auto deadline = GetTickCount64() + 1200;
    UINT32 pending = frames;
    while (generation == devices.watch->defaults && GetTickCount64() < deadline)
    {
        if (FAILED (client->GetCurrentPadding (&pending))) return false;
        if (! pending) break;
        std::this_thread::sleep_for (std::chrono::milliseconds (10));
    }
    client->Stop();
    return ! pending && generation == devices.watch->defaults;
}
}

bool CableEngine::testTone (const VirtualCable& cable) { return playProbe (cable, nullptr); }
double CableEngine::measureLatency (const VirtualCable& cable)
{
    double ms = -1;
    return playProbe (cable, &ms) ? std::max (0.0, ms) : -1;
}

bool CableEngine::healthy() const { return ! worker || ! worker->failed; }
CableEngine::CableEngine (Mode mode, const juce::String& owner)
{
    if (mode == Mode::client)
        remote = std::make_unique<Remote>();
    else
        worker = std::make_unique<Worker> (std::nullopt, std::function<bool()> {}, owner);
}
CableEngine::CableEngine (std::optional<juce::String> prefix, std::function<bool()> permit)
    : worker (std::make_unique<Worker> (std::move (prefix), std::move (permit))) {}
CableEngine::~CableEngine() = default;
CableEngine::Timing CableEngine::timing() const
{
    if (remote)
        return remote->timing;
    const std::lock_guard lock (worker->audio);
    return worker->timing;
}

void CableEngine::retryProfile (const juce::String& id)
{
    if (! remote) return;
    for (auto& entry : remote->entries)
        if (entry.cable.id == id && entry.processor && entry.processor->status < 0 && ! entry.processor->running())
        {
            entry.processor.reset();
            entry.recovery = {};
            remote->next = 0;
        }
}

void CableEngine::resetCounters (const juce::String& id)
{
    if (remote)
    {
        for (auto& e : remote->entries)
            if (e.link && (id.isEmpty() || id == e.cable.id))
            {
                e.link->data->reset = true;
                if (id.isEmpty())
                    e.link->data->resetClock = true;
            }
        return;
    }
    const std::lock_guard lock (worker->audio);
    if (id.isEmpty())
        worker->timing.skipped = worker->timing.longestUs = worker->timing.workUs = worker->timing.catchUps = 0;
    for (auto& pair : worker->slots)
        if (pair && (id.isEmpty() || pair->cable.id == id))
        {
            pair->stats.clipped = pair->stats.breaks = pair->stats.repeats = 0;
            pair->repeats.reset();
            pair->stats.left = pair->stats.right = 0;
            pair->leftPeak = pair->rightPeak = 0;
            pair->clippedChannels = 0;
            pair->packets = {};
        }
}

void CableEngine::apply (CableStore::List list, const juce::String& retryListen, CableOptions options)
{
    if (! CableStore::valid (list) || ! options.valid())
        return;
    if (remote)
    {
        auto previous = std::move (remote->entries);
        remote->entries.clear();
        remote->entries.reserve (list.size());
        for (auto& cable : list)
        {
            const auto it = std::ranges::find_if (previous, [&] (const auto& e) { return e.cable.samePair (cable); });
            Remote::Entry e;
            if (it != previous.end())
                e = std::move (*it);
            e.retry |= retryListen == cable.id;
            if (e.cable.isolatedProfile != cable.isolatedProfile || e.cable.downmix != cable.downmix
                || e.cable.bufferMs != cable.bufferMs)
            {
                e.processor.reset();
                e.recovery = {};
            }
            e.cable = std::move (cable);
            remote->entries.push_back (std::move (e));
        }
        remote->next = 0;
        remote->bind();
        return;
    }
    {
        const std::lock_guard guard (worker->audio);
        worker->options = options;
    }
    const std::lock_guard lock (worker->requests);
    worker->pending = std::move (list);
    if (retryListen.isNotEmpty())
        worker->retryListen = retryListen;
    worker->wake.notify_one();
}

void CableEngine::superviseProfiles() { if (remote) remote->poll(); }

void CableEngine::bypassProfiles (bool stopped)
{
    if (! remote || remote->bypass == stopped) return;
    remote->bypass = stopped;
    for (auto& e : remote->entries)
        if (e.link) e.link->data->profile.bypass = stopped;
}

void CableEngine::setOutputs (Outputs outputs)
{
    if (remote)
    {
        for (const auto& previous : remote->outputs)
            if (std::ranges::find (outputs, previous) == outputs.end())
                previous.second->remote.store (nullptr);
        remote->outputs = std::move (outputs);
        return remote->bind();
    }
    const std::lock_guard guard (worker->audio);
    worker->outputs = std::move (outputs);
    for (auto& pair : worker->slots)
        if (pair)
            pair->bind (worker->outputs);
}

CableEngine::Readings CableEngine::readings()
{
    if (remote)
        return remote->read();
    Readings result;
    result.reserve (CableStore::limit);
    const std::lock_guard lock (worker->audio);
    for (auto& pair : worker->slots)
        if (pair)
        {
            pair->stats.busy = static_cast<juce::int64> (pair->packets.busy);
            pair->stats.late = static_cast<juce::int64> (pair->packets.late);
            result.push_back ({ pair->cable, worker->failed ? State::failed : pair->gate.state.load(),
                                pair->instance, std::exchange (pair->peak, 0.0f),
                                pair->playback, pair->recording, pair->listening.load(),
                                pair->listenFailed.load(), pair->nameMismatch.load(),
                                std::exchange (pair->inputPeak, 0.0f), pair->stats,
                                std::exchange (pair->leftPeak, 0.0f), std::exchange (pair->rightPeak, 0.0f),
                                std::exchange (pair->clippedChannels, 0) });
        }
    return result;
}
