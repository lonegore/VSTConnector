// Short, memory-only diagnostic. The DLL never enumerates processes or reads ETW.
#include "apo/StreamProbe.h"
#include "audio/SarHandle.h"
#include <evntrace.h>
#include <evntcons.h>
#include <tdh.h>
#include <TraceLoggingProvider.h>
#include <objbase.h>
#include <sddl.h>
#include <algorithm>
#include <bit>
#include <cstring>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

void checkStreamEffects();
void runStreamEffects (apo::probe::GainPulse&, PCWSTR endpoint, bool delayed, HANDLE cancel,
                       PCWSTR ticket, DWORD pid, ULONGLONG born, HANDLE target, HANDLE reference);
void runProfileHost (PCWSTR directory, PCWSTR path, PCWSTR endpoint, DWORD pid, ULONGLONG born, HANDLE process, HANDLE cancel);
void checkSavedProfile (PCWSTR path, DWORD pid, ULONGLONG born);
void checkContinuousProfile (bool legacy);
namespace streamAudio { void checkProbe (void (*) (const GUID&, bool)); }

namespace
{
using namespace apo::probe;
constexpr GUID windowsAudio { 0xae4bd3be, 0xf36f, 0x45b6, { 0x8d, 0x21, 0xbd, 0xd6, 0xfb, 0x83, 0x28, 0x53 } };
constexpr GUID streaming { 0xd236a4a0, 0x253f, 0x58c9, { 0x56, 0x16, 0x2b, 0x57, 0x6c, 0xe9, 0x33, 0x1a } };

// Separate provider for the artificial client. Never publish events as Windows Audio.
TRACELOGGING_DEFINE_PROVIDER (testClient, "VstConnector.TestClient",
    (0xb4db42cb, 0x7780, 0x47c6, 0x95, 0x44, 0x51, 0x75, 0xa4, 0x7f, 0xe5, 0xd9));

struct Client
{
    DWORD pid;
    sar::Handle process;
    ULONGLONG born;
    std::wstring path;

    static Client pin (DWORD pid)
    {
        DWORD session {}, own {};
        sar::Handle process (OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        FILETIME created {}, exit {}, kernel {}, user {};
        std::wstring path (32768, L'\0');
        DWORD length = static_cast<DWORD> (path.size());
        if (! process || ! ProcessIdToSessionId (pid, &session)
            || ! ProcessIdToSessionId (GetCurrentProcessId(), &own) || session != own
            || ! GetProcessTimes (process.get(), &created, &exit, &kernel, &user)
            || ! QueryFullProcessImageNameW (process.get(), 0, path.data(), &length))
            throw L"Cannot verify client process and session";
        path.resize (length);
        return { pid, std::move (process), std::bit_cast<ULONGLONG> (created), std::move (path) };
    }

    bool alive() const { return WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT; }
};

struct Stream
{
    GUID id;
    ULONG host = 0, client = 0;
    unsigned probes = 0, calls = 0;
    bool ambiguous = false, companion = false;

    void observe (ULONG& owner, ULONG pid)
    {
        if (owner && owner != pid)
            ambiguous = true;
        owner = pid;
    }

    bool matches (ULONG expectedHost) const
    {
        return id != GUID_NULL && ! ambiguous && host == expectedHost && host && client
            && host != client && calls == 3;
    }
};

struct Results
{
    std::vector<Client> clients;
    std::vector<Stream> streams;
    GUID clientProvider {}, companionId {};
    DWORD expectedHost = 0;
    unsigned factories = 0, creates = 0, entries = 0, discoveries = 0, raw = 0, captures = 0;
    unsigned missing = 0;
    unsigned windowsInitializations = 0, discovery = 0;
    bool failed = false;

    Stream& stream (REFGUID id)
    {
        for (auto& s : streams)
            if (s.id == id)
                return s;
        if (streams.size() >= 256)
            throw L"Too many streams";
        return streams.emplace_back (Stream { id });
    }

