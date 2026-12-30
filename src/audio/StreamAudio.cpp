#include "audio/StreamAudio.h"
#include "audio/LiveProfile.h"
#include "app/CaptureSetup.h"
#include "apo/StreamRoute.h"
#include "apo/HostBridge.h"
#include "plugins/EffectChain.h"
#include <aclapi.h>
#include <avrt.h>
#include <evntrace.h>
#include <tdh.h>
#include <map>
#include <mutex>
#include <thread>

namespace streamAudio
{
namespace
{
using State = ApplicationAudio::State;
using Rule = ApplicationAudio::Rule;
using apo::Handle;
using juce::String;
using juce::File;

struct Status
{
    std::atomic<State> state { State::starting };
    std::atomic<ULONGLONG> heartbeat { GetTickCount64() }, packet {};
    std::atomic<float> input {}, output {};
    std::atomic<bool> stop {};
};
using StatusView = std::unique_ptr<Status, apo::ViewCloser>;

bool administrator()
{
    BYTE admins[SECURITY_MAX_SID_SIZE] {};
    DWORD size = sizeof (admins);
    BOOL member {};
    return ! CreateWellKnownSid (WinBuiltinAdministratorsSid, nullptr, admins, &size)
        || ! CheckTokenMembership (nullptr, admins, &member) || member;
}

bool mediumOrLower (HANDLE token)
{
    alignas (TOKEN_MANDATORY_LABEL) BYTE storage[sizeof (TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE] {};
    DWORD size {};
    if (! GetTokenInformation (token, TokenIntegrityLevel, storage, sizeof (storage), &size)) return false;
    const auto sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*> (storage)->Label.Sid;
    return IsValidSid (sid) && *GetSidSubAuthorityCount (sid) == 1
        && *GetSidSubAuthority (sid, 0) <= SECURITY_MANDATORY_MEDIUM_RID;
}

// UAC may be disabled. Never run a plug-in with the observer's administrator token.
Handle profileToken()
{
    HANDLE raw {}, limited {};
    constexpr DWORD access = TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ASSIGN_PRIMARY;
    if (! OpenProcessToken (GetCurrentProcess(), access, &raw)) return {};
    Handle source (raw);
    BYTE admins[SECURITY_MAX_SID_SIZE] {}, medium[SECURITY_MAX_SID_SIZE] {};
    DWORD size = sizeof (admins);
    SID_AND_ATTRIBUTES deny { admins, 0 };
    if (! CreateWellKnownSid (WinBuiltinAdministratorsSid, nullptr, admins, &size)
        || ! CreateRestrictedToken (raw, DISABLE_MAX_PRIVILEGE, 1, &deny, 0, nullptr, 0, nullptr, &limited)) return {};
    Handle token (limited);
    size = sizeof (medium);
    TOKEN_MANDATORY_LABEL label { { medium, SE_GROUP_INTEGRITY } };
    if (! mediumOrLower (limited) && (! CreateWellKnownSid (WinMediumLabelSid, nullptr, medium, &size)
        || ! SetTokenInformation (limited, TokenIntegrityLevel, &label, sizeof (label) + size))) return {};
    return token;
}

bool audioOwner (HANDLE object)
{
    PSID sid {};
    PSECURITY_DESCRIPTOR descriptor {};
    const bool valid = GetSecurityInfo (object, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &sid, nullptr, nullptr,
                                        nullptr, &descriptor) == ERROR_SUCCESS && sid && IsWellKnownSid (sid, WinLocalServiceSid);
    LocalFree (descriptor);
    return valid;
}

struct Host
{
    Handle child, client;
    StatusView status;
    apo::View exchange;
    DWORD pid {};
    unsigned lost {};

    ~Host()
    {
        if (status) status->stop = true;
        if (child && WaitForSingleObject (child.get(), 600) == WAIT_TIMEOUT) TerminateProcess (child.get(), 1);
        if (child && exchange) apo::leave (*exchange);
    }

    bool launch (const Rule& rule, HANDLE block, HANDLE request, HANDLE source, const File& exe, const AppPaths& paths,
                 liveProfile::Channel& edits)
    {
        auto token = profileToken();
        if (! token) return false;
        Handle parent (OpenProcess (SYNCHRONIZE, FALSE, GetCurrentProcessId()));
        if (! parent) return false;
        Handle metrics (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Status), nullptr));
        if (! metrics) return false;
        status.reset (static_cast<Status*> (MapViewOfFile (metrics.get(), FILE_MAP_WRITE, 0, 0, sizeof (Status))));
        if (! status) return false;
        new (status.get()) Status;
        // Only this stream's handles are inherited, never the ETW session or other streams.
        HANDLE originals[] { block, request, metrics.get(), parent.get(), source, edits.handle() };
        Handle copies[6];
        HANDLE handles[6] {};
        const auto program = exe.getFullPathName();
        String args = program.quoted() + " " + command;
        for (int i = 0; i < 6; ++i)
        {
            if (! DuplicateHandle (GetCurrentProcess(), originals[i], GetCurrentProcess(), &handles[i],
                                   i == 4 ? SYNCHRONIZE : 0, TRUE, i == 4 ? 0 : DUPLICATE_SAME_ACCESS)) return false;
            copies[i].reset (handles[i]);
            args += " " + String (reinterpret_cast<juce::int64> (handles[i]));
        }
        args += " " + rule.path.quoted() + " " + rule.output.quoted() + " " + rule.profile.quoted()
              + " " + paths.root.getFullPathName().quoted();
        SIZE_T size {};
        InitializeProcThreadAttributeList (nullptr, 1, 0, &size);
        std::vector<BYTE> bytes (size);
        STARTUPINFOEXW startup {};
        startup.StartupInfo.cb = sizeof (startup);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (bytes.data());
        if (! InitializeProcThreadAttributeList (startup.lpAttributeList, 1, 0, &size)) return false;
        PROCESS_INFORMATION pi {};
        auto line = args.toWideCharPointer();
        std::wstring writable (line);
        const bool ok = UpdateProcThreadAttribute (startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                   handles, sizeof (handles), nullptr, nullptr)
                     && CreateProcessAsUserW (token.get(), program.toWideCharPointer(), writable.data(), nullptr, nullptr,
                                               TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr,
                                               &startup.StartupInfo, &pi);
        DeleteProcThreadAttributeList (startup.lpAttributeList);
        if (! ok) return false;
        CloseHandle (pi.hThread);
        child.reset (pi.hProcess);
        return true;
    }
};

struct Match
{
    GUID id {};
    DWORD pid {};
    juce::int64 born {};
    unsigned methods {};
    ULONGLONG seen {};
};

// Activity IDs shared with SFX::Initialize are an observed Windows behaviour, not a WASAPI contract.
struct Observer
{
#ifdef VSTC_STREAM_TEST
    static constexpr GUID provider { 0xb4db42cb, 0x7780, 0x47c6, { 0x95, 0x44, 0x51, 0x75, 0xa4, 0x7f, 0xe5, 0xd9 } };
    static constexpr bool local = true;
#else
    static constexpr GUID provider { 0xd236a4a0, 0x253f, 0x58c9, { 0x56, 0x16, 0x2b, 0x57, 0x6c, 0xe9, 0x33, 0x1a } };
    static constexpr bool local = false;
#endif
    struct Properties { EVENT_TRACE_PROPERTIES p {}; wchar_t room[128] {}; } properties;
    TRACEHANDLE session {}, reader = INVALID_PROCESSTRACE_HANDLE;
    std::thread consumer;
    std::atomic<bool> failed {};
    std::mutex mutex;
    std::map<DWORD, juce::int64> processes;
    std::map<std::wstring, Match> matches;

