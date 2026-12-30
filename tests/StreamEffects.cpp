#include "apo/CaptureSession.h"
#include "audio/StreamAudio.h"
#include "audio/LiveProfile.h"
#include "apo/HostBridge.h"
#include "apo/StreamProbe.h"
#include "plugins/PluginHost.h"
#include "plugins/EffectChain.h"
#include "StreamProfile.h"
#include "plugins/PluginCatalog.h"
#include "state/ProfileStore.h"
#include <aclapi.h>
#include <avrt.h>

namespace
{
// Only the two test modules built with this diagnostic. Never load a plug-in in audiodg.
struct TestChain
{
    juce::ScopedJuceInitialiser_GUI gui;
    PluginHost host;
    std::unique_ptr<juce::AudioPluginInstance> first, second;
    EffectChain chain;
    juce::AudioBuffer<float> block { 2, apo::Exchange::maxFrames };

    explicit TestChain (bool delayed)
    {
        first = create (PluginHost::vst2FormatName, TEST_VST2_PATH);
        second = create (PluginHost::vst3FormatName, TEST_VST3_PATH);
        if (delayed)
            second->getParameters()[2]->setValueNotifyingHost (0.05f);
        chain.prepare (apo::Exchange::maxFrames);
        chain.setEffects ({ first.get(), second.get() });

        // Warm both formats and check the actual impulse response before arming the SFX.
        block.clear();
        block.setSample (0, 0, 0.001f);
        chain.process (block);
        const int expected = delayed ? 240 : 0;
        if (first->getLatencySamples() + second->getLatencySamples() != expected)
            throw L"Incorrect reported VST latency";
        for (int i = 0; i < block.getNumSamples(); ++i)
            if (std::abs (block.getSample (0, i) - (i == expected ? 0.00025f : 0.0f)) > 1e-8f
                || block.getSample (1, i) != 0 || chain.invalidBlocks())
                throw L"Unexpected VST2/VST3 impulse response";
    }

    ~TestChain()
    {
        second->releaseResources();
        first->releaseResources();
    }

    std::unique_ptr<juce::AudioPluginInstance> create (const char* format, const char* path)
    {
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (format, path, found);
        if (found.size() != 1)
            throw L"Cannot identify test module";
        juce::String error;
        auto plugin = host.create (*found[0], 48000, apo::Exchange::maxFrames, error);
        if (! plugin || plugin->getParameters().size() < 3)
            throw L"Cannot open test plug-in";
        plugin->prepareToPlay (48000, apo::Exchange::maxFrames);
        plugin->getParameters()[0]->setValueNotifyingHost (0.25f); // gain 0.5 per plug-in
        return plugin;
    }

    int answer (apo::Exchange& exchange)
    {
        const auto frames = apo::takeRequest (exchange, block);
        if (! frames) throw L"Invalid SFX packet";
        juce::AudioBuffer<float> packet (block.getArrayOfWritePointers(), 2, frames);
        chain.process (packet);
        if (chain.invalidBlocks() || packet.getMagnitude (0, frames) > 0.005f)
            throw L"Unexpected test signal";
        apo::reply (exchange, packet, frames);
        return frames;
    }
};

bool audioOwner (HANDLE mapping)
{
    PSID sid {};
    PSECURITY_DESCRIPTOR descriptor {};
    const bool valid = GetSecurityInfo (mapping, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &sid, nullptr,
                                        nullptr, nullptr, &descriptor) == ERROR_SUCCESS && sid && IsWellKnownSid (sid, WinLocalServiceSid);
    LocalFree (descriptor);
    return valid;
}
}

void checkStreamEffects()
{
    for (const bool delayed : { false, true })
    {
        TestChain effects (delayed);
        apo::Exchange exchange;
        apo::CaptureBridge bridge (exchange, { 480, 2, 48000 });
        float samples[960] { 0.001f };
        APO_CONNECTION_PROPERTY packet { reinterpret_cast<UINT_PTR> (samples), 480, BUFFER_VALID, APO_CONNECTION_PROPERTY_SIGNATURE };
        bridge.process (packet, packet);
        if (packet.u32BufferFlags != BUFFER_SILENT || effects.answer (exchange) != 480)
            throw L"Invalid first block";
        bridge.process (packet, packet);
        if (packet.u32BufferFlags != BUFFER_VALID || std::abs (samples[delayed ? 480 : 0] - 0.00025f) > 1e-8f)
            throw L"Invalid processed block";
    }
    std::wprintf (L"VST2 + VST3: 480 and 720 frames verified\n");
}