    void record (EVENT_RECORD& record)
    {
        const auto& h = record.EventHeader;
        if (h.ProviderId == windowsAudio)
        {
            // Windows 10 System_Effect_APO_Initialized. Diagnostic only; never attribute by this event.
            struct Init { GUID clsid, mode; BOOL discoveryOnly; } init {};
            if (h.EventDescriptor.Id == 50 && record.UserDataLength == sizeof (init))
            {
                std::memcpy (&init, record.UserData, sizeof (init));
                if (init.clsid == classId)
                    ++(init.discoveryOnly ? discovery : windowsInitializations);
                if (companionId != GUID_NULL && init.clsid == companionId && ! init.discoveryOnly
                    && h.ProcessId == expectedHost && h.ActivityId != GUID_NULL)
                    stream (h.ActivityId).companion = true;
            }
            return;
        }
        if (h.ProviderId == provider)
        {
            if (expectedHost && h.ProcessId != expectedHost)
                return;
            switch (h.EventDescriptor.Id)
            {
                case factoryRequested: ++factories; return;
                case createRequested: ++creates; return;
                case initializeEntered: ++entries; return;
                case discoveryOnly: ++discoveries; return;
                case rawStream: ++raw; return;
                case captureStream: ++captures; return;
                case missingActivity: ++missing; return;
                case initialized: break;
                default: return;
            }
            if (h.ActivityId == GUID_NULL)
                return;
            auto& s = stream (h.ActivityId);
            s.observe (s.host, h.ProcessId);
            ++s.probes;
            return;
        }
        if (h.ProviderId != clientProvider || h.ActivityId == GUID_NULL)
            return;
        const auto client = std::find_if (clients.begin(), clients.end(), [&] (const auto& c) { return c.pid == h.ProcessId; });
        if (client == clients.end() || client->born > static_cast<ULONGLONG> (h.TimeStamp.QuadPart) || ! client->alive())
            return;
        alignas (TRACE_EVENT_INFO) BYTE storage[8192];
        auto* info = reinterpret_cast<TRACE_EVENT_INFO*> (storage);
        ULONG size = sizeof (storage);
        if (TdhGetEventInformation (&record, 0, nullptr, info, &size) != ERROR_SUCCESS
            || ! info->EventNameOffset || info->EventNameOffset >= size)
            return;
        const auto* name = reinterpret_cast<PCWSTR> (storage + info->EventNameOffset);
        const unsigned bit = ! wcscmp (name, L"IAudioRenderClient::GetBuffer") ? 1u
                           : ! wcscmp (name, L"IAudioRenderClient::ReleaseBuffer") ? 2u : 0u;
        if (bit)
        {
            auto& s = stream (h.ActivityId);
            s.observe (s.client, h.ProcessId);
            s.calls |= bit;
        }
    }

    static void WINAPI receive (EVENT_RECORD* record) noexcept
    {
        auto& self = *static_cast<Results*> (record->UserContext);
        try { self.record (*record); } catch (...) { self.failed = true; }
    }
};

void check (ULONG status)
{
    if (status)
    {
        std::fwprintf (stderr, L"Windows error %lu\n", status);
        throw L"ETW operation failed";
    }
}

HANDLE cancel = nullptr;
BOOL WINAPI interrupt (DWORD) { return SetEvent (cancel); }

struct Trace
{
    struct Properties { EVENT_TRACE_PROPERTIES p {}; wchar_t room[128] {}; } properties;
    TRACEHANDLE session {}, reader = INVALID_PROCESSTRACE_HANDLE;
    std::thread consumer;
    ULONG status {};

