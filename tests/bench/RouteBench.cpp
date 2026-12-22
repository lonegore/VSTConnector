// route_bench local|capture|render <endpoint> <seconds> [profile.vcprofile]
// Local feeds a private APO session from shared capture. Capture/render require an installed APO.
// No recordings, test tone or change to the user's files.
#include "TestSupport.h"
#include "apo/CaptureHost.h"
#include "apo/CaptureSession.h"
#include "audio/WasapiStream.h"
#include "audio/Wasapi.h"
#include <audiopolicy.h>
#include <psapi.h>
#include "plugins/EffectRack.h"
#include "plugins/ScanProcess.h"
#include "state/EqualizerImport.h"
#include "state/ProfileStore.h"

#include <iostream>

namespace
{
double cpuSeconds()
{
    FILETIME creation {}, exitTime {}, kernel {}, user {};
    if (! GetProcessTimes (GetCurrentProcess(), &creation, &exitTime, &kernel, &user))
        return -1;
    return ((kernel.dwHighDateTime + static_cast<double> (user.dwHighDateTime)) * 4294967296.0
            + kernel.dwLowDateTime + user.dwLowDateTime) / 1e7;
}

double privateMiB()
{
    PROCESS_MEMORY_COUNTERS_EX counters {};
    if (! GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&counters), sizeof (counters)))
        return -1;
    return static_cast<double> (counters.PrivateUsage) / 1048576.0;
}

bool idleDevice (const juce::String& id, EDataFlow flow)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    if (FAILED (wasapi::createEnumerator (enumerator)))
        return false;
    for (auto role : { eConsole, eMultimedia, eCommunications })
    {
        LPWSTR name = nullptr;
        if (FAILED (enumerator->GetDefaultAudioEndpoint (flow, role, &device)) || FAILED (device->GetId (&name)))
            return false;
        const auto matches = id.equalsIgnoreCase (name);
        CoTaskMemFree (name);
        if (matches)
            return false;
    }
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    int count = 0;
    if (FAILED (enumerator->GetDevice (id.toWideCharPointer(), &device))
        || FAILED (device->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (manager.GetAddressOf())))
        || FAILED (manager->GetSessionEnumerator (&sessions)) || FAILED (sessions->GetCount (&count)))
        return false;
    for (int i = 0; i < count; ++i)
    {
        ComPtr<IAudioSessionControl> control;
        AudioSessionState state {};
        if (FAILED (sessions->GetSession (i, &control)) || FAILED (control->GetState (&state)) || state == AudioSessionStateActive)
            return false;
    }
    return true;
}

struct Client final : WasapiStream::Client
{
    std::unique_ptr<apo::CaptureBridge> bridge;
    float scratch[apo::Exchange::maxFrames * 2] {};
    std::atomic<int> packets { 0 }, audible { 0 }, errors { 0 };

    void captured (const float* data, int frames, int channels, bool discontinuity, double) noexcept override
    {
        if (discontinuity)
            ++errors;
        if (bridge)
        {
            if (frames > static_cast<int> (apo::Exchange::maxFrames) || channels > 2)
            {
                ++errors;
                return;
            }
            APO_CONNECTION_PROPERTY input { reinterpret_cast<UINT_PTR> (data), static_cast<UINT32> (frames),
                                            data ? BUFFER_VALID : BUFFER_SILENT, 0 };
            APO_CONNECTION_PROPERTY output { reinterpret_cast<UINT_PTR> (scratch), 0, BUFFER_INVALID, 0 };
            bridge->process (input, output);
            data = output.u32BufferFlags == BUFFER_VALID ? scratch : nullptr;
        }
        ++packets;
        if (data && std::any_of (data, data + frames * channels, [] (float x) { return x != 0; }))
            ++audible;
    }

    void render (float* data, int frames, int channels, double) noexcept override
    {
        std::fill_n (data, frames * channels, 0.0f);
        ++packets;
    }
};
} // namespace