    ~Observer()
    {
        stop();
        if (reader != INVALID_PROCESSTRACE_HANDLE) CloseTrace (reader);
        if (consumer.joinable()) consumer.join();
    }

    void stop()
    {
        if (session && ! ControlTraceW (session, nullptr, &properties.p, EVENT_TRACE_CONTROL_STOP)) session = 0;
    }

    void event (EVENT_RECORD& record)
    {
        const auto& h = record.EventHeader;
        if (h.ProviderId != provider || h.ActivityId == GUID_NULL) return;
        const std::scoped_lock lock (mutex);
        const auto found = processes.find (h.ProcessId);
        if (found == processes.end() || h.TimeStamp.QuadPart < found->second) return;
        alignas (TRACE_EVENT_INFO) BYTE storage[8192];
        auto* info = reinterpret_cast<TRACE_EVENT_INFO*> (storage);
        ULONG size = sizeof (storage);
        if (TdhGetEventInformation (&record, 0, nullptr, info, &size) || ! info->EventNameOffset || info->EventNameOffset >= size) return;
        const auto* name = reinterpret_cast<PCWSTR> (storage + info->EventNameOffset);
        const unsigned bit = ! wcscmp (name, L"IAudioRenderClient::GetBuffer") ? 1u
                           : ! wcscmp (name, L"IAudioRenderClient::ReleaseBuffer") ? 2u : 0u;
        apo::SessionPlace place;
        if (! bit || ! apo::streamPlace (place, h.ActivityId, local)) return;
        if (matches.size() >= 128 && ! matches.contains (place.name)) return;
        auto& m = matches[place.name];
        if (m.pid && (m.pid != h.ProcessId || m.born != found->second)) { failed = true; return; }
        m = { h.ActivityId, h.ProcessId, found->second, m.methods | bit, GetTickCount64() };
    }