    void start (Results& results, DWORD host)
    {
        auto name = L"VstcStreamProbe-" + std::to_wstring (GetCurrentProcessId());
        auto& p = properties.p;
        p.Wnode.BufferSize = sizeof (properties);
        p.LoggerNameOffset = sizeof (p);
        p.Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        p.Wnode.ClientContext = 1;
        p.LogFileMode = EVENT_TRACE_REAL_TIME_MODE | EVENT_TRACE_NO_PER_PROCESSOR_BUFFERING;
        p.BufferSize = 64;
        p.MinimumBuffers = 4;
        p.MaximumBuffers = 24;
        p.FlushTimer = 1;
        TRACEHANDLE owned {};
        check (StartTraceW (&owned, name.c_str(), &p));
        session = owned;
        EVENT_TRACE_LOGFILEW log {};
        log.LoggerName = name.data();
        log.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
        log.Context = &results;
        log.EventRecordCallback = Results::receive;
        reader = OpenTraceW (&log);
        if (reader == INVALID_PROCESSTRACE_HANDLE)
            throw L"Cannot open trace";
        consumer = std::thread ([this] { status = ProcessTrace (&reader, 1, nullptr, nullptr); });
        check (EnableTraceEx2 (session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_VERBOSE,
                               ~0ULL, 0, 1000, nullptr));
        std::vector<DWORD> pids;
        for (const auto& c : results.clients)
            pids.push_back (c.pid);
        constexpr char names[] = "IAudioRenderClient::GetBuffer\0IAudioRenderClient::ReleaseBuffer";
        alignas (EVENT_FILTER_EVENT_NAME) BYTE data[offsetof (EVENT_FILTER_EVENT_NAME, Names) + sizeof (names)] {};
        auto* namesFilter = reinterpret_cast<EVENT_FILTER_EVENT_NAME*> (data);
        namesFilter->NameCount = 2;
        namesFilter->Level = TRACE_LEVEL_VERBOSE;
        namesFilter->FilterIn = TRUE;
        namesFilter->MatchAnyKeyword = ~0ULL;
        std::memcpy (namesFilter->Names, names, sizeof (names));
        EVENT_FILTER_DESCRIPTOR filters[] {
            { reinterpret_cast<ULONGLONG> (pids.data()), static_cast<ULONG> (pids.size() * sizeof (DWORD)), EVENT_FILTER_TYPE_PID },
            { reinterpret_cast<ULONGLONG> (data), sizeof (data), EVENT_FILTER_TYPE_EVENT_NAME }
        };
        ENABLE_TRACE_PARAMETERS options {};
        options.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        options.EnableFilterDesc = filters;
        options.FilterDescCount = 2;
        check (EnableTraceEx2 (session, &results.clientProvider, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                               TRACE_LEVEL_VERBOSE, ~0ULL, 0, 1000, &options));
        if (host)
        {
            EVENT_FILTER_EVENT_ID onlyInit { TRUE, 0, 1, { 50 } };
            filters[0] = { reinterpret_cast<ULONGLONG> (&host), sizeof (host), EVENT_FILTER_TYPE_PID };
            filters[1] = { reinterpret_cast<ULONGLONG> (&onlyInit), sizeof (onlyInit), EVENT_FILTER_TYPE_EVENT_ID };
            check (EnableTraceEx2 (session, &windowsAudio, EVENT_CONTROL_CODE_ENABLE_PROVIDER,
                                   TRACE_LEVEL_VERBOSE, ~0ULL, 0, 1000, &options));
        }
    }