int main (int argc, char** argv)
{
    const juce::ScopedJuceInitialiser_GUI gui;
    const juce::StringArray args (argv + 1, argc - 1);
    if ((args[0] == "preview" || args[0] == "verify-import") && (args.size() == 3 || args.size() >= 5))
    {
        const EndpointCatalog endpoints;
        auto catalog = PluginCatalog::load (juce::File (args[2]));
        for (int i = 4; i < args.size(); ++i)
            catalog.put (scanprocess::check (juce::File (args[3]), { args[i], "VST", {} }, 15000, [] { return false; }));
        auto preview = EqualizerImport::read (juce::File (args[1]), catalog, endpoints.endpoints());
        std::cout << "groups=" << preview.groups << " devices=" << preview.drafts.size() << " enabled=" << preview.enabled
                  << " skipped=" << preview.skipped << " missing=" << preview.missing.size() << std::endl;
        if (preview.drafts.empty())
            return 8;
        if (args[0] == "verify-import")
        {
            int loaded = 0, rejected = 0, exact = 0;
            for (auto& draft : preview.drafts)
            {
                CaptureHost host ("Local\\VstcImport");
                EffectRack rack (host);
                rack.setRecords (std::move (draft.effects));
                while (rack.nextToLoad())
                    rack.loadNext();
                for (int i = 0; i < rack.size(); ++i)
                {
                    if (! rack[i].isLoaded() || rack[i].stateTransfer == EffectInstance::StateTransfer::rejected)
                    {
                        ++rejected;
                        continue;
                    }
                    ++loaded;
                    juce::MemoryBlock returned;
                    rack[i].processor()->getCurrentProgramStateInformation (returned);
                    const auto& original = rack[i].record.state;
                    if (original.getSize() > 60 && original.getSize() == returned.getSize()
                        && std::memcmp (&original[8], "FPCh", 4) == 0 && std::memcmp (&returned[8], "FPCh", 4) == 0
                        && std::memcmp (&original[60], &returned[60], original.getSize() - 60) == 0)
                        ++exact;
                }
            }
            std::cout << "loaded=" << loaded << " rejected=" << rejected << " identical_chunks=" << exact << std::endl;
            return rejected ? 10 : 0;
        }
        return 0;
    }
    if ((args[0] == "check-output" || args[0] == "check-input") && args.size() == 2)
    {
        const EndpointCatalog endpoints;
        const auto output = args[0] == "check-output";
        const auto* device = endpoints.find (args[1], output ? EndpointDirection::render : EndpointDirection::capture);
        return device && ! device->isDefault && idleDevice (device->id, output ? eRender : eCapture) ? 0 : 9;
    }
    const auto local = args[0] == "local";
    const auto render = args[0] == "render";
    if ((! local && ! render && args[0] != "capture") || args.size() < 3 || (render && args.size() != 3))
        return 2;
    const auto prefix = local ? "Local\\VstcBench-" + juce::Uuid().toString() : juce::String (apo::systemPrefix);
    const auto id = args[1];
    apo::CaptureSession session;
    Client client;
    WasapiStream stream (render ? EndpointDirection::render : EndpointDirection::capture, client);
    if (const auto result = stream.open (id, 0); result.failed())
    {
        std::cerr << result.getErrorMessage() << std::endl;
        return 3;
    }
    if (local)
    {
        const auto audio = stream.format();
        const apo::BlockFormat format { static_cast<unsigned> (audio.periodFrames), static_cast<unsigned> (audio.channels),
                                        static_cast<unsigned> (audio.sampleRateHz) };
        apo::SessionPlace place;
        (prefix + id).copyToUTF16 (place.name, sizeof (place.name));
        if (session.open (place, id.toWideCharPointer(), format) != S_OK)
            return 4;
        client.bridge = std::make_unique<apo::CaptureBridge> (*session.exchange(), format, session.requestEvent());
    }

    CaptureHost host (prefix);
    EffectRack rack (host);
    if (args[3].isNotEmpty())
    {
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (args[3]);
        Profile profile;
        juce::String warning;
        if (ProfileStore (file.getParentDirectory()).load (file.getFileNameWithoutExtension(), profile, warning).failed())
            return 5;
        const auto before = juce::Time::getMillisecondCounterHiRes();
        rack.setRecords (std::move (profile.effects));
        while (rack.nextToLoad())
            rack.loadNext();
        std::cout << "plugins=" << rack.size() << " failed=" << rack.namesNotLoaded().size()
                  << " load_ms=" << juce::Time::getMillisecondCounterHiRes() - before << std::endl;
        if (! rack.namesNotLoaded().empty())
            return 6;
    }
    host.onPrepare = [&] (double rate, int frames)
    {
        rack.prepare (rate, frames);
        std::cout << "rate=" << rate << " max_frames=" << frames << " latency_ms=" << (frames + rack.latencySamples()) * 1000.0 / rate << std::endl;
    };
    host.start (id);
    const auto running = stream.start().wasOk() && test::pumpUntil ([&] { return host.processedPackets() >= 50; }, 6000);
    if (running)
    {
        const auto seconds = juce::jlimit (1, 3600, args[2].getIntValue());
        const auto before = host.processedPackets(), lost = host.lostPackets();
        client.packets = client.audible = client.errors = 0;
        const auto cpu = cpuSeconds(), start = juce::Time::getMillisecondCounterHiRes(), memory = privateMiB();
        double load = 0;
        for (int i = 0; i < seconds; ++i)
        {
            test::pumpMessages (1000);
            load += host.loadPercent();
        }
        const auto elapsed = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
        std::cout << "packets=" << client.packets << " processed=" << host.processedPackets() - before
                  << " lost=" << host.lostPackets() - lost << " windows_errors=" << client.errors
                  << " nonzero=" << client.audible << " mean_sampled_load_percent=" << load / seconds << std::endl;
        std::cout << "cpu_percent_of_one_core=" << 100.0 * (cpuSeconds() - cpu) / elapsed
                  << " private_MiB_start=" << memory << " private_MiB_end=" << privateMiB() << std::endl;
        if (local)
        {
            host.setMuted (true);
            test::pumpMessages (300);
            client.audible = 0;
            test::pumpMessages (1500);
            std::cout << "muted_nonzero=" << client.audible << std::endl;
        }
    }
    else
        std::cerr << "No processed packets" << std::endl;
    stream.close();
    host.stop();
    return running ? 0 : 7;
}
