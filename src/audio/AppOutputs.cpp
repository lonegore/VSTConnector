#include "audio/AppOutputs.h"
#include "audio/EndpointCatalog.h"
#include "audio/Wasapi.h"
#include "audio/SarHandle.h"
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <tlhelp32.h>
#include <roapi.h>
#include <wrl/wrappers/corewrappers.h>

namespace appOutputs
{
namespace
{
using wasapi::ComPtr;
using Microsoft::WRL::Wrappers::HString;
using Microsoft::WRL::Wrappers::HStringReference;

// Windows.Media.Internal.AudioPolicyConfig, the two known private WinRT ABIs.
// Only the selected process and direction. Never clear all app preferences.
struct Factory : IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE addContext() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeContext() = 0;
    virtual HRESULT STDMETHODCALLTYPE addRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE setGroupGain() = 0;
    virtual HRESULT STDMETHODCALLTYPE getGroupGain() = 0;
    virtual HRESULT STDMETHODCALLTYPE activeGroup() = 0;
    virtual HRESULT STDMETHODCALLTYPE groups() = 0;
    virtual HRESULT STDMETHODCALLTYPE context() = 0;
    virtual HRESULT STDMETHODCALLTYPE setGroupMute() = 0;
    virtual HRESULT STDMETHODCALLTYPE getGroupMute() = 0;
    virtual HRESULT STDMETHODCALLTYPE setRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE getRinger() = 0;
    virtual HRESULT STDMETHODCALLTYPE setChat() = 0;
    virtual HRESULT STDMETHODCALLTYPE resetChat() = 0;
    virtual HRESULT STDMETHODCALLTYPE getChat() = 0;
    virtual HRESULT STDMETHODCALLTYPE chatApps() = 0;
    virtual HRESULT STDMETHODCALLTYPE addChat() = 0;
    virtual HRESULT STDMETHODCALLTYPE removeChat() = 0;
    virtual HRESULT STDMETHODCALLTYPE set (UINT32, EDataFlow, ERole, HSTRING) = 0;
    virtual HRESULT STDMETHODCALLTYPE get (UINT32, EDataFlow, ERole, HSTRING*) = 0;
};

ComPtr<Factory> factory()
{
    constexpr IID variants[] {
        { 0xab3d4648, 0xe242, 0x459f, { 0xb0, 0x2f, 0x54, 0x1c, 0x70, 0x30, 0x63, 0x24 } },
        { 0x2a59116d, 0x6c4f, 0x45e0, { 0xa7, 0x4f, 0x70, 0x7e, 0x3f, 0xef, 0x92, 0x58 } }
    };
    ComPtr<Factory> result;
    for (const auto& iid : variants)
        if (SUCCEEDED (RoGetActivationFactory (HStringReference (L"Windows.Media.Internal.AudioPolicyConfig").Get(),
                                               iid, reinterpret_cast<void**> (result.ReleaseAndGetAddressOf()))))
            return result;
    return {};
}

juce::String policyId (const juce::String& windowsId, bool capture)
{
    return "\\\\?\\SWD#MMDEVAPI#" + windowsId + (capture ? "#{2eef81be-33fa-4800-9670-1cd474972c3f}" : "#{e6327cad-dcec-4949-ae8a-991e976a79d2}");
}

std::optional<juce::String> read (Factory& policy, unsigned pid, ERole role, bool capture)
{
    HString value;
    const auto hr = policy.get (pid, capture ? eCapture : eRender, role, value.GetAddressOf());
    if (hr == HRESULT_FROM_WIN32 (ERROR_NOT_FOUND))
        return juce::String();
    if (FAILED (hr))
        return {};
    return juce::String (value.GetRawBuffer (nullptr));
}

bool set (Factory& policy, unsigned pid, ERole role, const juce::String& output, bool capture)
{
    HString value;
    if (output.isNotEmpty() && FAILED (value.Set (output.toWideCharPointer(), static_cast<unsigned> (std::wcslen (output.toWideCharPointer())))))
        return false;
    return SUCCEEDED (policy.set (pid, capture ? eCapture : eRender, role, value.Get()));
}

sar::Handle process (DWORD pid, Session& info)
{
    sar::Handle handle (OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    FILETIME created {}, exited {}, kernel {}, user {};
    wchar_t path[32768];
    DWORD size = static_cast<DWORD> (std::size (path));
    if (! handle || ! GetProcessTimes (handle.get(), &created, &exited, &kernel, &user)
        || ! QueryFullProcessImageNameW (handle.get(), 0, path, &size))
        return {};
    info.path = juce::String (path, size);
    info.started = (static_cast<juce::int64> (created.dwHighDateTime) << 32) | created.dwLowDateTime;
    info.pid = pid;
    return handle;
}

ComPtr<IMMDeviceCollection> outputs (bool capture)
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> result;
    if (SUCCEEDED (wasapi::createEnumerator (enumerator)))
        enumerator->EnumAudioEndpoints (capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, &result);
    return result;
}
}