    ULONG stop()
    {
        const ULONG stopped = session ? ControlTraceW (session, nullptr, &properties.p, EVENT_TRACE_CONTROL_STOP) : 0;
        if (! stopped)
            session = 0;
        if (stopped && reader != INVALID_PROCESSTRACE_HANDLE)
            CloseTrace (reader);
        if (consumer.joinable())
            consumer.join();
        if (! stopped && reader != INVALID_PROCESSTRACE_HANDLE)
            CloseTrace (reader);
        reader = INVALID_PROCESSTRACE_HANDLE;
        return stopped ? stopped : status;
    }
    ~Trace() { stop(); }
};

DWORD simulate (const GUID& key, bool diagnostic = false)
{
    wchar_t text[40] {};
    StringFromGUID2 (key, text, 40);
    auto args = std::wstring (L"\"" PROBE_HOST L"\" ") + (diagnostic ? L"--diagnostic " : L"--stream-probe ") + text;
    STARTUPINFOW startup { sizeof (startup) };
    PROCESS_INFORMATION process {};
    TraceLoggingWriteActivity (testClient, "IAudioRenderClient::GetBuffer", &key, nullptr);
    if (! CreateProcessW (PROBE_HOST, args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
        throw L"Cannot launch CapturePeer";
    sar::Handle child (process.hProcess), thread (process.hThread);
    DWORD code {};
    if (WaitForSingleObject (child.get(), 10000) != WAIT_OBJECT_0 || ! GetExitCodeProcess (child.get(), &code) || code)
    {
        std::fwprintf (stderr, L"CapturePeer check failed at line %lu\n", code);
        throw L"Probe or passthrough failed";
    }
    TraceLoggingWriteActivity (testClient, "IAudioRenderClient::ReleaseBuffer", &key, nullptr);
    return process.dwProcessId;
}

DWORD pidOf (PCWSTR argument)
{
    wchar_t* end = nullptr;
    const auto pid = wcstoul (argument, &end, 10);
    if (! pid || pid == MAXDWORD || *end)
        throw L"Invalid PID";
    return pid;
}

struct PulseControl
{
    sar::Handle mapping;
    GainPulse* pulse = nullptr;

    void prepare (DWORD host)
    {
        const PulseName name (host);
        PSECURITY_DESCRIPTOR descriptor {};
        if (*name.text != L'G' || ! ConvertStringSecurityDescriptorToSecurityDescriptorW (
                L"O:BAD:P(A;;GA;;;BA)(A;;GRGW;;;LS)", SDDL_REVISION_1, &descriptor, nullptr))
            throw L"Expected a service host and administrative observer";
        SECURITY_ATTRIBUTES access { sizeof (access), descriptor, FALSE };
        mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, &access, PAGE_READWRITE, 0, sizeof (GainPulse), name.text));
        const auto error = GetLastError();
        LocalFree (descriptor);
        if (! mapping || error == ERROR_ALREADY_EXISTS)
            throw L"Cannot create fresh diagnostic mapping";
        auto* view = MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (GainPulse));
        if (! view)
            throw L"Cannot map diagnostic control";
        pulse = new (view) GainPulse {};
    }