    bool start()
    {
        auto name = L"VstcStreamSfx-" + std::to_wstring (GetCurrentProcessId());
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
        if (StartTraceW (&owned, name.c_str(), &p)) return false;
        session = owned;
        EVENT_TRACE_LOGFILEW log {};
        log.LoggerName = name.data();
        log.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
        log.Context = this;
        log.EventRecordCallback = [] (EVENT_RECORD* record)
        {
            auto& self = *static_cast<Observer*> (record->UserContext);
            try { self.event (*record); } catch (...) { self.failed = true; }
        };
        reader = OpenTraceW (&log);
        if (reader == INVALID_PROCESSTRACE_HANDLE) return false;
        consumer = std::thread ([this] { ProcessTrace (&reader, 1, nullptr, nullptr); failed = true; });
        return true;
    }

    bool track (const std::vector<appOutputs::Process>& clients)
    {
        std::map<DWORD, juce::int64> next;
        std::vector<DWORD> pids;
        for (const auto& client : clients)
        {
            next[client.pid] = client.started;
            pids.push_back (client.pid);
        }
        {
            const std::scoped_lock lock (mutex);
            if (next == processes) return true;
            processes = std::move (next);
        }
        if (pids.empty()) return ! EnableTraceEx2 (session, &provider, EVENT_CONTROL_CODE_DISABLE_PROVIDER, 0, 0, 0, 1000, nullptr);
        constexpr char names[] = "IAudioRenderClient::GetBuffer\0IAudioRenderClient::ReleaseBuffer";
        alignas (EVENT_FILTER_EVENT_NAME) BYTE data[offsetof (EVENT_FILTER_EVENT_NAME, Names) + sizeof (names)] {};
        auto* filter = reinterpret_cast<EVENT_FILTER_EVENT_NAME*> (data);
        filter->NameCount = 2;
        filter->Level = TRACE_LEVEL_VERBOSE;
        filter->FilterIn = TRUE;
        filter->MatchAnyKeyword = ~0ULL;
        std::memcpy (filter->Names, names, sizeof (names));
        EVENT_FILTER_DESCRIPTOR filters[] {
            { reinterpret_cast<ULONGLONG> (data), sizeof (data), EVENT_FILTER_TYPE_EVENT_NAME },
            { reinterpret_cast<ULONGLONG> (pids.data()), static_cast<ULONG> (pids.size() * sizeof (DWORD)), EVENT_FILTER_TYPE_PID }
        };
        ENABLE_TRACE_PARAMETERS options {};
        options.Version = ENABLE_TRACE_PARAMETERS_VERSION_2;
        options.EnableFilterDesc = filters;
        options.FilterDescCount = pids.size() <= 8 ? 2 : 1; // Larger process trees are filtered in event().
        return ! EnableTraceEx2 (session, &provider, EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_VERBOSE,
                                  ~0ULL, 0, 1000, &options);
    }
};
}