std::vector<Process> running (const juce::String& path)
{
    std::vector<Process> result;
    DWORD desktop = 0;
    if (! ProcessIdToSessionId (GetCurrentProcessId(), &desktop)) return result;
    sar::Handle snapshot (CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0));
    if (snapshot.get() == INVALID_HANDLE_VALUE) { snapshot.release(); return result; }
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);
    if (! Process32FirstW (snapshot.get(), &entry)) return result;
    const auto own = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const auto name = path.fromLastOccurrenceOf ("\\", false, false);
    do
    {
        if (path.isNotEmpty() && ! name.equalsIgnoreCase (entry.szExeFile)) continue;
        DWORD session = 0;
        if (! ProcessIdToSessionId (entry.th32ProcessID, &session) || session != desktop) continue;
        Session app;
        if (! process (entry.th32ProcessID, app) || ! app.path.endsWithIgnoreCase (".exe")
            || app.path.equalsIgnoreCase (own.getFullPathName()) || (path.isNotEmpty() && ! path.equalsIgnoreCase (app.path))) continue;
        result.push_back ({ app.pid, entry.th32ParentProcessID, app.started, app.path });
    } while (Process32NextW (snapshot.get(), &entry));
    return result;
}

Session processTree (Session app, const std::vector<Process>& processes)
{
    // Process loopback includes children. Coalesce only a proven same-EXE tree.
    const Process* root = nullptr;
    for (const auto& p : processes)
    {
        if (! p.path.equalsIgnoreCase (app.path)) continue;
        const auto parent = std::ranges::find (processes, p.parent, &Process::pid);
        if (parent != processes.end() && parent->path.equalsIgnoreCase (p.path) && parent->started < p.started) continue;
        if (root)
        {
            if (app.activeDevices.isEmpty()) app.pid = 0;
            return app;
        }
        root = &p;
    }
    if (! root) return app;
    for (const auto pid : app.activePids)
        if (std::ranges::find (processes, pid, &Process::pid) == processes.end()) return app;
    app.pid = root->pid;
    app.started = root->started;
    app.path = root->path;
    app.multipleProcesses = false;
    return app;
}

bool Session::hasSignal() const
{
    return std::ranges::any_of (meters, [] (const auto& peak) { return peak() > 0.0001f; });
}

Sessions playbackChoices (Sessions sessions, const std::vector<Process>& processes, const juce::StringArray& saved)
{
    // Keep common players discoverable before their first audio session.
    static const juce::StringArray players { "Discord.exe", "DiscordPTB.exe", "DiscordCanary.exe", "LiveChanger.exe",
        "chrome.exe", "msedge.exe", "browser.exe", "firefox.exe", "brave.exe", "opera.exe", "vivaldi.exe",
        "Spotify.exe", "Яндекс Музыка.exe", "YandexMusic.exe", "AIMP.exe", "foobar2000.exe", "vlc.exe", "mpv.exe",
        "wmplayer.exe", "MediaPlayer.exe", "Telegram.exe", "WhatsApp.exe", "Zoom.exe", "ms-teams.exe", "Teams.exe",
        "ts3client_win64.exe", "TeamSpeak.exe", "obs64.exe" };
    const auto add = [&] (const juce::String& path)
    {
        if (path.isNotEmpty() && std::ranges::none_of (sessions, [&] (const auto& s) { return s.path.equalsIgnoreCase (path); }))
            sessions.emplace_back().path = path;
    };
    for (const auto& path : saved) add (path);
    for (const auto& p : processes)
        if (saved.contains (p.path, true) || players.contains (juce::File (p.path).getFileName(), true))
        {
            add (p.path);
            for (auto& s : sessions)
                if (! s.pid && s.path.equalsIgnoreCase (p.path)) s.pid = p.pid;
        }

    std::ranges::sort (sessions, [] (const auto& a, const auto& b)
    {
        const auto order = juce::File (a.path).getFileName().compareIgnoreCase (juce::File (b.path).getFileName());
        return order == 0 ? a.path.compareIgnoreCase (b.path) < 0 : order < 0;
    });
    // Read each meter once: a changing signal is not a stable sort key.
    std::stable_partition (sessions.begin(), sessions.end(), [] (const auto& s) { return s.hasSignal(); });
    return sessions;
}