static void requireNormalUser()
{
    HANDLE raw {};
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &raw)) throw L"Cannot inspect profile host token";
    apo::Handle token (raw);
    alignas (TOKEN_MANDATORY_LABEL) BYTE label[sizeof (TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE] {};
    BYTE admins[SECURITY_MAX_SID_SIZE] {};
    DWORD size = sizeof (admins);
    BOOL admin = TRUE;
    if (! CreateWellKnownSid (WinBuiltinAdministratorsSid, nullptr, admins, &size)
        || ! CheckTokenMembership (nullptr, admins, &admin) || admin
        || ! GetTokenInformation (raw, TokenIntegrityLevel, label, sizeof (label), &size))
        throw L"Run the profile host as a normal user";
    const auto sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*> (label)->Label.Sid;
    if (! IsValidSid (sid) || *GetSidSubAuthorityCount (sid) != 1
        || *GetSidSubAuthority (sid, 0) > SECURITY_MANDATORY_MEDIUM_RID)
        throw L"Profile host requires medium or lower integrity";

    // With UAC disabled, Windows may still report elevation on an explicitly restricted token.
    TOKEN_ELEVATION elevation {};
    if (! GetTokenInformation (raw, TokenElevation, &elevation, sizeof (elevation), &size))
        throw L"Cannot inspect profile host elevation";
    if (! elevation.TokenIsElevated) return;
    TOKEN_PRIVILEGES privileges {};
    DWORD restricted {};
    LUID traverse {};
    if (! GetTokenInformation (raw, TokenHasRestrictions, &restricted, sizeof (restricted), &size) || ! restricted
        || ! GetTokenInformation (raw, TokenPrivileges, &privileges, sizeof (privileges), &size)
        || privileges.PrivilegeCount != 1 || ! LookupPrivilegeValueW (nullptr, L"SeChangeNotifyPrivilege", &traverse)
        || privileges.Privileges[0].Luid.LowPart != traverse.LowPart || privileges.Privileges[0].Luid.HighPart != traverse.HighPart)
        throw L"Expected a restricted profile host with only traverse privilege";
}

static void checkProfilePeer (streamTest::Relay& relay, PCWSTR endpoint)
{
    GUID id {};
    wchar_t key[40] {};
    apo::SessionPlace place;
    if (FAILED (CoCreateGuid (&id)) || ! StringFromGUID2 (id, key, 40) || ! apo::probe::streamName (place.name, id, true))
        throw L"Cannot create synthetic activity";
    const std::wstring prefix (place.name);
    apo::Handle ready (CreateEventW (nullptr, FALSE, FALSE, (prefix + L"-ready").c_str()));
    apo::Handle step (CreateEventW (nullptr, FALSE, FALSE, (prefix + L"-step").c_str()));
    juce::ChildProcess peer;
    const juce::StringArray args { juce::String (PROBE_HOST), "--stream-profile", juce::String (key) };
    if (! ready || ! step || ! peer.start (args, 0))
        throw L"Cannot launch synthetic SFX peer";
    if (WaitForSingleObject (ready.get(), 4500) != WAIT_OBJECT_0)
    {
        std::fwprintf (stderr, L"SFX peer startup code: %u\n", peer.getExitCode());
        throw L"No synthetic SFX session";
    }
    const apo::SessionNames names (place.name, 0);
    apo::Handle mapping (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, names.block));
    apo::Handle request (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, names.request));
    if (! mapping || ! request || ! streamTest::sameUser (mapping.get()) || ! streamTest::sameUser (request.get()))
        throw L"Missing local SFX exchange";
    apo::View view (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
    apo::BlockFormat format;
    if (! view || ! apo::attach (*view, endpoint, format) || format != apo::BlockFormat { 480, 2, 48000 })
        throw L"Unexpected synthetic stream";
    if (! SetEvent (step.get())) throw L"Cannot start synthetic packets";
    for (int i = 0; i < 128; ++i)
        if (WaitForSingleObject (request.get(), 1500) != WAIT_OBJECT_0 || view->closed
            || relay.process (*view) != 480 || view->lost || ! SetEvent (step.get()))
            throw L"Incorrect SFX request or lost profile packet";
    if (! peer.waitForProcessToFinish (4000) || peer.getExitCode() || view->lost != 1 || ! view->closed)
    {
        std::fwprintf (stderr, L"SFX peer code: %u; missed replies: %u\n", peer.getExitCode(), view->lost.load());
        throw L"Incorrect profile output or missed-reply fallback";
    }
}

namespace streamAudio
{
int check (const ApplicationAudio::Rule&, const AppPaths&, liveProfile::Channel&,
           const std::function<bool (const ApplicationAudio::Reading&)>&);
}