struct StreamRunner final : ChainRunner
{
    std::atomic<bool> running {};
    bool isProcessing() const noexcept override { return running; }
    void prepare() { signalPath.chainForEditing().prepare (apo::Exchange::maxFrames); }
    void idle() { signalPath.idle(); }
    bool process (juce::AudioBuffer<float>& packet)
    {
        signalPath.processProfile (packet);
        return ! signalPath.invalidBlocks();
    }
};

int host (const juce::StringArray& args)
{
    HANDLE raw {};
    if (args.size() != 11 || administrator() || ! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &raw)) return 10;
    Handle token (raw);
    if (! mediumOrLower (raw) || ! File::isAbsolutePath (args[10])) return 11;
    const auto handle = [&] (int i) { return reinterpret_cast<HANDLE> (args[i].getLargeIntValue()); };
    Handle mapping (handle (1)), request (handle (2)), metrics (handle (3)), parent (handle (4)), source (handle (5));
    StatusView status (static_cast<Status*> (MapViewOfFile (metrics.get(), FILE_MAP_WRITE, 0, 0, sizeof (Status))));
    apo::View exchange (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
    liveProfile::Channel edits (handle (6));
    if (! status || ! exchange || ! edits) return 12;
    const AppPaths paths { File (args[10]) };
    const auto rule = ApplicationAudio::streamRule (paths, args[7], args[8]);
    if (! rule || ! rule->sfx || rule->profile != args[9]) return 13;
    juce::ScopedJuceInitialiser_GUI gui;
    StreamRunner runner;
    runner.prepare();
    liveProfile::Host plugins (runner, edits);
    if (! plugins.load (paths, rule->profile, apo::Exchange::maxFrames))
    {
        status->state = State::profileError;
        return 2;
    }
    if (plugins.empty()) { status->state = State::sfxEmpty; return 6; }
    juce::AudioBuffer<float> block (2, apo::Exchange::maxFrames);
    HANDLE handles[] { parent.get(), source.get(), request.get() };
    apo::BlockFormat format;
    if (status->stop || WaitForMultipleObjects (2, handles, FALSE, 0) != WAIT_TIMEOUT || exchange->format.channels != 2
        || exchange->format.sampleRate != 48000 || ! apo::attach (*exchange, rule->output.toWideCharPointer(), format)) return 14;
    status->state = State::sfxWaiting;
    // A native plug-in editor can run a modal message loop. It must not delay APO replies.
    runner.running = true;
    std::thread audio ([&]
    {
        DWORD index {};
        const auto task = AvSetMmThreadCharacteristicsW (L"Pro Audio", &index);
        while (! status->stop && ! exchange->closed)
        {
            status->heartbeat = GetTickCount64();
            const auto event = WaitForMultipleObjects (3, handles, FALSE, 30);
            if (event == WAIT_TIMEOUT) { runner.idle(); continue; }
            if (event != WAIT_OBJECT_0 + 2) break;
            const int frames = apo::takeRequest (*exchange, block);
            if (! frames) continue;
            juce::AudioBuffer<float> packet (block.getArrayOfWritePointers(), 2, frames);
            const auto peak = packet.getMagnitude (0, frames);
            if (! runner.process (packet)) { status->state = State::profileError; break; }
            apo::reply (*exchange, packet, frames);
            status->packet = GetTickCount64();
            status->input = peak;
            status->output = packet.getMagnitude (0, frames);
            status->state = State::playing;
        }
        apo::leave (*exchange);
        if (task) AvRevertMmThreadCharacteristics (task);
        runner.running = false;
    });
    while (runner.running)
    {
        plugins.update();
        MsgWaitForMultipleObjectsEx (0, nullptr, 15, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG msg {};
        for (int i = 0; i < 32 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
    }
    audio.join();
    plugins.release();
    return 0;
}

static int observe (const Rule& saved, const std::function<bool (const ApplicationAudio::Reading&)>& update,
                    const File& program, const AppPaths& paths, liveProfile::Channel& edits)
{
    const auto setup = CaptureSetup (CaptureSetup::Places::ofWindows());
    auto rule = saved;
    const auto available = [&] { return Observer::local || setup.streamState (rule.output) == CaptureSetup::StreamState::installed; };
    int lost = 0;
    while (update ({ State::starting }))
    {
        rule.output = saved.currentOutput();
        State problem = State::starting;
        if (rule.profile.isEmpty()) problem = State::sfxEmpty;
        else if (! administrator()) problem = State::sfxAccess;
        else if (rule.output.isEmpty()) problem = State::deviceError;
        else if (! available()) problem = State::sfxMissing;
        if (problem != State::starting)
        {
            for (int i = 0; i < 20; ++i) { if (! update ({ problem })) return 0; Sleep (100); }
            continue;
        }
        Observer trace;
        if (! trace.start())
        {
            while (update ({ State::sfxAccess })) Sleep (200);
            return 0;
        }
        std::map<std::wstring, std::unique_ptr<Host>> hosts;
        std::vector<appOutputs::Process> processes;
        ULONGLONG scan {}, verify {}, checkOutput {};
        State failure = State::off;
        for (;;)
        {
            const auto now = GetTickCount64();
            if (saved.followsWindows() && now >= checkOutput)
            {
                checkOutput = now + 250;
                if (saved.currentOutput() != rule.output) break;
            }
            if (now >= verify)
            {
                verify = now + 2000;
                if (! available()) break;
            }
            if (now >= scan)
            {
                scan = now + 500;
                processes = appOutputs::running (rule.path);
                if (! trace.track (processes)) { failure = State::sfxAccess; break; }
            }
            if (trace.failed || ControlTraceW (trace.session, nullptr, &trace.properties.p, EVENT_TRACE_CONTROL_FLUSH)
                || trace.properties.p.EventsLost || trace.properties.p.RealTimeBuffersLost)
            {
                failure = State::sfxAccess;
                break;
            }
            std::map<std::wstring, Match> found;
            {
                const std::scoped_lock lock (trace.mutex);
                std::erase_if (trace.matches, [&] (const auto& item) { return item.second.seen + 3000 < now; });
                found = trace.matches;
            }
            ApplicationAudio::Reading reading { processes.empty() ? State::waiting : State::sfxWaiting };
            const auto editing = edits.editing();
            float loudest = -1;
            std::erase_if (hosts, [&] (const auto& entry)
            {
                auto& h = *entry.second;
                if (h.exchange->closed || ! trace.processes.contains (h.pid)
                    || WaitForSingleObject (h.client.get(), 0) != WAIT_TIMEOUT) return true;
                const auto state = h.status->state.load();
                if (WaitForSingleObject (h.child.get(), 0) != WAIT_TIMEOUT || h.status->heartbeat + 15000 < now)
                {
#ifdef VSTC_STREAM_TEST
                    DWORD code {};
                    GetExitCodeProcess (h.child.get(), &code);
                    std::fwprintf (stderr, L"SFX host exit %lu\n", code);
#endif
                    failure = state == State::profileError || state == State::sfxEmpty ? state : State::sfxHost;
                    return true;
                }
                const auto count = h.exchange->lost.load();
                lost += int (count - h.lost);
                h.lost = count;
                const auto pid = GetProcessId (h.child.get());
                const auto level = h.status->packet + 250 >= now ? h.status->input.load() : 0.0f;
                if (state != State::starting && (pid == editing || (reading.editorHost != editing || ! editing) && level > loudest))
                {
                    reading.editorHost = pid;
                    loudest = level;
                }
                if (state == State::playing && h.status->packet + 250 >= now)
                {
                    reading.state = state;
                    reading.input = std::max (reading.input, h.status->input.load());
                    reading.output = std::max (reading.output, h.status->output.load());
                }
                else if (state == State::starting && reading.state != State::playing) reading.state = state;
                return false;
            });
            if (failure != State::off) break;
            for (const auto& [name, match] : found)
            {
                if (match.methods != 3 || hosts.contains (name) || hosts.size() >= 8) continue;
                Handle process (OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, match.pid));
                FILETIME birth {}, end {}, kernel {}, user {};
                if (! process || ! GetProcessTimes (process.get(), &birth, &end, &kernel, &user)
                    || match.born != ((juce::int64 (birth.dwHighDateTime) << 32) | birth.dwLowDateTime)
                    || WaitForSingleObject (process.get(), 0) != WAIT_TIMEOUT) continue;
                for (int slot = 0; slot < apo::sessionSlots; ++slot)
                {
                    const apo::SessionNames names (name.c_str(), slot);
                    Handle mapping (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, names.block));
                    if (! mapping || (! Observer::local && ! audioOwner (mapping.get()))) continue;
                    Handle request (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, names.request));
                    if (! request || (! Observer::local && ! audioOwner (request.get()))) continue;
                    auto h = std::make_unique<Host>();
                    h->exchange.reset (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
                    if (! h->exchange || h->exchange->version != apo::Exchange::currentVersion || h->exchange->closed
                        || wcsncmp (h->exchange->endpointId, rule.output.toWideCharPointer(), apo::Exchange::maxIdLength)) continue;
                    h->pid = match.pid;
                    h->lost = h->exchange->lost;
                    if (! h->launch (rule, mapping.get(), request.get(), process.get(), program, paths, edits))
                    {
#ifdef VSTC_STREAM_TEST
                        std::fwprintf (stderr, L"SFX launch error %lu\n", GetLastError());
#endif
                        failure = State::sfxHost;
                    }
                    else
                    {
                        h->client = std::move (process);
                        hosts.emplace (name, std::move (h));
                    }
                    break;
                }
                if (failure != State::off) break;
            }
            if (failure != State::off) break;
            reading.dropouts = lost;
            if (! update (reading)) break;
            Sleep (60);
        }
        // Stop ETW even if a plug-in is slow to exit. Give all hosts notice at once.
        for (auto& entry : hosts) entry.second->status->stop = true;
        trace.stop();
        hosts.clear();
        if (failure != State::off)
        {
            while (update ({ failure })) Sleep (200);
            return 0;
        }
    }
    return 0;
}

int watch (const Rule& rule, liveProfile::Channel& edits, const std::function<bool (const ApplicationAudio::Reading&)>& update)
{
    return observe (rule, update, File::getSpecialLocation (File::currentExecutableFile), AppPaths::forCurrentUser(), edits);
}

#ifdef VSTC_STREAM_TEST
int check (const Rule& rule, const AppPaths& paths, liveProfile::Channel& edits,
           const std::function<bool (const ApplicationAudio::Reading&)>& update)
{
    return observe (rule, update, File (TEST_APP_PATH), paths, edits);
}
#endif
}