std::optional<Sessions> list (bool capture, bool sessionsOnly, bool withMeters)
{
    Microsoft::WRL::Wrappers::RoInitializeWrapper init (RO_INIT_MULTITHREADED);
    const auto policy = sessionsOnly ? ComPtr<Factory>() : factory();
    const auto devices = outputs (capture);
    const juce::String prefix = capture ? "VstcIn" : "VstcOut";
    UINT count = 0;
    if ((! sessionsOnly && ! policy) || ! devices || FAILED (devices->GetCount (&count)))
        return {};
    Sessions apps;
    std::vector<std::pair<juce::String, juce::String>> cables;
    for (UINT n = 0; n < count; ++n)
    {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        int size = 0;
        if (FAILED (devices->Item (n, &device)))
            continue;
        juce::String activeId;
        ComPtr<IPropertyStore> store;
        if (! sessionsOnly && SUCCEEDED (device->OpenPropertyStore (STGM_READ, &store)))
            if (const auto id = wasapi::sarId (*store.Get()); id && id->startsWith (prefix))
            {
                activeId = id->substring (prefix.length());
                cables.emplace_back (policyId (wasapi::readId (*device.Get()), capture), activeId);
            }
        if (FAILED (device->Activate (__uuidof (IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                         reinterpret_cast<void**> (manager.GetAddressOf())))
            || FAILED (manager->GetSessionEnumerator (&sessions)) || FAILED (sessions->GetCount (&size)))
            continue;
        for (int i = 0; i < size; ++i)
        {
            ComPtr<IAudioSessionControl> base;
            ComPtr<IAudioSessionControl2> session;
            AudioSessionState state {};
            DWORD pid = 0;
            if (FAILED (sessions->GetSession (i, &base)) || FAILED (base.As (&session))
                || FAILED (session->GetState (&state)) || state == AudioSessionStateExpired
                || session->GetProcessId (&pid) != S_OK || ! pid || pid == GetCurrentProcessId())
                continue;
            Session app;
            app.capture = capture;
            auto handle = process (pid, app);
            if (! handle || app.path.equalsIgnoreCase (juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName()))
                continue;
            const auto existing = std::find_if (apps.begin(), apps.end(), [&] (const auto& other) { return app.path.equalsIgnoreCase (other.path); });
            if (sessionsOnly && (existing == apps.end() || state == AudioSessionStateActive))
            {
                // Windows may reject the process tree root if only a child owns an audio session.
                auto& owner = existing == apps.end() ? app : *existing;
                owner.sessionPid = app.pid;
                owner.sessionStarted = app.started;
            }
            if (withMeters)
            {
                ComPtr<IAudioMeterInformation> meter;
                if (SUCCEEDED (base.As (&meter)))
                    (existing == apps.end() ? app : *existing).meters.emplace_back ([meter]
                    {
                        float peak = 0;
                        return SUCCEEDED (meter->GetPeakValue (&peak)) ? peak : 0.0f;
                    });
            }
            if (state == AudioSessionStateActive)
            {
                auto& live = existing == apps.end() ? app : *existing;
                if (sessionsOnly && std::ranges::find (live.activePids, pid) == live.activePids.end())
                    live.activePids.push_back (pid);
                if (sessionsOnly && live.pid != pid)
                {
                    if (! live.activeDevices.isEmpty()) live.multipleProcesses = true;
                    live.pid = app.pid;
                    live.started = app.started;
                }
                live.activeDevices.addIfNotAlreadyThere (wasapi::readId (*device.Get()));
                if (activeId.isNotEmpty())
                    live.activeCables.addIfNotAlreadyThere (activeId);
            }
            if (existing != apps.end())
                continue;
            if (sessionsOnly)
                apps.push_back (std::move (app));
            else if (const auto current = read (*policy.Get(), pid, eMultimedia, capture))
            {
                const auto console = read (*policy.Get(), pid, eConsole, capture);
                if (! console)
                    continue;
                app.console = *console;
                app.output = *current;
                apps.push_back (std::move (app));
            }
        }
    }
    for (auto& app : apps)
    {
        for (const auto& [output, id] : cables)
            if (app.output.equalsIgnoreCase (output) && (app.console.isEmpty() || app.console.equalsIgnoreCase (output)))
                app.cableId = id;
        if (app.cableId.isEmpty() && app.output.isNotEmpty())
        {
            const auto raw = app.output.fromFirstOccurrenceOf ("#MMDEVAPI#", false, true).upToFirstOccurrenceOf ("#", false, false);
            const auto old = EndpointCatalog::savedOutputIdentity (raw, capture);
            if (old.startsWithIgnoreCase (prefix) && (app.console.isEmpty() || app.console.equalsIgnoreCase (app.output)))
                app.previousCable = old.substring (prefix.length());
        }
    }
    std::sort (apps.begin(), apps.end(), [] (const auto& a, const auto& b)
    {
        return juce::File (a.path).getFileName().compareIgnoreCase (juce::File (b.path).getFileName()) < 0;
    });
    return apps;
}

bool Session::needsRestore (const CableStore::Binding& binding) const
{
    if (! pid || capture != binding.capture || ! path.equalsIgnoreCase (binding.path) || cableId.isNotEmpty())
        return false;
    // Never redirect a different explicit output, including a separate console preference.
    return usesDefault() || (previousCable.isNotEmpty() && (console.isEmpty() || console.equalsIgnoreCase (output))
        && (previousCable.equalsIgnoreCase (binding.id) || previousCable.equalsIgnoreCase (binding.previousId)));
}

juce::StringArray restore (const juce::File& file, const CableStore::Bindings& ready, const Sessions& sessions,
                           const std::function<bool (const Session&, const VirtualCable&, bool)>& apply)
{
    juce::StringArray events;
    for (const auto& session : sessions)
    {
        const auto candidate = std::ranges::find_if (ready, [&] (const auto& b) { return session.needsRestore (b); });
        if (candidate == ready.end())
            continue;
        // A reset or deletion may have completed while Windows enumerated the sessions.
        juce::InterProcessLock lock (CableStore::lockName (file));
        if (! lock.enter (0))
            continue;
        CableStore::List cables;
        CableStore::Bindings current;
        if (CableStore::load (file, cables, nullptr, &current) != CableStore::Status::loaded
            || std::ranges::find (current, *candidate) == current.end())
            continue;
        const auto cable = std::ranges::find (cables, candidate->id, &VirtualCable::id);
        if (cable != cables.end() && cable->enabled)
        {
            const auto ok = apply (session, *cable, false);
            events.add (cable->name + (ok ? ": restored " : ": failed to restore ") + juce::File (session.path).getFileName());
        }
    }
    return events;
}

bool communicationsOnly (const juce::String& path)
{
    const auto name = path.fromLastOccurrenceOf ("\\", false, false);
    return name.equalsIgnoreCase ("Discord.exe") || name.equalsIgnoreCase ("DiscordPTB.exe")
        || name.equalsIgnoreCase ("DiscordCanary.exe");
}

static bool change (const Session& app, const juce::String& target, bool reset, bool* conflict = nullptr)
{
    Microsoft::WRL::Wrappers::RoInitializeWrapper init (RO_INIT_MULTITHREADED);
    const auto policy = factory();
    Session current;
    auto handle = process (app.pid, current);
    if (! policy || ! handle || app.path != current.path || app.started != current.started || target.isEmpty())
        return false;
    if (conflict)
    {
        // Voice clients may use eCommunications even when other audio uses eMultimedia.
        // Only claim default roles; independently release any roles we still own.
        const auto before = reset ? target : juce::String();
        const auto after = reset ? juce::String() : target;
        const auto voice = communicationsOnly (app.path);
        std::vector<ERole> changed;
        bool ok = true;
        for (auto role : { eMultimedia, eConsole, eCommunications })
        {
            if (voice && role != eCommunications) continue;
            const auto prior = read (*policy.Get(), app.pid, role, false);
            if (prior && prior->equalsIgnoreCase (after)) continue;
            if (prior && ! prior->equalsIgnoreCase (before) && (reset || (! voice && role == eCommunications))) continue;
            if (prior && prior->equalsIgnoreCase (before) && WaitForSingleObject (handle.get(), 0) == WAIT_TIMEOUT
                && set (*policy.Get(), app.pid, role, after, false))
            {
                changed.push_back (role);
                const auto actual = read (*policy.Get(), app.pid, role, false);
                if (actual && actual->equalsIgnoreCase (after)) continue;
            }
            if (reset) { ok = false; continue; }
            *conflict = prior && ! prior->equalsIgnoreCase (before);
            for (auto written : changed)
                if (const auto actual = read (*policy.Get(), app.pid, written, false);
                    actual && actual->equalsIgnoreCase (target) && WaitForSingleObject (handle.get(), 0) == WAIT_TIMEOUT)
                    set (*policy.Get(), app.pid, written, {}, false);
            return false;
        }
        return ok;
    }
    const auto media = read (*policy.Get(), app.pid, eMultimedia, app.capture);
    const auto console = read (*policy.Get(), app.pid, eConsole, app.capture);
    if (! media || ! console || WaitForSingleObject (handle.get(), 0) != WAIT_TIMEOUT)
        return false;
    if (*media != app.output || *console != app.console) return false;
    if (reset && media->isEmpty() && console->isEmpty())
        return true;
    if (reset && (! media->equalsIgnoreCase (target) || (console->isNotEmpty() && ! console->equalsIgnoreCase (target))))
        return false;
    const auto next = reset ? juce::String() : target;
    if (media->equalsIgnoreCase (next) && console->equalsIgnoreCase (next))
        return true;
    if (! set (*policy.Get(), app.pid, eMultimedia, next, app.capture))
        return false;
    const auto matches = [&] (ERole role)
    {
        const auto currentOutput = read (*policy.Get(), app.pid, role, app.capture);
        return currentOutput && currentOutput->equalsIgnoreCase (next);
    };
    if (set (*policy.Get(), app.pid, eConsole, next, app.capture) && matches (eMultimedia) && matches (eConsole))
        return true;
    // Undo only writes still owned by this operation.
    for (auto role : { eMultimedia, eConsole })
        if (WaitForSingleObject (handle.get(), 0) == WAIT_TIMEOUT && matches (role))
            set (*policy.Get(), app.pid, role, role == eMultimedia ? *media : *console, app.capture);
    return false;
}

RouteResult routeApplication (const Session& app, const juce::String& windowsId, bool reset)
{
    if (app.capture || windowsId.isEmpty()) return RouteResult::unavailable;
    Session owner;
    owner.path = app.path;
    owner.pid = app.sessionPid ? app.sessionPid : app.pid;
    owner.started = app.sessionPid ? app.sessionStarted : app.started;
    bool conflict = false;
    if (change (owner, policyId (windowsId, false), reset, &conflict)) return RouteResult::applied;
    return conflict ? RouteResult::conflict : RouteResult::unavailable;
}

bool assign (const Session& app, const VirtualCable& cable, bool reset)
{
    Microsoft::WRL::Wrappers::RoInitializeWrapper init (RO_INIT_MULTITHREADED);
    const auto devices = outputs (app.capture);
    const auto ids = cable.endpoints();
    UINT count = 0;
    if (! devices || ! ids || FAILED (devices->GetCount (&count))) return false;
    juce::String target;
    for (UINT n = 0; n < count; ++n)
    {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> store;
        if (FAILED (devices->Item (n, &device)) || FAILED (device->OpenPropertyStore (STGM_READ, &store)))
            return false;
        const auto id = wasapi::sarId (*store.Get());
        if (! id) return false;
        if (! id->equalsIgnoreCase (juce::String (app.capture ? ids->recording.id : ids->playback.id))) continue;
        const auto windowsId = wasapi::readId (*device.Get());
        if (target.isNotEmpty() || windowsId.isEmpty()) return false;
        target = policyId (windowsId, app.capture);
    }
    return change (app, target, reset);
}
}