static void checkProfile (PCWSTR path, DWORD pid, ULONGLONG born, bool continuous, bool legacy = false)
{
    if (! continuous) requireNormalUser();
    juce::ScopedJuceInitialiser_GUI gui;
    const AppPaths paths { juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("Vstc profile " + juce::Uuid().toString()) };
    if (paths.root.exists() || paths.root.createDirectory().failed()) throw L"Cannot create isolated test data";
    struct Remove { juce::File file; ~Remove() { file.deleteRecursively(); } } remove { paths.root };
    constexpr auto endpoint = L"synthetic-output";
    juce::String firstId;
    {
        TestChain effects (false);
        Profile profile;
        profile.name = "Stream test";
        PluginCatalog catalog;
        for (auto* fx : { effects.first.get(), effects.second.get() })
        {
            auto& record = profile.effects.emplace_back();
            if (firstId.isEmpty()) firstId = record.id;
            fx->fillInPluginDescription (record.plugin);
            fx->getStateInformation (record.state);
            const auto& p = record.plugin;
            catalog.put ({ { p.fileOrIdentifier, p.pluginFormatName, {} }, ScanOutcome::ok, { p } });
        }
        ApplicationAudio rules (paths);
        rules.pluginsPaused = [] { return true; };
        if (catalog.save (paths.catalog()).failed() || ProfileStore (paths.profiles()).save (profile).failed()
            || ! rules.save ({ path, endpoint, profile.id, true, ! continuous, continuous }))
            throw L"Cannot save isolated application profile";
    }
    if (continuous)
    {
        const auto rule = ApplicationAudio::streamRule (paths, path, endpoint);
        juce::ChildProcess peer;
        if (! rule || ! peer.start (juce::StringArray { juce::String (path), "--continuous", legacy ? "legacy" : "test" }, 0)) throw L"Cannot start SFX client";
        const auto deadline = GetTickCount64() + 15000;
        liveProfile::Channel edits ("Local\\VstcCheck-" + juce::Uuid().toString(), true);
        if (! edits) throw L"Live profile channel";
        int step = 0;
        using S = ApplicationAudio::State;
        auto last = S::off;
        streamAudio::check (*rule, paths, edits, [&] (const auto& r)
        {
            if (r.state != last) std::wprintf (L"SFX state: %d\n", int (r.state));
            last = r.state;
            if (r.state == S::playing && r.editorHost && r.input == 0.001f)
            {
                if (step == 0 && r.output == 0.00025f && edits.bypass (firstId, true)) ++step;
                else if (step == 1 && r.output == 0.0005f && edits.bypass ({}, true)) ++step;
                else if (step == 2 && r.output == 0.001f && edits.bypass ({}, false)) ++step;
                else if (step == 3 && r.output == 0.0005f && edits.bypass (firstId, false)) ++step;
                else if (step == 4 && r.output == 0.00025f) ++step;
            }
            return peer.isRunning() && GetTickCount64() < deadline;
        });
        if (! peer.waitForProcessToFinish (3000) || peer.getExitCode() || step != 5 || edits.failed())
        {
            std::fwprintf (stderr, L"Continuous peer exit line: %u, bypass step: %d\n", peer.getExitCode(), step);
            throw L"Continuous SFX test failed";
        }
        std::wprintf (L"Continuous SFX: 180 replies, live gain 0.25 -> 0.5 -> 1 -> 0.5 -> 0.25, control unchanged\n");
        return;
    }
    juce::ChildProcess worker;
    const juce::StringArray args { juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName(),
                                   "--profile-host", juce::String (pid), endpoint, paths.root.getFullPathName() };
    if (! worker.start (args)) throw L"Cannot launch normal profile host";
    std::string line;
    char ch {};
    while (line.size() < 512 && worker.readProcessOutput (&ch, 1) == 1 && ch != '\n')
        line += ch;
    const auto ticket = juce::String (line).trim().fromLastOccurrenceOf ("ticket ", false, false);
    if (ticket.length() != 38)
    {
        std::fwprintf (stderr, L"Profile worker: %ls\n", static_cast<PCWSTR> (juce::String (line).toWideCharPointer()));
        throw L"Missing worker ticket";
    }
    const streamTest::Names names (ticket.toWideCharPointer(), pid, born);
    auto refused = [] (const auto& test, PCWSTR output)
    {
        try { streamTest::Relay invalid (test, output); }
        catch (PCWSTR) { return true; }
        return false;
    };
    if (! refused (names, L"another-output")
        || ! refused (streamTest::Names (ticket.toWideCharPointer(), pid, born + 1), endpoint))
        throw L"Profile accepted a wrong device or reused PID";
    {
        streamTest::Relay relay (names, endpoint);
        checkProfilePeer (relay, endpoint);
    }
    if (! worker.waitForProcessToFinish (4000) || worker.getExitCode()) throw L"Profile worker failed to exit";
    std::wprintf (L"Saved application profile: 128 replies, gain 0.25, control unchanged, reply 129 withheld: dry fallback, wrong endpoint and stale PID rejected\n");
}

