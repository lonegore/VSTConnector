#include "audio/CableService.h"
#include "audio/SarDriver.h"
#include "app/Sha256.h"
#include <shellapi.h>
#include <sddl.h>
#include <aclapi.h>

namespace cableService
{
namespace
{
constexpr auto config = L"SOFTWARE\\VstConnectorCables\\Data";
constexpr auto root = L"SOFTWARE\\VstConnectorCables";
SERVICE_STATUS_HANDLE statusHandle {};
sar::Handle stopping;
juce::String owner;

void report (DWORD state, DWORD error = NO_ERROR)
{
    SERVICE_STATUS status { SERVICE_WIN32_OWN_PROCESS, state,
        state == SERVICE_RUNNING ? DWORD (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0u,
        error, 0, 0, 5000 };
    SetServiceStatus (statusHandle, &status);
}

void WINAPI control (DWORD request)
{
    if (request == SERVICE_CONTROL_STOP || request == SERVICE_CONTROL_SHUTDOWN)
    {
        report (SERVICE_STOP_PENDING);
        SetEvent (stopping.get());
    }
}

juce::String manifest()
{
    // Read the value in one call: a slider change can grow it between size and data queries.
    constexpr DWORD limit = 512 * 1024;
    thread_local std::vector<wchar_t> text (limit / sizeof (wchar_t) + 1);
    DWORD bytes = limit;
    if (RegGetValueW (HKEY_LOCAL_MACHINE, config, L"Cables", RRF_RT_REG_SZ, nullptr, text.data(), &bytes))
        return {};
    return text.data();
}

juce::String pauseName (DWORD pid)
{
    return "Global\\VstConnectorCablePause-" + juce::String (pid);
}

bool accessFor (const juce::String& sid, PSECURITY_DESCRIPTOR& sd)
{
    const auto acl = "D:P(A;;GA;;;LS)(A;;0x120006;;;" + sid + ")";
    return ConvertStringSecurityDescriptorToSecurityDescriptorW (acl.toWideCharPointer(), SDDL_REVISION_1, &sd, nullptr);
}

void WINAPI run (DWORD count, LPWSTR* args)
{
    stopping.reset (CreateEventW (nullptr, TRUE, FALSE, nullptr));
    statusHandle = RegisterServiceCtrlHandlerW (name, control);
    if (! statusHandle)
        return;
    report (SERVICE_START_PENDING);
    try
    {
        if (count == 2 && std::wstring_view (args[1]) == L"check")
        {
            // Installation check: request no endpoints and do not touch the user's live pairs.
            if (! CableEngine::driverAvailable() || ! sar::openControl()
                || ! Link::open (VirtualCable { "Check" }, GetCurrentProcessId(), owner))
                throw std::runtime_error ("service access");
        }
        // A temporary tray exit must not overwrite the boot configuration.
        PSECURITY_DESCRIPTOR sd {};
        if (! accessFor (owner, sd))
            throw std::runtime_error ("service access");
        SECURITY_ATTRIBUTES attributes { sizeof (attributes), sd, FALSE };
        sar::Handle paused (CreateEventW (&attributes, TRUE, FALSE, pauseName (GetCurrentProcessId()).toWideCharPointer()));
        const auto created = paused && GetLastError() != ERROR_ALREADY_EXISTS;
        LocalFree (sd);
        if (! created)
            throw std::runtime_error ("cable pause event");
        CableEngine engine (CableEngine::Mode::service, owner);
        juce::String previous;
        if (! stopping)
            throw std::runtime_error ("service event");
        report (SERVICE_RUNNING);
        do
        {
            const auto text = WaitForSingleObject (paused.get(), 0) == WAIT_OBJECT_0 ? juce::String() : manifest();
            if (text != previous)
            {
                CableStore::List list;
                CableOptions options;
                if (CableStore::decode (text, list, &options) != CableStore::Status::loaded)
                    list.clear();
                std::erase_if (list, [] (const auto& cable) { return ! cable.enabled; });
                engine.apply (std::move (list), {}, options);
                previous = text;
            }
            if (! engine.healthy())
                throw std::runtime_error ("cable worker");
        } while (WaitForSingleObject (stopping.get(), 250) == WAIT_TIMEOUT);
    }
    catch (...)
    {
        report (SERVICE_STOPPED, ERROR_EXCEPTION_IN_SERVICE);
        return;
    }
    report (SERVICE_STOPPED);
}

bool serviceOwned (HANDLE object)
{
    PSID sid {};
    PSECURITY_DESCRIPTOR sd {};
    if (GetSecurityInfo (object, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &sid, nullptr, nullptr, nullptr, &sd))
        return false;
    const bool valid = sid && IsWellKnownSid (sid, WinLocalServiceSid);
    LocalFree (sd);
    return valid;
}
}

bool installed()
{
    wchar_t sid[192] {};
    DWORD bytes = sizeof (sid);
    if (RegGetValueW (HKEY_LOCAL_MACHINE, root, L"OwnerSid", RRF_RT_REG_SZ, nullptr, sid, &bytes))
        return false;
    PSID expected {};
    if (! ConvertStringSidToSidW (sid, &expected))
        return false;
    alignas (TOKEN_USER) BYTE buffer[sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE] {};
    const bool match = GetTokenInformation (GetCurrentProcessToken(), TokenUser, buffer, sizeof (buffer), &bytes)
        && EqualSid (expected, reinterpret_cast<TOKEN_USER*> (buffer)->User.Sid);
    LocalFree (expected);
    return match;
}

juce::String build()
{
    wchar_t hash[65] {};
    DWORD size = sizeof (hash);
    if (RegGetValueW (HKEY_LOCAL_MACHINE, root, L"Build", RRF_RT_REG_SZ, nullptr, hash, &size))
        return {};
    return juce::String (hash).toLowerCase();
}

juce::String applicationBuild()
{
    static const auto result = []
    {
        juce::MemoryBlock bytes;
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        return exe.loadFileAsData (bytes) ? sha256 (bytes) : juce::String();
    }();
    return result;
}

bool maintain (bool remove)
{
    const auto resource = FindResourceW (nullptr, L"CABLE_SETUP", MAKEINTRESOURCEW (10));
    const auto bytes = resource ? SizeofResource (nullptr, resource) : 0;
    const auto script = bytes ? LockResource (LoadResource (nullptr, resource)) : nullptr;
    alignas (TOKEN_USER) BYTE user[sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE] {};
    DWORD size {};
    LPWSTR sid {};
    if (! script || applicationBuild().isEmpty()
        || ! GetTokenInformation (GetCurrentProcessToken(), TokenUser, user, sizeof (user), &size)
        || ! ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER*> (user)->User.Sid, &sid))
        return false;
    const juce::String ownerSid (sid);
    LocalFree (sid);
    // Send the embedded script to the elevated process without an editable temporary .ps1.
    juce::MemoryOutputStream compressed;
    {
        juce::GZIPCompressorOutputStream zip (compressed, 9, juce::GZIPCompressorOutputStream::windowBitsGZIP);
        if (! zip.write (script, bytes))
            return false;
    }
    const auto path = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
    const auto payload = juce::String ("$ErrorActionPreference='Stop';$m=[io.memorystream]::new([convert]::FromBase64String('")
        + juce::Base64::toBase64 (compressed.getData(), compressed.getDataSize())
        + "'));$z=[io.compression.gzipstream]::new($m,[io.compression.compressionmode]::Decompress);"
          "& ([scriptblock]::Create([io.streamreader]::new($z).ReadToEnd())) -Owner " + ownerSid
        + (remove ? juce::String (" -Remove") : " -Executable '" + path.replace ("'", "''") + "' -Sha256 " + applicationBuild());
    const std::wstring wide (payload.toWideCharPointer());
    const auto args = "-NoProfile -NonInteractive -EncodedCommand " + juce::Base64::toBase64 (wide.data(), wide.size() * sizeof (wchar_t));
    wchar_t system[MAX_PATH] {};
    if (! GetSystemDirectoryW (system, MAX_PATH) || args.length() > 32000)
        return false;
    const auto shell = juce::String (system) + "\\WindowsPowerShell\\v1.0\\powershell.exe";
    SHELLEXECUTEINFOW info { sizeof (info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = shell.toWideCharPointer();
    info.lpDirectory = system;
    info.lpParameters = args.toWideCharPointer();
    info.nShow = SW_HIDE;
    if (! ShellExecuteExW (&info))
        return false;
    sar::Handle child (info.hProcess);
    DWORD exit {};
    return child && WaitForSingleObject (child.get(), 120000) == WAIT_OBJECT_0
        && GetExitCodeProcess (child.get(), &exit) && ! exit
        && (remove ? ! installed() : installed() && process() && build() == applicationBuild());
}

DWORD process()
{
    SERVICE_STATUS_PROCESS status {};
    DWORD bytes {};
    if (auto manager = OpenSCManagerW (nullptr, nullptr, SC_MANAGER_CONNECT))
    {
        if (auto service = OpenServiceW (manager, name, SERVICE_QUERY_STATUS))
        {
            QueryServiceStatusEx (service, SC_STATUS_PROCESS_INFO, reinterpret_cast<BYTE*> (&status), sizeof (status), &bytes);
            CloseServiceHandle (service);
        }
        CloseServiceHandle (manager);
    }
    return status.dwCurrentState == SERVICE_RUNNING ? status.dwProcessId : 0;
}

bool pauseCables (bool pause)
{
    const auto pid = process();
    if (! pid)
        return true;
    sar::Handle event (OpenEventW (EVENT_MODIFY_STATE | READ_CONTROL, FALSE, pauseName (pid).toWideCharPointer()));
    return event && serviceOwned (event.get()) && (pause ? SetEvent (event.get()) : ResetEvent (event.get()));
}

int dispatch (const juce::String& sid)
{
    PSID parsed {};
    if (! ConvertStringSidToSidW (sid.toWideCharPointer(), &parsed))
        return 1;
    LocalFree (parsed);
    owner = sid;
    SERVICE_TABLE_ENTRYW services[] { { const_cast<LPWSTR> (name), run }, {} };
    return StartServiceCtrlDispatcherW (services) ? 0 : 1;
}

bool sync (const CableStore::List& list, CableOptions options)
{
    if (! CableStore::valid (list) || ! options.valid())
        return false;
    const auto text = CableStore::encode (list, options);
    if (manifest() == text)
        return true;
    HKEY key {};
    if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, config, 0, KEY_SET_VALUE, &key))
        return false;
    const std::wstring wide (text.toWideCharPointer());
    const auto result = RegSetValueExW (key, L"Cables", 0, REG_SZ, reinterpret_cast<const BYTE*> (wide.c_str()),
                                        static_cast<DWORD> ((wide.size() + 1) * sizeof (wchar_t)));
    RegCloseKey (key);
    return result == ERROR_SUCCESS;
}

std::shared_ptr<Link> Link::open (const VirtualCable& cable, DWORD pid, const juce::String& createFor)
{
    if (! pid || ! cable.endpoints())
        return {};
    const auto format = cable.range.selected();
    const auto id = "Global\\VstConnectorCable3-" + juce::String (pid) + "-" + cable.id + "-"
        + juce::String (format.hz) + "-" + juce::String (format.bits) + "-" + juce::String (format.count);
    const auto signal = id + "-request";
    const auto profileSignal = id + "-profile";
    auto link = std::make_shared<Link>();
    link->producer = createFor.isNotEmpty();
    if (link->producer)
    {
        PSECURITY_DESCRIPTOR sd {};
        if (! accessFor (createFor, sd))
            return {};
        SECURITY_ATTRIBUTES attributes { sizeof (attributes), sd, FALSE };
        link->mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE, 0, sizeof (Shared), id.toWideCharPointer()));
        if (link->mapping && GetLastError() != ERROR_ALREADY_EXISTS)
        {
            link->event.reset (CreateEventW (&attributes, FALSE, FALSE, signal.toWideCharPointer()));
            if (GetLastError() == ERROR_ALREADY_EXISTS)
                link->event.reset();
            link->profileEvent.reset (CreateEventW (&attributes, FALSE, FALSE, profileSignal.toWideCharPointer()));
            if (GetLastError() == ERROR_ALREADY_EXISTS)
                link->profileEvent.reset();
        }
        LocalFree (sd);
    }
    else
    {
        link->mapping.reset (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, id.toWideCharPointer()));
        link->event.reset (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, signal.toWideCharPointer()));
        link->profileEvent.reset (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, profileSignal.toWideCharPointer()));
        if (! link->profileEvent || ! serviceOwned (link->profileEvent.get()))
            return {};
        if (! link->mapping || ! link->event || ! serviceOwned (link->mapping.get()) || ! serviceOwned (link->event.get()))
            return {};
    }
    if (! link->mapping || ! link->event || ! link->profileEvent)
        return {};
    link->data = static_cast<Shared*> (MapViewOfFile (link->mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (Shared)));
    if (! link->data)
        return {};
    if (link->producer)
        new (link->data) Shared {};
    else if (link->data->closed)
        return {};
    return link;
}

Link::~Link()
{
    if (data)
    {
        if (producer)
            data->closed = true;
        UnmapViewOfFile (data);
    }
}
}