    ~PulseControl() { if (pulse) UnmapViewOfFile (pulse); }
};

int run (int argc, wchar_t** argv)
{
    if (argc == 2 && (! wcscmp (argv[1], L"--continuous") || ! wcscmp (argv[1], L"--continuous-legacy")))
    {
        checkContinuousProfile (! wcscmp (argv[1], L"--continuous-legacy"));
        return 0;
    }
    if (argc == 3 && ! wcscmp (argv[1], L"--profile-test"))
    {
        const auto client = Client::pin (pidOf (argv[2]));
        checkSavedProfile (client.path.c_str(), client.pid, client.born);
        return 0;
    }
    if (argc == 5 && ! wcscmp (argv[1], L"--profile-host"))
    {
        const auto client = Client::pin (pidOf (argv[2]));
        runProfileHost (argv[4], client.path.c_str(), argv[3], client.pid, client.born, client.process.get(), cancel);
        return 0;
    }
    const bool test = argc == 2 && ! wcscmp (argv[1], L"--self-test");
    const bool saved = argc == 7 && ! wcscmp (argv[1], L"--vst-profile");
    const bool delayed = argc == 6 && ! wcscmp (argv[1], L"--vst-delay");
    const bool vst = saved || delayed || (argc == 6 && ! wcscmp (argv[1], L"--vst"));
    const bool attenuate = vst || (argc == 5 && ! wcscmp (argv[1], L"--pulse"));
    const bool alongside = argc == 6 && ! wcscmp (argv[1], L"--alongside");
    if (! test && ! attenuate && ! alongside && (argc < 4 || argc > 11 || wcscmp (argv[1], L"--watch")))
        throw L"Use --self-test, --profile-test <launcher PID>, --profile-host <target PID> <endpoint> <test data folder>, --watch <audiodg PID> <1 to 8 client PIDs> or --alongside|--pulse|--vst|--vst-delay|--vst-profile <audiodg PID> <target PID> <control PID> [companion CLSID or VST render endpoint ID] [profile ticket]";
    Results results;
    if (alongside && (FAILED (IIDFromString (argv[5], &results.companionId))
                      || results.companionId == GUID_NULL || results.companionId == classId))
        throw L"Invalid companion CLSID";
    results.clientProvider = test ? TraceLoggingProviderId (testClient) : streaming;
    DWORD host = 0;
    GUID key {};
    if (test)
    {
        streamAudio::checkProbe ([] (const GUID& activity, bool withDll)
        {
            if (withDll) simulate (activity, true);
            else
            {
                TraceLoggingWriteActivity (testClient, "IAudioRenderClient::GetBuffer", &activity, nullptr);
                TraceLoggingWriteActivity (testClient, "IAudioRenderClient::ReleaseBuffer", &activity, nullptr);
            }
        });
        if (FAILED (CoCreateGuid (&key)))
            throw L"Cannot create test activity";
        results.clients.push_back (Client::pin (GetCurrentProcessId()));
    }
    else
    {
        host = pidOf (argv[2]);
        results.expectedHost = host;
        for (int i = 3; i < argc - int (vst || alongside) - int (saved); ++i)
            results.clients.push_back (Client::pin (pidOf (argv[i])));
        if (alongside && results.clients[0].path == results.clients[1].path)
            throw L"Expected two distinct test executables";
    }
    PulseControl control;
    if (attenuate)
    {
        if (results.clients[0].path == results.clients[1].path)
            throw L"Expected two distinct test executables";
        control.prepare (host);
        control.pulse->vst = vst;
    }
    Trace trace;
    trace.start (results, host);
    if (test)
        host = simulate (key);
    else
    {
        const DWORD interval = attenuate ? 2500 : alongside ? 4000 : 10000;
        std::wprintf (L"Listening for new SFX instances (%lu ms)...\n", interval);
        std::fflush (stdout);
        if (WaitForSingleObject (cancel, interval) != WAIT_TIMEOUT)
            throw L"Interrupted";
    }
    check (trace.stop());
    const auto& p = trace.properties.p;
    if (results.failed || p.EventsLost || p.RealTimeBuffersLost || p.LogBuffersLost)
        throw L"Incomplete trace; discarding matches";
    unsigned matches = 0, observed = 0, rendered = 0;
    for (const auto& s : results.streams)
    {
        observed += s.host == host && s.probes != 0;
        rendered += s.client && s.calls == 3;
    }
    std::wprintf (L"DllGetClassObject: %u; CreateInstance: %u; Initialize: %u; discovery only: %u; RAW: %u; capture: %u\n",
                  results.factories, results.creates, results.entries, results.discoveries, results.raw, results.captures);
    if (! test)
        std::wprintf (L"Windows probe initializations: %u; discovery: %u; SFX activities: %u; client activities: %u\n",
                      results.windowsInitializations, results.discovery, observed, rendered);
    for (const auto& s : results.streams)
        for (const auto& client : results.clients)
            if (s.matches (host) && s.client == client.pid && client.alive())
            {
                ++matches;
                std::wprintf (L"SFX PID %lu -> client PID %lu (%ls)\n", host, client.pid, client.path.c_str());
            }
    std::wprintf (L"Matches: %u; missing activity: %u; events lost: 0\n", matches, results.missing);
    if (alongside)
    {
        bool complete = rendered == 6 && matches == 6;
        for (const auto& client : results.clients)
        {
            unsigned native = 0, both = 0;
            for (const auto& s : results.streams)
                if (s.client == client.pid && s.calls == 3 && ! s.ambiguous && s.companion)
                {
                    ++native;
                    if (s.matches (host) && s.probes == 1) ++both;
                }
            std::wprintf (L"Client %lu: companion %u; both %u\n", client.pid, native, both);
            complete = complete && native == 3 && both == 3 && client.alive();
        }
        return complete ? 0 : 2;
    }
    if (test)
    {
        results.expectedHost = host;
        results.companionId = windowsAudio;
        struct { GUID clsid, mode; BOOL discoveryOnly; } init { windowsAudio, {}, TRUE };
        EVENT_RECORD event {};
        event.EventHeader.ProviderId = windowsAudio;
        event.EventHeader.EventDescriptor.Id = 50;
        event.EventHeader.ProcessId = host;
        event.EventHeader.ActivityId = key;
        event.UserDataLength = sizeof (init);
        event.UserData = &init;
        results.record (event);
        init.discoveryOnly = FALSE;
        event.EventHeader.ProcessId = host + 1;
        results.record (event);
        if (results.stream (key).companion)
            throw L"Unexpected companion from discovery or another host";
        event.EventHeader.ProcessId = host;
        results.record (event);
        auto s = results.stream (key);
        if (! s.companion)
            throw L"Missing companion initialization";
        if (results.factories != 1 || results.creates != 8 || results.entries != 8
            || results.discoveries != 2 || results.raw != 1 || results.captures != 1)
            throw L"Unexpected activation stage counts";
        if (matches != 1 || results.streams.size() != 1 || s.probes != 2 || results.missing != 1 || ! s.matches (host))
            throw L"Unexpected event count, key or owner";
        s.observe (s.client, host + 1);
        if (s.matches (host))
            throw L"Conflicting owners accepted";
        GainPulse pulse;
        pulse.key = key;
        pulse.reference = windowsAudio;
        pulse.start = 100;
        if (pulse.meter (key, 240) || pulse.meter (key, 250) != &pulse.selected
            || pulse.meter (windowsAudio, 300) != &pulse.control || pulse.meter (provider, 500)
            || pulse.meter (key, 1200))
            throw L"Incorrect SFX measurement window";
        checkStreamEffects();
    }
    if (attenuate)
    {
        if (matches != 2 || rendered != 2 || observed != 2 || results.missing)
            throw L"Expected exactly two complete streams";
        for (const auto& client : results.clients)
        {
            const auto count = std::count_if (results.streams.begin(), results.streams.end(), [&] (const auto& s)
            {
                return s.matches (host) && s.client == client.pid && s.probes == 1;
            });
            if (count != 1 || ! client.alive())
                throw L"Expected one live stream per client";
        }
        for (const auto& s : results.streams)
            if (s.matches (host))
                (s.client == results.clients.front().pid ? control.pulse->key : control.pulse->reference) = s.id;
        if (vst)
        {
            const auto& target = results.clients.front();
            runStreamEffects (*control.pulse, argv[5], delayed, cancel, saved ? argv[6] : nullptr,
                              target.pid, target.born, target.process.get(), results.clients.back().process.get());
            for (auto* meter : { &control.pulse->selected, &control.pulse->control })
                std::wprintf (L"SFX %ls packets %u input %.9f output %.9f\n",
                              meter == &control.pulse->selected ? L"target" : L"control",
                              meter->packets.load(), meter->input.load(), meter->output.load());
        }
        else
            control.pulse->start.store (GetTickCount64(), std::memory_order_release);
        std::wprintf (L"Pulse tick %llu duration %llu ms, target PID %lu\n", control.pulse->start.load(), GainPulse::durationMs, results.clients[0].pid);
    }
    return matches ? 0 : 2;
}
}

int wmain (int argc, wchar_t** argv)
{
    int result = 1;
    sar::Handle done (CreateEventW (nullptr, TRUE, FALSE, nullptr));
    cancel = done.get();
    if (! cancel || ! SetConsoleCtrlHandler (interrupt, TRUE))
        return 1;
    try
    {
        if (argc == 2 && FAILED (TraceLoggingRegister (testClient)))
            throw L"Cannot register test provider";
        result = run (argc, argv);
    }
    catch (PCWSTR error) { std::fwprintf (stderr, L"%ls\n", error); }
    catch (...) { std::fwprintf (stderr, L"Diagnostic failed\n"); }
    TraceLoggingUnregister (testClient);
    SetConsoleCtrlHandler (interrupt, FALSE);
    return result;
}