void checkSavedProfile (PCWSTR path, DWORD pid, ULONGLONG born) { checkProfile (path, pid, born, false); }
void checkContinuousProfile (bool legacy) { checkProfile (juce::File (PROBE_HOST).getFullPathName().toWideCharPointer(), 0, 0, true, legacy); }

void runProfileHost (PCWSTR directory, PCWSTR path, PCWSTR endpoint, DWORD pid, ULONGLONG born, HANDLE process, HANDLE cancel)
{
    requireNormalUser();
    juce::ScopedJuceInitialiser_GUI gui;
    if (! juce::File::isAbsolutePath (juce::String (directory))) throw L"Expected an absolute test data folder";
    const AppPaths paths { juce::File (directory) };
    if (paths.root == AppPaths::forCurrentUser().root || ! paths.root.isDirectory())
        throw L"Use an isolated copy of the test data";
    GUID id {};
    wchar_t ticket[40] {};
    if (FAILED (CoCreateGuid (&id)) || ! StringFromGUID2 (id, ticket, 40)) throw L"Cannot create profile ticket";
    const streamTest::Names names (ticket, pid, born);
    streamTest::Host host (paths, path, endpoint, names);
    std::wprintf (L"Profile loaded, %zu effects; ticket %ls\n", host.plugins.effects.size(), ticket);
    std::fflush (stdout);
    HANDLE handles[] { cancel, process, host.session.requestEvent() };
    const auto deadline = GetTickCount64() + 30000;
    unsigned packets = 0;
    while (GetTickCount64() < deadline)
    {
        const auto result = MsgWaitForMultipleObjects (3, handles, FALSE, 100, QS_ALLINPUT);
        if (result == WAIT_FAILED || result < WAIT_OBJECT_0 + 2) throw L"Client stopped or check interrupted";
        if (host.session.exchange()->left)
        {
            std::wprintf (L"Profile replies: %u\n", packets);
            if (! packets) throw L"No profile packets";
            return;
        }
        if (result == WAIT_OBJECT_0 + 2)
        {
            host.process();
            ++packets;
        }
        else if (result == WAIT_OBJECT_0 + 3)
        {
            MSG msg {};
            for (int i = 0; i < 32 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
        }
    }
    throw L"Profile worker timed out";
}

void runStreamEffects (apo::probe::GainPulse& pulse, PCWSTR endpoint, bool delayed, HANDLE cancel,
                       PCWSTR ticket, DWORD pid, ULONGLONG born, HANDLE target, HANDLE reference)
{
    apo::SessionPlace place;
    if (! apo::probe::streamName (place.name, pulse.key))
        throw L"Missing stream key";
    const apo::SessionNames names (place.name, 0);
    apo::Handle mapping (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, names.block));
    apo::Handle request (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, names.request));
    if (! mapping || ! request || ! audioOwner (mapping.get()) || ! audioOwner (request.get()))
        throw L"Missing Windows Audio session";
    apo::View view (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
    apo::BlockFormat format;
    if (! view || ! apo::attach (*view, endpoint, format) || format.channels != 2 || format.sampleRate != 48000)
        throw L"Wrong endpoint or stream format";
    std::unique_ptr<TestChain> effects;
    std::unique_ptr<streamTest::Relay> relay;
    if (ticket)
        relay = std::make_unique<streamTest::Relay> (streamTest::Names (ticket, pid, born), endpoint);
    else
        effects = std::make_unique<TestChain> (delayed);
    DWORD task {};
    const auto priority = AvSetMmThreadCharacteristicsW (L"Pro Audio", &task);
    struct Finish
    {
        apo::Exchange& exchange;
        HANDLE mmcss;
        ~Finish() { apo::leave (exchange); if (mmcss) AvRevertMmThreadCharacteristics (mmcss); }
    } finish { *view, priority };
    HANDLE handles[] { cancel, target, reference, request.get() };
    int frames = 0, blocks = 0;
    const auto start = GetTickCount64();
    pulse.start.store (start, std::memory_order_release);
    while (GetTickCount64() - start < pulse.durationMs + 50)
    {
        const auto result = WaitForMultipleObjects (4, handles, FALSE, 50);
        if (result == WAIT_TIMEOUT) continue;
        if (result != WAIT_OBJECT_0 + 3 || view->closed)
            throw L"Stream ended during trial";
        frames += relay ? relay->process (*view) : effects->answer (*view);
        ++blocks;
    }
    std::wprintf (L"%ls: block %u, frames %d, replies %d, lost %u\n",
                  relay ? L"Saved profile" : L"VST2 + VST3", format.maxFrames, frames, blocks, view->lost.load());
    if (frames < 48000 || view->lost)
        throw L"Too few timely VST replies";
}
