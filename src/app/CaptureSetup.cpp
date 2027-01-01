#include "apo/CaptureHost.h"
#include "app/CaptureSetup.h"

#include "apo/CaptureApo.h"
#include "apo/StreamRoute.h"
#include "apo/RegistryNames.h"
#include "app/Sha256.h"
#include "audio/Wasapi.h"
#include "audio/StreamAudio.h"

#include <cfgmgr32.h>
#include <ktmw32.h>
#include <winternl.h>
#include <devicetopology.h>
#include <initguid.h>
#include <devpkey.h>
#include <sddl.h>
#include <shellapi.h>
#include <winsvc.h>

#include <optional>
#include <vector>

// Exported by Windows and documented as ZwDeleteKey, but missing in the headers of the SDK.
extern "C" NTSTATUS NTAPI NtDeleteKey (HANDLE key);

namespace
{

// Property names of effects, from the Windows SDK (audioenginebaseapo.h).
constexpr auto effectProperty = L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},";
constexpr auto modesProperty = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b},";
constexpr auto effectsOffValue = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
constexpr auto defaultMode = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";
constexpr auto deviceNameValue = L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6"; // DEVPKEY_DeviceInterface_FriendlyName
constexpr auto captureEndpoint = "{0.0.1.00000000}.";
constexpr auto renderEndpoint = "{0.0.0.00000000}.";
constexpr auto effectList = "\\AudioEngine\\AudioProcessingObjects\\"; // within the registered classes
constexpr auto protectedAudioValue = L"DisableProtectedAudioDG";
constexpr auto savedProtectedAudio = L"ProtectedAudio"; // our note: the DWORD the value had before
constexpr auto savedProtectedAudioMissing = L"ProtectedAudioMissing"; // our note: the value did not exist

enum Slot { legacyStream = 1, legacyPost = 2, stream = 5, mode = 6, endpoint = 7, firstComposite = 13, lastComposite = 15 };
constexpr auto equalizerPreMix = "{EACD2258-FCAC-4FF4-B36D-419E924A6D79}";
constexpr auto equalizerPostMix = "{EC1CC9CE-FAED-4822-828A-82A81A6F018F}";
constexpr auto savedEqualizer = L"EqualizerAPO";
constexpr auto savedOutput = L"OriginalEndpointEffects";
constexpr size_t maxGuidListBytes = 65536;
std::wstring effectsNote (const juce::String& id) { return (juce::String ("SfxEffectsOff:") + id).toWideCharPointer(); }

std::wstring effectAt (int slot) { return effectProperty + std::to_wstring (slot); }
std::wstring modesAt (int slot) { return modesProperty + std::to_wstring (slot); }

std::wstring wide (const juce::String& text) { return text.toWideCharPointer(); }

juce::String textOf (REFCLSID id)
{
    wchar_t text[40] {};
    StringFromGUID2 (id, text, ARRAYSIZE (text));
    return text;
}

bool isOurClass (const juce::String& text)
{
    CLSID id {};
    return text.isNotEmpty() && SUCCEEDED (CLSIDFromString (text.toWideCharPointer(), &id)) && apo::isCaptureClass (id);
}

/** An open registry key. The functions return Windows errors. */
class Key
{
public:
    explicit Key (HANDLE tx = nullptr) : transaction (tx) {}
    ~Key() { close(); }
    Key (const Key&) = delete;
    Key& operator= (const Key&) = delete;

    LSTATUS open (HKEY parent, const std::wstring& path, REGSAM access)
    {
        close();
        if (transaction)
            return RegOpenKeyTransactedW (parent, path.c_str(), 0, access, &key, transaction, nullptr);
        return RegOpenKeyExW (parent, path.c_str(), 0, access, &key);
    }

    LSTATUS create (HKEY parent, const std::wstring& path, DWORD options = REG_OPTION_NON_VOLATILE)
    {
        close();
        constexpr auto access = KEY_QUERY_VALUE | KEY_SET_VALUE | DELETE;
        if (transaction)
            return RegCreateKeyTransactedW (parent, path.c_str(), 0, nullptr, options, access, nullptr, &key, nullptr, transaction, nullptr);
        return RegCreateKeyExW (parent, path.c_str(), 0, nullptr, options, access, nullptr, &key, nullptr);
    }

    bool has (const std::wstring& name) const { return RegQueryValueExW (key, name.c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }

    bool missing (const std::wstring& name) const
    {
        return RegQueryValueExW (key, name.c_str(), nullptr, nullptr, nullptr, nullptr) == ERROR_FILE_NOT_FOUND;
    }

    juce::StringArray streamList() const { return guidList (effectAt (firstComposite)); }

    juce::StringArray guidList (const std::wstring& name) const
    {
        // Never rewrite a partial list (including data after an embedded terminator).
        DWORD bytes = 0, type = 0;
        if (RegQueryValueExW (key, name.c_str(), nullptr, &type, nullptr, &bytes) || type != REG_MULTI_SZ
            || bytes < 40 * sizeof (wchar_t) || bytes > maxGuidListBytes || bytes % sizeof (wchar_t)) return {};
        std::vector<wchar_t> data (bytes / sizeof (wchar_t));
        if (RegQueryValueExW (key, name.c_str(), nullptr, &type, reinterpret_cast<BYTE*> (data.data()), &bytes)
            || type != REG_MULTI_SZ || bytes != data.size() * sizeof (wchar_t) || data.back() || (data.size() - 1) % 39) return {};
        juce::StringArray list;
        for (size_t i = 0; i + 39 < data.size(); i += 39)
        {
            GUID id {};
            if (data[i] != L'{' || data[i + 38] || FAILED (CLSIDFromString (data.data() + i, &id))) return {};
            list.add (data.data() + i);
        }
        return list;
    }

    juce::String classId (int slot) const
    {
        wchar_t value[39] {};
        DWORD bytes = sizeof (value);
        if (RegGetValueW (key, nullptr, effectAt (slot).c_str(), RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS
            || bytes != sizeof (value) || wcslen (value) != 38)
            return {};
        return value;
    }

    juce::String text (const std::wstring& name) const
    {
        const auto all = texts (name);
        return all[0];
    }

    /** REG_SZ or REG_MULTI_SZ. Empty if there is no such value. */
    juce::StringArray texts (const std::wstring& name, bool* complete = nullptr) const
    {
        DWORD bytes = 0, type = 0;
        juce::StringArray result;
        constexpr DWORD kinds = RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ;
        const auto status = RegGetValueW (key, nullptr, name.c_str(), kinds, &type, nullptr, &bytes);
        if (complete)
            *complete = status == ERROR_FILE_NOT_FOUND;
        if (status != ERROR_SUCCESS)
            return result;
        std::vector<wchar_t> buffer (bytes / sizeof (wchar_t) + 2, L'\0');
        if (RegGetValueW (key, nullptr, name.c_str(), kinds, &type, buffer.data(), &bytes) != ERROR_SUCCESS)
            return result;
        if (complete)
            *complete = true;
        for (const wchar_t* next = buffer.data(); *next != 0; next += wcslen (next) + 1)
            result.add (next);
        return result;
    }

    std::optional<DWORD> number (const std::wstring& name) const
    {
        DWORD value = 0, bytes = sizeof (value);
        if (RegGetValueW (key, nullptr, name.c_str(), RRF_RT_REG_DWORD, nullptr, &value, &bytes) != ERROR_SUCCESS)
            return std::nullopt;
        return value;
    }

    LSTATUS set (const std::wstring& name, const std::wstring& value) const
    {
        return RegSetValueExW (key, name.c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*> (value.c_str()),
                               static_cast<DWORD> ((value.size() + 1) * sizeof (wchar_t)));
    }

    LSTATUS set (const std::wstring& name, DWORD value) const
    {
        return RegSetValueExW (key, name.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*> (&value), sizeof (value));
    }

    LSTATUS setList (const std::wstring& name, const juce::StringArray& values) const
    {
        std::wstring all;
        for (const auto& value : values)
            all.append (wide (value)).push_back (L'\0');
        all.push_back (L'\0');
        return RegSetValueExW (key, name.c_str(), 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*> (all.data()),
                               static_cast<DWORD> (all.size() * sizeof (wchar_t)));
    }

    LSTATUS removeValue (const std::wstring& name) const { return RegDeleteValueW (key, name.c_str()); }

    /** RegDeleteKey would check the permissions anew, although this handle may already delete the key. */
    LSTATUS removeIfEmpty()
    {
        DWORD values = 0, keys = 0;
        const auto status = RegQueryInfoKeyW (key, nullptr, nullptr, nullptr, &keys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
        if (status != ERROR_SUCCESS || values > 0 || keys > 0)
            return status;
        const auto result = RtlNtStatusToDosError (NtDeleteKey (key));
        close();
        return static_cast<LSTATUS> (result);
    }

    juce::StringArray subKeys (bool* complete = nullptr) const
    {
        juce::StringArray result;
        wchar_t name[256];
        LSTATUS status;
        for (DWORD length = ARRAYSIZE (name); (status = RegEnumKeyExW (key, static_cast<DWORD> (result.size()), name, &length, nullptr, nullptr, nullptr, nullptr)) == ERROR_SUCCESS;
             length = ARRAYSIZE (name))
            result.add (name);
        if (complete)
            *complete = status == ERROR_NO_MORE_ITEMS;
        return result;
    }

    void close()
    {
        if (key != nullptr)
            RegCloseKey (key);
        key = nullptr;
    }

private:
    HKEY key = nullptr;
    HANDLE transaction;
};

bool isEqualizerPair (const juce::StringArray& pair)
{
    return pair.size() == 2 && pair[0].equalsIgnoreCase (equalizerPreMix) && pair[1].equalsIgnoreCase (equalizerPostMix);
}

bool hasModernEffects (const Key& effects)
{
    for (int slot = stream; slot <= lastComposite; ++slot)
        if (effects.has (effectAt (slot)) || effects.has (modesAt (slot)))
            return true;
    return false;
}

// Only the two legacy Equalizer APO entries can be replaced. A mixed driver configuration is read-only.
juce::StringArray replaceablePair (const Key& effects)
{
    juce::StringArray pair { effects.classId (legacyStream), effects.classId (legacyPost) };
    if (! isEqualizerPair (pair) || effects.number (effectsOffValue).value_or (0) != 0 || hasModernEffects (effects))
        return {};
    return pair;
}

LSTATUS restoreEqualizer (const Key& effects, const juce::StringArray& pair)
{
    if (hasModernEffects (effects))
        return ERROR_SUCCESS;
    // Never combine a saved pair with a different effect installed in the meantime.
    for (const int slot : { legacyStream, legacyPost })
        if (effects.has (effectAt (slot)) && ! effects.classId (slot).equalsIgnoreCase (pair[slot - 1]))
            return ERROR_SUCCESS;
    for (const int slot : { legacyStream, legacyPost })
        if (! effects.has (effectAt (slot)))
            if (const auto status = effects.set (effectAt (slot), wide (pair[slot - 1])); status != ERROR_SUCCESS)
                return status;
    return ERROR_SUCCESS;
}

juce::uint32 failed (LSTATUS status) noexcept { return static_cast<juce::uint32> (status); }

/** Windows Audio loads only signed effects while Protected Audio DG is on. The value turns the check off system-wide. */
bool isProtectedAudioDisabled (const CaptureSetup::Places& places)
{
    Key audio;
    if (audio.open (places.hive, wide (places.audio), KEY_QUERY_VALUE) != ERROR_SUCCESS)
        return false;
    const auto value = audio.number (protectedAudioValue);
    return value.has_value() && *value == 1;
}

/** The key of a capture endpoint within "devices". Empty for anything that is not a well-formed ID, because the
    elevated instance gets it from outside. */
juce::String deviceKey (const juce::String& endpointId)
{
    const auto prefix = endpointId.startsWith (renderEndpoint) ? renderEndpoint : captureEndpoint;
    const auto guid = endpointId.fromFirstOccurrenceOf (prefix, false, false);
    GUID parsed {};
    if (! endpointId.startsWith (prefix) || guid.length() != 38 || FAILED (CLSIDFromString (guid.toWideCharPointer(), &parsed)))
        return {};
    return guid;
}

bool isUser (const juce::String& sidText)
{
    PSID sid = nullptr;
    if (! ConvertStringSidToSidW (sidText.toWideCharPointer(), &sid))
        return false;
    wchar_t name[256] {}, domain[256] {};
    DWORD nameLength = ARRAYSIZE (name), domainLength = ARRAYSIZE (domain);
    SID_NAME_USE use {};
    const auto found = LookupAccountSidW (nullptr, sid, name, &nameLength, domain, &domainLength, &use);
    LocalFree (sid);
    return found && use == SidTypeUser; // never a group, which would open the microphone to others
}

/** Lets this process create a key that only the audio service may otherwise create. The permissions stay as they are. */
void allowRestore()
{
    HANDLE raw = nullptr;
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES, &raw))
        return;
    const apo::Handle token (raw);
    for (const auto* name : { L"SeRestorePrivilege", L"SeBackupPrivilege" })
    {
        TOKEN_PRIVILEGES change { 1, {} };
        change.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (LookupPrivilegeValueW (nullptr, name, &change.Privileges[0].Luid))
            AdjustTokenPrivileges (token.get(), FALSE, &change, 0, nullptr, nullptr);
    }
}

/** Creates or opens the settings of a device with the right to create and delete the key itself. */
LSTATUS createProtected (const CaptureSetup::Places& places, Key& key, const std::wstring& path)
{
    if (places.needsElevation)
        allowRestore();
    return key.create (places.hive, path, places.needsElevation ? REG_OPTION_BACKUP_RESTORE : REG_OPTION_NON_VOLATILE);
}

bool setEndpointEnabled (const juce::String& id, bool enabled)
{
    auto policy = wasapi::audioPolicy();
    return policy && SUCCEEDED (policy->SetEndpointVisibility (id.toWideCharPointer(), enabled));
}

// Let Windows release the old graph and retry if the driver is still busy.
template <typename Enable>
bool enableAfterRestart (Enable enable)
{
    Sleep (500);
    for (int attempt = 0; attempt < 10; ++attempt)
    {
        if (attempt > 0)
            Sleep (300);
        if (enable())
            return true;
    }
    return false;
}

/** Windows reads the effects of a device when it appears. This is what "disable" and "enable" in the device manager
    do. Not marked as persistent, so even a crash in between leaves nothing behind after a restart. */
bool restartAudioDevice (const juce::String& endpointId)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IDeviceTopology> topology;
    ComPtr<IConnector> connector;
    LPWSTR connected = nullptr;
    if (FAILED (wasapi::createEnumerator (enumerator)) || FAILED (enumerator->GetDevice (endpointId.toWideCharPointer(), &device))
        || FAILED (device->Activate (__uuidof (IDeviceTopology), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (topology.GetAddressOf())))
        || FAILED (topology->GetConnector (0, &connector)) || FAILED (connector->GetDeviceIdConnectedTo (&connected)))
        return false;

    // {2}.\\?\usb#...#{interface class}\name/pin
    const auto path = juce::String (connected).fromFirstOccurrenceOf ("}.", false, false).upToLastOccurrenceOf ("/", false, false);
    CoTaskMemFree (connected);
    wchar_t instance[MAX_DEVICE_ID_LEN] {};
    ULONG bytes = sizeof (instance);
    DEVPROPTYPE type = 0;
    DEVINST node = 0;
    if (CM_Get_Device_Interface_PropertyW (path.toWideCharPointer(), &DEVPKEY_Device_InstanceId, &type, reinterpret_cast<BYTE*> (instance), &bytes, 0) != CR_SUCCESS
        || CM_Locate_DevNodeW (&node, instance, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return false;

    return CM_Disable_DevNode (node, CM_DISABLE_UI_NOT_OK) == CR_SUCCESS
        && enableAfterRestart ([node] { return CM_Enable_DevNode (node, 0) == CR_SUCCESS; });
}

// Initialize is the call that fails on a broken graph. Never start, play or read a stream.
juce::uint32 probeStream (const juce::String& id, bool requireOutputApo = false)
{
    wasapi::ComPtr<IAudioClient3> client;
    auto code = wasapi::activateClient (id, client);
    WAVEFORMATEX* raw = nullptr;
    if (SUCCEEDED (code))
        code = client->GetMixFormat (&raw);
    const wasapi::MixFormat format (raw);
    if (SUCCEEDED (code))
        code = client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST, 1000000, 0, format.get(), nullptr);
    if (FAILED (code)) return static_cast<juce::uint32> (code);
    return requireOutputApo && ! CaptureHost::hasOutputSession (id) ? ERROR_NOT_READY : 0;
}

juce::uint32 restartWindowsAudio()
{
    using Service = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype (&CloseServiceHandle)>;
    const Service manager (OpenSCManagerW (nullptr, nullptr, SC_MANAGER_CONNECT), CloseServiceHandle);
    if (! manager)
        return GetLastError();
    const Service audio (OpenServiceW (manager.get(), L"Audiosrv", SERVICE_QUERY_STATUS | SERVICE_STOP | SERVICE_START), CloseServiceHandle);
    if (! audio)
        return GetLastError();

    SERVICE_STATUS status {};
    const auto waitFor = [&] (DWORD state) -> DWORD
    {
        const auto started = GetTickCount64();
        while (GetTickCount64() - started < 30000)
        {
            if (! QueryServiceStatus (audio.get(), &status))
                return GetLastError();
            if (status.dwCurrentState == state)
                return ERROR_SUCCESS;
            Sleep (100);
        }
        return ERROR_TIMEOUT;
    };
    // The helper outlives the window. Never force-stop any dependent service.
    if (! ControlService (audio.get(), SERVICE_CONTROL_STOP, &status))
        return GetLastError();
    const auto stopped = waitFor (SERVICE_STOPPED);
    if (! StartServiceW (audio.get(), 0, nullptr))
    {
        const auto error = GetLastError();
        if (error != ERROR_SERVICE_ALREADY_RUNNING)
            return error;
        if (stopped != ERROR_SUCCESS)
            return stopped;
    }
    return waitFor (SERVICE_RUNNING);
}

} // namespace

CaptureSetup::Places CaptureSetup::Places::ofWindows()
{
    return { HKEY_LOCAL_MACHINE,
             "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Capture",
             "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio",
             "SOFTWARE\\Classes",
             apo::registry::ownKey,
             juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("VST Connector"),
             true,
             restartAudioDevice,
             "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render",
              ::setEndpointEnabled, [] (const auto& id) { return probeStream (id); }, restartWindowsAudio, streamAudio::checkOutput };
}

const juce::String& CaptureSetup::Places::rootFor (const juce::String& id) const
{
    return id.startsWith (renderEndpoint) ? outputs : devices;
}

static juce::String classForHash (const juce::String& digest, CLSID id = apo::captureClass)
{
    juce::MemoryBlock hash;
    hash.loadFromHexString (digest);
    if (hash.getSize() > apo::buildBytes)
        std::memcpy (id.Data4 + sizeof (id.Data4) - apo::buildBytes, hash.getData(), apo::buildBytes);
    return textOf (id);
}

CaptureSetup::CaptureSetup (Places placesToUse, juce::MemoryBlock dllBytes) : places (std::move (placesToUse)), dll (std::move (dllBytes))
{
    const auto digest = sha256 (dll);
    currentClass = classForHash (digest);

    // Same APO source, different link metadata. Reuse only verified release binaries.
    constexpr auto stable = "15655ff58b85b152b5e232a0ca25227ae799081c0d9d681ff74851efccf8d920";
    constexpr auto asioRelease = "2c52635960931270e801b9814dbedc4858425c473e6dda184a01d947aa25552c";
    if (places.hive == nullptr || (digest != stable && digest != asioRelease)
        || isCurrent (dllOf (currentClass)))
        return;
    for (const auto* previous : { stable, // 0.3.2 and 0.3.3
                                  "d128c35bf342b85d6e107d0a09ce4a2082dd8a33542a0d34e99ffb6d308576e0",  // 0.3.1
                                  "4b0877de701d9b2cc0ee05dfbc1db2dc4a81bd4cc9e36c7a68b48f3c269606bc" }) // 0.3.0
    {
        const auto id = classForHash (previous);
        const auto file = dllOf (id);
        Key registration;
        juce::MemoryBlock installed;
        if (file.getParentDirectory() == places.folder && file.getSize() == static_cast<juce::int64> (dll.getSize())
            && registration.open (places.hive, wide (places.classes + effectList + id), KEY_QUERY_VALUE) == ERROR_SUCCESS
            && file.loadFileAsData (installed) && sha256 (installed) == previous)
        {
            currentClass = id;
            dll = std::move (installed);
            return;
        }
    }
}

static juce::MemoryBlock dllResource (PCWSTR name)
{
    const auto resource = FindResourceW (nullptr, name, MAKEINTRESOURCEW (10)); // RT_RCDATA
    const auto loaded = resource != nullptr ? LoadResource (nullptr, resource) : nullptr;
    return loaded != nullptr ? juce::MemoryBlock (LockResource (loaded), SizeofResource (nullptr, resource)) : juce::MemoryBlock();
}

juce::MemoryBlock CaptureSetup::embeddedDll() { return dllResource (L"CAPTURE_APO"); }

static bool isStreamId (const juce::String& value)
{
    GUID id {};
    return value.length() == 38 && SUCCEEDED (CLSIDFromString (value.toWideCharPointer(), &id)) && apo::isStreamClass (id);
}

static bool compatibleOutput (const Key& fx, const juce::StringArray& list)
{
    const auto modes = fx.guidList (modesAt (endpoint));
    if (list.isEmpty() || ! fx.missing (effectAt (endpoint)) || ! fx.missing (effectAt (legacyPost))
        || ! fx.missing (effectAt (legacyStream)) || modes.size() != 1 || ! modes[0].equalsIgnoreCase (defaultMode)
        || (! fx.missing (effectsOffValue) && fx.number (effectsOffValue).value_or (2) > 1)) return false;
    for (int slot = firstComposite; slot < lastComposite; ++slot)
        if (! fx.missing (effectAt (slot)) && (fx.guidList (effectAt (slot)).isEmpty()
            || ! fx.missing (effectAt (slot - firstComposite + stream)))) return false;
    return std::ranges::count_if (list, isOurClass) <= 1 && std::ranges::none_of (list, isStreamId);
}

static bool vacantStream (const Key& fx)
{
    return fx.missing (effectAt (firstComposite)) && fx.missing (effectAt (stream))
        && fx.missing (effectAt (legacyStream)) && fx.missing (effectAt (legacyPost))
        && (fx.missing (modesAt (stream)) || fx.guidList (modesAt (stream)).contains (juce::String (defaultMode), true));
}

static constexpr DWORD keyAdded = 1, modesAdded = 2;
static const juce::StringArray defaultsForStream { juce::String (defaultMode), "{98951333-B9CD-48B1-A0A3-FF40682D73F7}",
                                                 "{4780004E-7133-41D8-8C74-660DADD2C0EE}" }; // Default, Communications, Media

static CaptureSetup::Trial trialKind (const Key& fx, const Key& notes, const std::wstring& added)
{
    using T = CaptureSetup::Trial;
    const auto flags = notes.number (added).value_or (4);
    if (flags > 3 || ! fx.missing (effectAt (legacyPost))
        || (! fx.missing (effectsOffValue) && fx.number (effectsOffValue) != DWORD { 0 })) return T::none;
    const auto modes = fx.guidList (modesAt (stream));
    const bool hasDefault = modes.contains (juce::String (defaultMode), true);
    // Modern mode/endpoint effects can take precedence over a legacy pre-mix effect.
    bool standalone = true;
    for (int slot = mode; slot <= lastComposite; ++slot)
        if (slot != firstComposite && (! fx.missing (effectAt (slot)) || ! fx.missing (modesAt (slot)))) standalone = false;
    if (! fx.missing (effectAt (legacyStream)))
        return standalone && isStreamId (fx.classId (legacyStream)) && fx.missing (effectAt (stream))
            && fx.missing (effectAt (firstComposite)) && ((flags & modesAdded) ? fx.missing (modesAt (stream)) : hasDefault)
            ? T::legacy : T::none;
    if (! hasDefault) return T::none;
    if (fx.missing (effectAt (firstComposite)) && isStreamId (fx.classId (stream))) return T::single;
    const auto list = fx.streamList();
    if (! fx.missing (effectAt (stream)) || list.size() != 1 || ! isStreamId (list[0])) return T::none;
    return standalone && (! (flags & modesAdded) || modes == defaultsForStream) ? T::compositeWithLegacy : T::composite;
}

CaptureSetup::Trial CaptureSetup::streamTrial (const juce::String& id) const
{
    Key fx, notes;
    if (! places.hive || ! id.startsWith (renderEndpoint) || deviceKey (id).isEmpty() || ! isActive (id)
        || fx.open (places.hive, wide (places.outputs + "\\" + deviceKey (id) + "\\FxProperties"), KEY_QUERY_VALUE)
        || notes.open (places.hive, wide (places.own), KEY_QUERY_VALUE)) return Trial::none;
    return trialKind (fx, notes, wide ("SfxAdded:" + id));
}

juce::String CaptureSetup::streamReport (const juce::String& id) const
{
    Key fx, registration, audio;
    if (! places.hive || ! id.startsWith (renderEndpoint) || deviceKey (id).isEmpty()
        || fx.open (places.hive, wide (places.outputs + "\\" + deviceKey (id) + "\\FxProperties"), KEY_QUERY_VALUE))
        return "FxProperties: unavailable";
    const auto list = fx.streamList();
    const auto single = fx.classId (stream);
    auto setup = *this;
    if (places.needsElevation) setup.dll = dllResource (L"STREAM_APO");
    const auto clsid = classForHash (sha256 (setup.dll), apo::streamClass);
    const auto file = dllOf (clsid);
    const auto modes = fx.guidList (modesAt (stream));
    const auto value = [] (const Key& key, const std::wstring& name)
    {
        if (const auto number = key.number (name)) return juce::String (*number);
        return juce::String (key.missing (name) ? "absent" : "unknown");
    };
    juce::String report;
    report << "FX1=" << (fx.classId (legacyStream).equalsIgnoreCase (clsid) ? "ours" : fx.missing (effectAt (legacyStream)) ? "absent" : "other")
           << " FX5=" << (single.equalsIgnoreCase (clsid) ? "ours" : fx.missing (effectAt (stream)) ? "absent" : "other")
           << " FX13.count=" << list.size() << " FX13.ours=" << int (list.contains (clsid, true))
           << " modes=" << modes.joinIntoString (",") << "\r\nDisableSysFx=" << value (fx, effectsOffValue)
           << " DisableProtectedAudioDG=" << (audio.open (places.hive, wide (places.audio), KEY_QUERY_VALUE)
                                               ? juce::String ("unknown") : value (audio, protectedAudioValue))
           << " APO.key=" << int (! registration.open (places.hive, wide (places.classes + effectList + clsid), KEY_QUERY_VALUE))
           << " COM.dll=" << (! file.existsAsFile() ? "unavailable" : setup.isCurrent (file) ? "ok" : "mismatch/unreadable");
    return report;
}

CaptureSetup::StreamState CaptureSetup::streamState (const juce::String& id) const
{
    Key fx;
    if (! places.hive || ! id.startsWith (renderEndpoint) || deviceKey (id).isEmpty()) return StreamState::unsupported;
    const auto opened = fx.open (places.hive, wide (places.outputs + "\\" + deviceKey (id) + "\\FxProperties"), KEY_QUERY_VALUE);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
        return isActive (id) ? StreamState::empty : StreamState::unsupported;
    if (opened) return StreamState::unsupported;
    auto list = fx.streamList();
    if (isStreamId (fx.classId (legacyStream))) list.add (fx.classId (legacyStream));
    if (isStreamId (fx.classId (stream))) list.add (fx.classId (stream));
    const auto disabled = fx.number (effectsOffValue);
    for (const auto& value : list)
        if (isStreamId (value))
        {
            const auto bytes = places.needsElevation ? dllResource (L"STREAM_APO") : dll;
            if (! value.equalsIgnoreCase (classForHash (sha256 (bytes), apo::streamClass))) return StreamState::outdated;
            return disabled == DWORD { 1 } ? StreamState::installedEffectsOff : StreamState::installed;
        }
    if (! isActive (id) || (! fx.missing (effectsOffValue) && (! disabled || *disabled > 1))) return StreamState::unsupported;
    if (list.isEmpty())
    {
        if (! vacantStream (fx)) return StreamState::unsupported;
        return disabled == DWORD { 1 } ? StreamState::emptyEffectsOff : StreamState::empty;
    }
    if (! fx.missing (effectAt (stream)) || ! fx.guidList (modesAt (stream)).contains (juce::String (defaultMode), true))
        return StreamState::unsupported;
    if (disabled == DWORD { 1 }) return StreamState::effectsOff;
    return isProtectedAudioDisabled (places) ? StreamState::available : StreamState::protectedAudio;
}

// Only a newly created, standalone registration may be moved. Stay in the same
// elevated helper so that closing the settings window cannot interrupt rollback.
CaptureSetup::Outcome CaptureSetup::selectStream (const juce::String& id) const
{
    using P = streamAudio::Probe;
    using Kind = Outcome::Kind;
    const auto undo = [&] (juce::uint32 reason)
    {
        if (streamState (id) != StreamState::installed || streamTrial (id) == Trial::none)
            return Outcome { Kind::failed, ERROR_RETRY };
        const auto removed = changeStream (id, Action::streamOff);
        return removed.kind == Kind::done ? Outcome { Kind::failed, reason } : Outcome { Kind::failed, ERROR_RETRY };
    };
    const auto first = streamTrial (id);
    if (first != Trial::composite && first != Trial::compositeWithLegacy) return { Kind::failed, ERROR_RETRY };
    for (auto method : { first, Trial::single, Trial::legacy })
    {
        if (method == Trial::legacy && first != Trial::compositeWithLegacy) break;
        if (method != first)
        {
            if (method == Trial::legacy)
            {
                const auto back = changeStream (id, Action::streamComposite);
                if (back.kind != Kind::done) return undo (back.code);
            }
            const auto moved = changeStream (id, method == Trial::single ? Action::streamSingle : Action::streamLegacy);
            if (moved.kind != Kind::done) return undo (moved.code);
        }
        const auto check = places.verifyEffect (id);
        if (streamTrial (id) != method) return { Kind::failed, ERROR_RETRY };
        if (check.playback == P::ready || check.communications == P::ready) return {};
        if (check.playback == P::format || check.communications == P::format) return undo (ERROR_BAD_FORMAT);
        // Missing events or a partially initialised effect are not evidence of an ignored slot.
        if (check.playback != P::unmatched || check.communications != P::unmatched) return undo (ERROR_NOT_READY);
    }
    return undo (ERROR_NOT_SUPPORTED);
}

struct CaptureSetup::OutputRefresh
{
    const CaptureSetup& setup;
    const juce::String& id;
    bool active;
    wasapi::ComPtr<IMMDeviceEnumerator> devices;
    wasapi::ComPtr<wasapi::PolicyConfig> policy;
    juce::StringArray defaults;

    juce::String primary (ERole role) const
    {
        wasapi::ComPtr<IMMDevice> device;
        if (SUCCEEDED (devices->GetDefaultAudioEndpoint (eRender, role, &device))) return wasapi::readId (*device.Get());
        return {};
    }

    bool prepare()
    {
        if (! setup.places.needsElevation) return true;
        policy = wasapi::audioPolicy();
        if (! policy || FAILED (wasapi::createEnumerator (devices))) return false;
        for (auto role : { eConsole, eMultimedia, eCommunications })
        {
            defaults.add (primary (role));
            if (active && defaults[int (role)].isEmpty()) return false;
        }
        return true;
    }

    bool operator()() const
    {
        if (! active) return true;
        bool ok = setup.isActive (id) ? setup.restartEndpoint (id).kind == Outcome::Kind::done
                                      : enableAfterRestart ([&] { return setup.places.setEndpointEnabled (id, true) && setup.isActive (id); });
        if (policy)
            for (auto role : { eConsole, eMultimedia, eCommunications })
            {
                const auto& saved = defaults[int (role)];
                if (! saved.equalsIgnoreCase (primary (role)))
                {
                    if (FAILED (policy->SetDefaultEndpoint (saved.toWideCharPointer(), role))) ok = false;
                    Sleep (100);
                    if (! saved.equalsIgnoreCase (primary (role))) ok = false;
                }
            }
        return ok;
    }
};

CaptureSetup::Outcome CaptureSetup::joinOutput (const juce::String& id, const juce::String& user, Action action) const
{
    using Kind = Outcome::Kind;
    const auto before = state (id);
    const bool update = action == Action::install;
    const bool turnOn = action == Action::joinOutputWithEffects;
    if (! id.startsWith (renderEndpoint) || ! isActive (id)
        || (update ? ! before.compositeOutput || before.obstacle != Obstacle::none : before.joinOutput != action))
        return { Kind::blocked, ERROR_NOT_SUPPORTED };

    OutputRefresh refresh { *this, id, true };
    if (! refresh.prepare() || ! places.setEndpointEnabled) return { Kind::failed, ERROR_NOT_READY };
    const auto path = wide (places.outputs + "\\" + deviceKey (id) + "\\FxProperties");
    const auto ownPath = wide (places.own + "\\" + id);
    const auto slot = effectAt (lastComposite);
    const auto note = effectsNote (id);
    Key original;
    if (original.open (places.hive, path, KEY_QUERY_VALUE)) return { Kind::failed, ERROR_RETRY };
    const auto saved = original.guidList (slot);
    if (! compatibleOutput (original, saved)) return { Kind::blocked, ERROR_RETRY };
    auto target = saved;
    for (int i = target.size(); --i >= 0;)
        if (isOurClass (target[i])) target.remove (i);
    if ((target != saved) != before.installed) return { Kind::blocked, ERROR_RETRY };
    // Keep driver processing (including any speaker protection) after our chain.
    target.insert (0, currentClass);
    if ((39 * target.size() + 1) * sizeof (wchar_t) > maxGuidListBytes) return { Kind::blocked, ERROR_INVALID_DATA };
    original.close();
    juce::String previousUser;
    bool hadRecord = false, remembered = false;
    const auto apply = [&] (bool undo)
    {
        const auto raw = CreateTransaction (nullptr, nullptr, 0, 0, 0, 0, nullptr);
        if (raw == INVALID_HANDLE_VALUE) return false;
        const apo::Handle transaction (raw);
        Key fx (raw), own (raw), notes (raw);
        if (fx.open (places.hive, path, KEY_QUERY_VALUE) || createProtected (places, fx, path)
            || fx.guidList (slot) != (undo ? target : saved) || notes.create (places.hive, wide (places.own))) return false;
        const auto opened = own.open (places.hive, ownPath, KEY_QUERY_VALUE | KEY_SET_VALUE);
        if (! undo)
        {
            hadRecord = opened == ERROR_SUCCESS;
            if (! compatibleOutput (fx, saved) || (fx.number (effectsOffValue) == DWORD { 1 }) != turnOn
                || (hadRecord ? ! update || ! own.has (savedOutput) : opened != ERROR_FILE_NOT_FOUND)) return false;
            previousUser = own.text (apo::registry::user);
            if (! hadRecord && (own.create (places.hive, ownPath) || own.setList (savedOutput, saved))) return false;
            remembered = notes.number (note) == DWORD { 1 };
            if (own.set (apo::registry::user, wide (user)) || fx.setList (slot, target)
                || (turnOn && (notes.set (note, DWORD { 1 }) || fx.set (effectsOffValue, DWORD { 0 })))) return false;
        }
        else
        {
            if (opened || own.text (apo::registry::user) != user || fx.setList (slot, saved)) return false;
            if (hadRecord ? own.set (apo::registry::user, wide (previousUser))
                          : RegDeleteKeyTransactedW (places.hive, ownPath.c_str(), 0, 0, raw, nullptr)) return false;
            if (turnOn && ((fx.number (effectsOffValue) == DWORD { 0 } && fx.set (effectsOffValue, DWORD { 1 }))
                           || (! remembered && notes.removeValue (note)))) return false;
        }
        return CommitTransaction (raw) != FALSE;
    };

    const auto verify = [&]
    {
        if (! refresh()) return false;
        const auto after = state (id);
        return after.installed && after.obstacle == Obstacle::none
            && (places.needsElevation ? probeStream (id, true) : checkStream (id)) == 0;
    };
    std::function<juce::uint32()> rollbackProtection;
    auto error = registerDll();
    if (! error) error = disableProtectedAudio (&rollbackProtection);
    if (! error)
    {
        if (! apply (false)) error = ERROR_RETRY;
        else if (! verify())
            error = apply (true) && refresh() ? ERROR_DEVICE_NOT_AVAILABLE : ERROR_RETRY;
    }
    if (error && rollbackProtection)
        if (const auto failedUndo = rollbackProtection()) error = failedUndo;
    const auto cleanup = unregisterUnused();
    return error || cleanup ? Outcome { Kind::failed, cleanup ? cleanup : error } : Outcome {};
}

CaptureSetup::Outcome CaptureSetup::changeStream (const juce::String& id, Action action) const
{
    const auto before = streamState (id);
    const bool legacy = action == Action::streamLegacy || action == Action::restoreLegacy;
    const bool convert = legacy || action == Action::streamSingle || action == Action::streamComposite;
    const int scalar = legacy ? legacyStream : stream;
    const bool toList = action == Action::streamComposite || action == Action::restoreLegacy;
    const auto matches = [=] (Trial trial, bool list)
    {
        if (! list) return trial == (legacy ? Trial::legacy : Trial::single);
        return trial == Trial::compositeWithLegacy || (! legacy && trial == Trial::composite);
    };
    const bool enable = action != Action::streamOff;
    const bool first = action == Action::streamCreate || action == Action::streamCreateWithEffects;
    const bool turnOn = action == Action::streamOnWithEffects || action == Action::streamCreateWithEffects;
    const bool attached = before == StreamState::installedEffectsOff;
    if (convert ? before != StreamState::installed || ! matches (streamTrial (id), ! toList)
        : enable ? streamConnection (before) != action
               : before != StreamState::installed && before != StreamState::outdated && ! attached)
        return { Outcome::Kind::blocked, ERROR_NOT_SUPPORTED };
    Key fx;
    const auto path = wide (places.outputs + "\\" + deviceKey (id) + "\\FxProperties");
    const auto openFx = [&] { return fx.open (places.hive, path, places.needsElevation ? KEY_QUERY_VALUE : KEY_QUERY_VALUE | KEY_SET_VALUE); };
    const auto opened = openFx();
    if (opened && (! first || (opened != ERROR_FILE_NOT_FOUND && opened != ERROR_PATH_NOT_FOUND)))
        return { Outcome::Kind::failed, failed (opened) };
    const int singleSlot = ! opened && isStreamId (fx.classId (legacyStream)) ? legacyStream : stream;
    const bool single = ! opened && isStreamId (fx.classId (singleSlot));
    const auto original = single ? juce::StringArray { fx.classId (singleSlot) } : opened ? juce::StringArray() : fx.streamList();
    auto next = original;
    for (int i = next.size(); --i >= 0;)
        if (isStreamId (next[i])) next.remove (i);
    if (original.isEmpty() != first || ((enable && ! attached && ! convert) != (next == original))) return { Outcome::Kind::failed, ERROR_RETRY };
    const auto previous = opened ? std::nullopt : fx.number (effectsOffValue);
    if (enable && (turnOn ? previous != DWORD { 1 } : ! opened && ! fx.missing (effectsOffValue) && previous != DWORD { 0 }))
        return { Outcome::Kind::failed, ERROR_RETRY };
    const bool active = isActive (id);
    OutputRefresh refresh { *this, id, active };
    if (! refresh.prepare()) return { Outcome::Kind::failed, ERROR_NOT_READY };
    const auto& policy = refresh.policy;
    const auto added = wide ("SfxAdded:" + id);
    bool removedModes = false;
    DWORD removedFlags = 0;
    // A first SFX has no list to append to. Commit its list, modes and ownership together.
    const auto changeFirst = [&] (const juce::StringArray& expected, const juce::StringArray& target)
    {
        fx.close();
        const auto raw = CreateTransaction (nullptr, nullptr, 0, 0, 0, 0, nullptr);
        if (raw == INVALID_HANDLE_VALUE) return false;
        const apo::Handle transaction (raw);
        Key effects (raw), notes (raw), device (raw);
        if (device.open (places.hive, wide (places.outputs + "\\" + deviceKey (id)), KEY_QUERY_VALUE)) return false;
        const auto status = effects.open (places.hive, path, KEY_QUERY_VALUE);
        const bool absent = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
        if ((status && ! absent) || createProtected (places, effects, path)
            || (single ? (expected.isEmpty() ? ! effects.missing (effectAt (singleSlot)) : effects.classId (singleSlot) != expected[0])
                       : effects.streamList() != expected)
            || notes.create (places.hive, wide (places.own))) return false;
        const auto slot = effectAt (single ? singleSlot : firstComposite);
        const auto modes = modesAt (stream);
        if (expected.isEmpty())
        {
            if (! notes.missing (added) || ! effects.missing (slot)) return false;
            if (enable && (! vacantStream (effects) || effects.number (effectsOffValue) != previous
                           || (! previous && ! effects.missing (effectsOffValue)))) return false;
            const bool addModes = (enable || removedModes) && effects.missing (modes);
            if ((single ? effects.set (slot, wide (target[0])) : effects.setList (slot, target))
                || (addModes && effects.setList (modes, defaultsForStream))
                || notes.set (added, enable ? (absent ? keyAdded : 0) | (addModes ? modesAdded : 0) : removedFlags)) return false;
        }
        else
        {
            removedFlags = notes.number (added).value_or (0);
            if (effects.removeValue (slot) || (notes.has (added) && notes.removeValue (added))) return false;
            removedModes = singleSlot != legacyStream && (removedFlags & modesAdded) && effects.guidList (modes) == defaultsForStream
                && effects.missing (effectAt (stream)) && effects.missing (effectAt (firstComposite));
            if (removedModes && effects.removeValue (modes)) return false;
            if ((removedFlags & keyAdded) && effects.removeIfEmpty()) return false;
        }
        return CommitTransaction (raw) != FALSE;
    };
    const auto apply = [&] (const juce::StringArray& expected, const juce::StringArray& target)
    {
        if (expected.isEmpty() || target.isEmpty()) return changeFirst (expected, target);
        if (fx.streamList() != expected) return false;
        if (! places.needsElevation) return fx.setList (effectAt (firstComposite), target) == ERROR_SUCCESS;
        std::vector<PWSTR> entries;
        for (const auto& s : target) entries.push_back (const_cast<PWSTR> (static_cast<PCWSTR> (s.toWideCharPointer())));
        const PROPERTYKEY property { { 0xd04e05a6, 0x594b, 0x4fb6, { 0xa8, 0x0d, 0x01, 0xaf, 0x5e, 0xed, 0x7d, 0x1d } }, firstComposite };
        PROPVARIANT value {};
        value.vt = VT_VECTOR | VT_LPWSTR;
        value.calpwstr = { static_cast<ULONG> (entries.size()), entries.data() };
        return SUCCEEDED (policy->SetPropertyValue (id.toWideCharPointer(), TRUE, property, &value)) && fx.streamList() == target;
    };
    if (convert)
    {
        // Move only our sole trial entry. A driver change during UAC invalidates the request.
        fx.close();
        const auto moveTrial = [&] (bool list)
        {
            const auto raw = CreateTransaction (nullptr, nullptr, 0, 0, 0, 0, nullptr);
            if (raw == INVALID_HANDLE_VALUE) return false;
            const apo::Handle transaction (raw);
            Key effects (raw), notes (raw);
            if (notes.open (places.hive, wide (places.own), KEY_QUERY_VALUE)
                || effects.open (places.hive, path, KEY_QUERY_VALUE) || createProtected (places, effects, path)
                || ! matches (trialKind (effects, notes, added), ! list)) return false;
            const auto clsid = list ? effects.classId (scalar) : effects.streamList()[0];
            if (! clsid.equalsIgnoreCase (currentClass)
                || effects.removeValue (effectAt (list ? scalar : firstComposite))) return false;
            if (legacy && (notes.number (added).value_or (0) & modesAdded)
                && (list ? effects.setList (modesAt (stream), defaultsForStream) : effects.removeValue (modesAt (stream)))) return false;
            const auto error = list ? effects.setList (effectAt (firstComposite), { clsid })
                                    : effects.set (effectAt (scalar), wide (clsid));
            return ! error && CommitTransaction (raw) != FALSE;
        };
        if (! active || ! moveTrial (toList)) return { Outcome::Kind::failed, ERROR_RETRY };
        if (refresh() && matches (streamTrial (id), toList) && checkStream (id) == 0) return {};
        if (! moveTrial (! toList)) return { Outcome::Kind::failed, ERROR_RETRY };
        refresh();
        return { Outcome::Kind::failed, ERROR_DEVICE_NOT_AVAILABLE };
    }
    // Both effects need the same Windows enhancements switch.
    Key own;
    const auto note = effectsNote (id);
    bool remembered = false;
    bool ownOpen = false;
    if (turnOn || ! enable)
    {
        const auto error = turnOn ? own.create (places.hive, wide (places.own))
                                  : own.open (places.hive, wide (places.own), KEY_QUERY_VALUE | KEY_SET_VALUE);
        if (error && (turnOn || (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)))
            return { Outcome::Kind::failed, failed (error) };
        ownOpen = error == ERROR_SUCCESS;
        remembered = ownOpen && own.number (note) == DWORD { 1 };
    }
    const bool keepSwitch = ! enable && std::ranges::any_of (fx.guidList (effectAt (lastComposite)), isOurClass);
    const bool restore = ! enable && ! keepSwitch && remembered && previous == DWORD { 0 };

    std::function<juce::uint32()> rollbackProtection;
    if (enable && ! isProtectedAudioDisabled (places))
    {
        if (const auto error = disableProtectedAudio (&rollbackProtection))
        {
            unregisterUnused();
            return { Outcome::Kind::failed, error };
        }
    }

    const auto switchEffects = [&] (DWORD from, DWORD to)
    {
        if (openFx() || fx.number (effectsOffValue) != from) return false;
        if (! policy) return fx.set (effectsOffValue, to) == ERROR_SUCCESS;
        PROPVARIANT value {};
        value.vt = VT_UI4;
        value.ulVal = to;
        constexpr PROPERTYKEY property { { 0x1da5d803, 0xd492, 0x4edd, { 0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e } }, 5 };
        return SUCCEEDED (policy->SetPropertyValue (id.toWideCharPointer(), TRUE, property, &value))
            && fx.number (effectsOffValue) == to;
    };
    if (enable && ! attached)
    {
        if (const auto error = registerDll())
        {
            const auto rolledBack = rollbackProtection ? rollbackProtection() : 0;
            const auto cleanup = unregisterUnused();
            return { Outcome::Kind::failed, error != 0 ? error : (cleanup ? cleanup : rolledBack) };
        }
        next.add (currentClass);
    }
    else if (enable) next = original;
    const bool recorded = ! turnOn || remembered || own.set (note, DWORD { 1 }) == ERROR_SUCCESS;
    const bool listed = recorded && (next == original || apply (original, next));
    const bool switched = listed && ((turnOn && switchEffects (1, 0)) || (restore && switchEffects (0, 1)));
    const bool refreshed = listed && ((! turnOn && ! restore) || switched) && refresh();
    const bool changed = refreshed && (! first || (streamState (id) == StreamState::installed && checkStream (id) == 0));
    bool reverted = true;
    if (! changed)
    {
        if (switched) reverted = switchEffects (turnOn ? 0 : 1, turnOn ? 1 : 0);
        if (listed || (! first && ! next.isEmpty() && fx.streamList() == next))
        {
            if (next != original && ! apply (next, original)) reverted = false;
            refresh();
        }
    }
    if (changed && ! enable && ownOpen && ! next.isEmpty()) own.removeValue (added);
    if ((changed && ! enable && ! keepSwitch && remembered) || (! changed && turnOn && ! remembered && (! switched || (! openFx() && fx.number (effectsOffValue) == DWORD { 1 }))))
        own.removeValue (note);
    const auto protectionError = ! changed && rollbackProtection ? rollbackProtection() : 0u;
    if (! changed && ownOpen)
        own.removeIfEmpty();
    const auto cleanup = unregisterUnused();
    if (first && ! changed && ! cleanup && ! protectionError && reverted)
        return { Outcome::Kind::failed, failed (! listed ? ERROR_WRITE_FAULT : ! refreshed ? ERROR_NOT_READY : ERROR_DEVICE_NOT_AVAILABLE) };
    if (! changed || cleanup || protectionError)
        return { Outcome::Kind::failed, cleanup ? cleanup : (protectionError ? protectionError : ERROR_RETRY) };
    return {};
}

juce::String CaptureSetup::currentUser()
{
    HANDLE raw = nullptr;
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &raw))
        return {};
    const apo::Handle token (raw);
    alignas (TOKEN_USER) BYTE buffer[sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE] {};
    DWORD bytes = 0;
    LPWSTR text = nullptr;
    if (! GetTokenInformation (token.get(), TokenUser, buffer, sizeof (buffer), &bytes)
        || ! ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER*> (buffer)->User.Sid, &text))
        return {};
    const juce::String result (text);
    LocalFree (text);
    return result;
}

CaptureSetup::State CaptureSetup::state (const juce::String& endpointId) const
{
    const auto device = deviceKey (endpointId);
    State result;
    const auto& root = places.rootFor (endpointId);
    if (places.hive == nullptr || device.isEmpty() || root.isEmpty())
    {
        result.obstacle = Obstacle::unknownDevice;
        return result;
    }

    Key key, own, effects;
    const auto isNoted = own.open (places.hive, wide (places.own + "\\" + endpointId), KEY_QUERY_VALUE) == ERROR_SUCCESS;
    result.compositeOutput = isNoted && endpointId.startsWith (renderEndpoint) && own.has (savedOutput);
    result.enabled = result.outdated = isNoted;
    if (key.open (places.hive, wide (root + "\\" + device), KEY_QUERY_VALUE) != ERROR_SUCCESS)
    {
        result.obstacle = Obstacle::unknownDevice;
        return result;
    }

    const auto opened = effects.open (places.hive, wide (root + "\\" + device + "\\FxProperties"), KEY_QUERY_VALUE);
    if (opened == ERROR_SUCCESS)
    {
        auto current = effects.text (effectAt (endpoint));
        const auto list = endpointId.startsWith (renderEndpoint) ? effects.guidList (effectAt (lastComposite)) : juce::StringArray();
        for (const auto& entry : list)
            if (isOurClass (entry))
            {
                current = entry;
                result.compositeOutput = true;
            }
        result.installed = isOurClass (current);
        result.enabled = isNoted || result.installed;
        result.outdated = result.enabled && (! isNoted || ! current.equalsIgnoreCase (currentClass) || own.text (apo::registry::user) != currentUser()
                                             || ! isCurrent (dllOf (currentClass)));
        juce::StringArray conflicts;
        bool isOccupied = false;
        const auto checkSlot = [&] (int slot)
        {
            if (! effects.has (effectAt (slot)))
                return;
            isOccupied = true;
            for (const auto& id : effects.texts (effectAt (slot)))
            {
                if (id.equalsIgnoreCase (equalizerPreMix) || id.equalsIgnoreCase (equalizerPostMix))
                {
                    conflicts.addIfNotAlreadyThere ("Equalizer APO");
                    continue;
                }
                GUID clsid {};
                if (id.length() != 38 || FAILED (CLSIDFromString (id.toWideCharPointer(), &clsid)))
                    continue;
                Key registration;
                juce::String name;
                if (registration.open (places.hive, wide (places.classes + effectList + id), KEY_QUERY_VALUE) == ERROR_SUCCESS)
                    name = registration.text (L"FriendlyName");
                if (name.isEmpty() && registration.open (places.hive, wide (places.classes + "\\CLSID\\" + id), KEY_QUERY_VALUE) == ERROR_SUCCESS)
                    name = registration.text ({});
                if (name.isEmpty())
                    name = dllOf (id).getFileName();
                conflicts.addIfNotAlreadyThere (name.isEmpty() ? id : name);
            }
        };
        if (! result.installed)
            checkSlot (endpoint);
        checkSlot (legacyPost);

        // Only a separate, confirmed operation can join a driver's endpoint list.
        for (int slot = firstComposite; slot <= lastComposite; ++slot)
            checkSlot (slot);
        if (const auto modes = effects.texts (modesAt (endpoint)); ! modes.isEmpty() && ! modes.contains (juce::String (defaultMode), true))
            isOccupied = true;

        const bool disabled = effects.number (effectsOffValue).value_or (0) != 0;
        if (compatibleOutput (effects, list) && (! isNoted || own.has (savedOutput)))
        {
            if (result.enabled)
            {
                result.compositeOutput = true;
                isOccupied = false;
            }
            else if (isActive (endpointId))
                result.joinOutput = disabled ? Action::joinOutputWithEffects : Action::joinOutput;
        }
        else if (result.compositeOutput) isOccupied = true;
        if (isOccupied)
        {
            result.obstacle = Obstacle::occupied;
            result.conflictingEffects = conflicts.joinIntoString (", ");
            if (! result.enabled && ! replaceablePair (effects).isEmpty())
                result.replaceableEqualizer = equalizerDll();
        }
        else if (disabled)
            result.obstacle = Obstacle::effectsOff;
    }

    else if (opened != ERROR_FILE_NOT_FOUND && opened != ERROR_PATH_NOT_FOUND)
        result.obstacle = Obstacle::unknownDevice;

    // Without value 1 of the user's own the audio service only loads components with a signature of Microsoft.
    if (result.enabled && ! isProtectedAudioDisabled (places))
        result.outdated = true;

    return result;
}

std::vector<CaptureSetup::Microphone> CaptureSetup::enabled() const
{
    std::vector<Microphone> result;
    Key devices, own;
    if (places.hive == nullptr)
        return result;

    juce::StringArray ids;
    if (own.open (places.hive, wide (places.own), KEY_ENUMERATE_SUB_KEYS) == ERROR_SUCCESS)
        ids = own.subKeys();
    for (const auto* prefix : { captureEndpoint, renderEndpoint })
    {
        const auto& root = places.rootFor (prefix);
        if (root.isNotEmpty() && devices.open (places.hive, wide (root), KEY_ENUMERATE_SUB_KEYS) == ERROR_SUCCESS)
            for (const auto& device : devices.subKeys())
                ids.addIfNotAlreadyThere (prefix + device, true);
    }

    for (const auto& id : ids)
        if (state (id).enabled)
        {
            Key note, properties;
            const auto isOurs = note.open (places.hive, wide (places.own + "\\" + id), KEY_QUERY_VALUE) == ERROR_SUCCESS
                             && note.text (apo::registry::user) == currentUser();
            juce::String name;
            if (properties.open (places.hive, wide (places.rootFor (id) + "\\" + deviceKey (id) + "\\Properties"), KEY_QUERY_VALUE) == ERROR_SUCCESS)
                name = properties.text (deviceNameValue);
            result.push_back ({ id, name.isEmpty() ? id : name, isOurs });
        }
    return result;
}

bool CaptureSetup::isActive (const juce::String& endpointId) const
{
    Key device;
    return device.open (places.hive, wide (places.rootFor (endpointId) + "\\" + deviceKey (endpointId)), KEY_QUERY_VALUE) == ERROR_SUCCESS
        && (device.number (L"DeviceState").value_or (0) & 0xf) == DEVICE_STATE_ACTIVE; // Windows keeps marks of its own above
}

juce::uint32 CaptureSetup::checkStream (const juce::String& id) const
{
    if (! places.checkStream || ! isActive (id))
        return ERROR_DEVICE_NOT_AVAILABLE;
    return places.checkStream (id);
}

CaptureSetup::Outcome CaptureSetup::restartEndpoint (const juce::String& id) const
{
    if (! places.setEndpointEnabled || ! isActive (id))
        return { Outcome::Kind::failed, ERROR_DEVICE_NOT_AVAILABLE };
    if (! places.setEndpointEnabled (id, false))
        return { Outcome::Kind::failed, ERROR_NOT_SUPPORTED };

    if (! enableAfterRestart ([&] { return places.setEndpointEnabled (id, true) && isActive (id); }))
        return { Outcome::Kind::failed, ERROR_NOT_READY };
    return {};
}

namespace
{

const juce::StringArray setupCommands { "on", "off", "replace-equalizer", "restart", "move", "restart-audio", "stream-on", "stream-off",
                                       "stream-on-with-effects", "stream-create", "stream-create-with-effects", "stream-single", "stream-composite",
                                       "stream-legacy", "restore-legacy", "join-output", "join-output-with-effects" };

/** A separate process can finish re-enabling the endpoint even if the UI closes. */
CaptureSetup::Outcome runHelper (const std::wstring& program, const std::wstring& parameters, bool elevate)
{
    using Outcome = CaptureSetup::Outcome;
    SHELLEXECUTEINFOW info { sizeof (info) };
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = elevate ? L"runas" : L"open";
    info.lpFile = program.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_HIDE;

    if (! ShellExecuteExW (&info) || info.hProcess == nullptr)
    {
        const auto error = GetLastError();
        return { error == ERROR_CANCELLED ? Outcome::Kind::cancelled : Outcome::Kind::failed, error };
    }

    const apo::Handle process (info.hProcess);
    DWORD exitCode = 0;
    WaitForSingleObject (process.get(), INFINITE);
    if (! GetExitCodeProcess (process.get(), &exitCode))
        return { Outcome::Kind::failed, GetLastError() };
    return Outcome::fromExitCode (exitCode);
}

} // namespace

std::function<CaptureSetup::Outcome()> CaptureSetup::changeTask (const juce::StringArray& endpointIds, Action action) const
{
    if (! places.needsElevation)
        return [setup = *this, endpointIds, action] { return setup.changeDirectly (endpointIds, action, currentUser()); };

    const auto program = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName();
    const juce::StringArray parameters { commandLineSwitch, setupCommands[static_cast<int> (action)], currentUser(), endpointIds.joinIntoString (" ") };
    return [program = wide (program), parameters = wide (parameters.joinIntoString (" ")), action]
    { return runHelper (program, parameters, action != Action::restartEndpoint); };
}

int CaptureSetup::runSetup (const juce::StringArray& arguments)
{
    const auto command = setupCommands.indexOf (arguments[1]);
    if (arguments.size() < 4 || command < 0)
        return Outcome { Outcome::Kind::failed, ERROR_INVALID_PARAMETER }.toExitCode();

    const wasapi::ComScope com (COINIT_MULTITHREADED);
    auto endpointIds = arguments;
    endpointIds.removeRange (0, 3);
    return CaptureSetup (Places::ofWindows()).changeDirectly (endpointIds, static_cast<Action> (command), arguments[2]).toExitCode();
}

/** One device that fails does not keep the others from being changed. The first failure is the one reported. */
CaptureSetup::Outcome CaptureSetup::changeDirectly (const juce::StringArray& endpointIds, Action action, const juce::String& user) const
{
    const auto isValid = [this] (const juce::String& id) { return deviceKey (id).isNotEmpty() && places.rootFor (id).isNotEmpty(); };
    if (places.hive == nullptr || endpointIds.isEmpty() || ((action == Action::replaceEqualizer || action == Action::restartEndpoint) && endpointIds.size() != 1)
        || ! std::all_of (endpointIds.begin(), endpointIds.end(), isValid) || ! isUser (user))
        return { Outcome::Kind::failed, ERROR_INVALID_PARAMETER };

    if (action == Action::joinOutput || action == Action::joinOutputWithEffects)
    {
        if (endpointIds.size() != 1) return { Outcome::Kind::failed, ERROR_INVALID_PARAMETER };
        return joinOutput (endpointIds[0], user, action);
    }
    if (action == Action::streamOn || action == Action::streamOff || action == Action::streamOnWithEffects
        || action == Action::streamCreate || action == Action::streamCreateWithEffects
        || action == Action::streamSingle || action == Action::streamComposite || action == Action::streamLegacy || action == Action::restoreLegacy)
    {
        if (endpointIds.size() != 1) return { Outcome::Kind::failed, ERROR_INVALID_PARAMETER };
        auto setup = *this;
        setup.streamDll = true;
        if (places.needsElevation) setup.dll = dllResource (L"STREAM_APO");
        setup.currentClass = classForHash (sha256 (setup.dll), apo::streamClass);
        const auto result = setup.changeStream (endpointIds[0], action);
        if (result.kind == Outcome::Kind::done && places.verifyEffect
            && (action == Action::streamCreate || action == Action::streamCreateWithEffects))
            return setup.selectStream (endpointIds[0]);
        return result;
    }
    if (action == Action::restartEndpoint)
        return restartEndpoint (endpointIds[0]);
    if (action == Action::restartAudio)
    {
        if (endpointIds.size() != 1 || ! places.restartAudio || ! state (endpointIds[0]).installed)
            return { Outcome::Kind::failed, ERROR_INVALID_PARAMETER };
        // A stale notification must not interrupt a working call.
        if (checkStream (endpointIds[0]) != graphFailure)
            return { Outcome::Kind::cancelled };
        if (const auto error = places.restartAudio())
            return { Outcome::Kind::failed, error };
        return {};
    }
    if (action == Action::move)
    {
        if (endpointIds.size() != 2 || endpointIds[0].equalsIgnoreCase (endpointIds[1])
            || places.rootFor (endpointIds[0]) != places.rootFor (endpointIds[1]))
            return { Outcome::Kind::failed, ERROR_INVALID_PARAMETER };
        return move (endpointIds[0], endpointIds[1], user);
    }

    Outcome result;
    auto isAnyChanged = false, isAnyWaiting = false;
    for (const auto& id : endpointIds)
    {
        if (action == Action::install && state (id).compositeOutput)
        {
            const auto outcome = joinOutput (id, user, action);
            if (result.kind == Outcome::Kind::done) result = outcome;
            continue;
        }
        const auto error = action == Action::uninstall ? remove (id) : 0;
        const auto outcome = action == Action::uninstall ? Outcome { error == 0 ? Outcome::Kind::done : Outcome::Kind::failed, error }
                                                         : install (id, user, action == Action::replaceEqualizer);
        if (outcome.kind == Outcome::Kind::done)
        {
            isAnyChanged = true;
            // An absent device is read when it appears.
            isAnyWaiting = (isActive (id) && places.restartDevice && ! places.restartDevice (id)) || isAnyWaiting;
        }
        else if (result.kind == Outcome::Kind::done)
            result = outcome;
    }

    if (isAnyChanged)
    {
        const auto cleanup = unregisterUnused();
        if (cleanup != 0 && (result.kind == Outcome::Kind::done || result.kind == Outcome::Kind::reconnect))
            result = { Outcome::Kind::failed, cleanup };
    }
    if (result.kind == Outcome::Kind::done && isAnyWaiting)
        result.kind = Outcome::Kind::reconnect;
    return result;
}

CaptureSetup::Outcome CaptureSetup::move (const juce::String& from, const juce::String& to, const juce::String& user) const
{
    const auto source = state (from);
    if (! source.installed || source.outdated || source.obstacle != Obstacle::none || ! isActive (to) || state (to).enabled)
        return { Outcome::Kind::failed, ERROR_RETRY };

    // Both endpoints use the current DLL. Commit only their assignments together; closing an uncommitted handle rolls back both.
    const auto raw = CreateTransaction (nullptr, nullptr, 0, 0, 0, 0, nullptr);
    if (raw == INVALID_HANDLE_VALUE)
        return { Outcome::Kind::failed, GetLastError() };
    const apo::Handle transaction (raw);
    const auto result = install (to, user, false, raw);
    if (result.kind != Outcome::Kind::done)
        return result;
    if (const auto error = remove (from, raw); error != 0)
        return { Outcome::Kind::failed, error };
    if (! CommitTransaction (raw))
        return { Outcome::Kind::failed, GetLastError() };

    // A restart failure only delays activation. The registry move has already succeeded.
    const auto restart = [&] (const auto& id) { return ! isActive (id) || ! places.restartDevice || places.restartDevice (id); };
    const auto oldReady = restart (from);
    const auto newReady = restart (to);
    if (! oldReady || ! newReady)
        return { Outcome::Kind::reconnect, (oldReady ? 0u : 1u) | (newReady ? 0u : 2u) };
    return {};
}

CaptureSetup::Outcome CaptureSetup::install (const juce::String& endpointId, const juce::String& user, bool replaceEqualizer, HANDLE transaction) const
{
    const auto before = state (endpointId);
    if (before.compositeOutput || (replaceEqualizer ? before.replaceableEqualizer == juce::File() : before.obstacle != Obstacle::none))
        return { Outcome::Kind::blocked, static_cast<juce::uint32> (before.obstacle) };
    if (! transaction)
    {
        if (const auto error = registerDll(); error != 0)
            return { Outcome::Kind::failed, error };
        if (const auto error = disableProtectedAudio(); error != 0)
        {
            unregisterUnused();
            return { Outcome::Kind::failed, error };
        }
    }

    const auto path = wide (places.rootFor (endpointId) + "\\" + deviceKey (endpointId) + "\\FxProperties");
    Key effects (transaction), own (transaction);
    auto status = effects.open (places.hive, path, KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (transaction && (before.enabled || (status == ERROR_SUCCESS && effects.has (effectAt (endpoint)))))
        return { Outcome::Kind::failed, ERROR_ALREADY_EXISTS };
    const auto isMissing = status == ERROR_FILE_NOT_FOUND && ! replaceEqualizer;
    if (isMissing || status == ERROR_SUCCESS)
        status = own.create (places.hive, wide (places.own + "\\" + endpointId));
    if (status == ERROR_SUCCESS)
        status = own.set (apo::registry::user, wide (user));
    if (status == ERROR_SUCCESS && isMissing)
        status = own.set (apo::registry::created, DWORD { 1 });
    if (status == ERROR_SUCCESS && isMissing)
        status = createProtected (places, effects, path);
    if (status == ERROR_SUCCESS && replaceEqualizer)
    {
        // Recheck after UAC and save both original IDs before detaching either one.
        const auto pair = replaceablePair (effects);
        status = pair.isEmpty() ? ERROR_RETRY : own.setList (savedEqualizer, pair);
        for (const int slot : { legacyStream, legacyPost })
            if (status == ERROR_SUCCESS)
                status = effects.classId (slot) == pair[slot - 1] ? effects.removeValue (effectAt (slot)) : ERROR_RETRY;
    }
    if (status == ERROR_SUCCESS && isOurClass (effects.text (effectAt (endpoint))) && ! effects.text (effectAt (endpoint)).equalsIgnoreCase (currentClass))
        status = effects.removeValue (effectAt (endpoint)); // an earlier build

    // Name and effect. The effect itself comes last: it is what Windows acts upon.
    std::vector<std::pair<int, std::wstring>> wanted;
    const auto legacy = effects.text (effectAt (legacyStream));
    if (legacy.isNotEmpty() && ! effects.has (effectAt (stream)) && ! effects.has (effectAt (mode)))
        wanted.emplace_back (stream, wide (legacy)); // Windows ignores the old place as soon as a new one is used
    wanted.emplace_back (endpoint, wide (currentClass));

    const auto add = [&] (const std::wstring& name, const std::wstring& text, bool isList)
    {
        if (status != ERROR_SUCCESS || effects.has (name))
            return;
        auto added = own.texts (apo::registry::added);
        for (int i = added.size(); --i >= 0;)
            if (added[i].startsWith (juce::String (name.c_str()) + "="))
                added.remove (i);
        added.add (juce::String (name.c_str()) + "=" + text.c_str());
        status = own.setList (apo::registry::added, added); // noted before it is done
        if (status == ERROR_SUCCESS)
            status = isList ? effects.setList (name, { juce::String (text.c_str()) }) : effects.set (name, text);
    };

    for (const auto& [slot, value] : wanted)
    {
        add (modesAt (slot), defaultMode, true);
        add (effectAt (slot), value, false);
    }

    if (status == ERROR_SUCCESS && (replaceEqualizer || transaction) && ! effects.text (effectAt (endpoint)).equalsIgnoreCase (currentClass))
        status = ERROR_RETRY;
    if (status == ERROR_SUCCESS)
        return {};

    if (! transaction)
    {
        remove (endpointId);
        unregisterUnused();
    }
    return { Outcome::Kind::failed, failed (status) };
}

juce::uint32 CaptureSetup::remove (const juce::String& endpointId, HANDLE transaction) const
{
    const bool moving = transaction != nullptr;
    apo::Handle removal;
    if (! moving && endpointId.startsWith (renderEndpoint) && state (endpointId).compositeOutput)
    {
        const auto raw = CreateTransaction (nullptr, nullptr, 0, 0, 0, 0, nullptr);
        if (raw == INVALID_HANDLE_VALUE) return GetLastError();
        removal.reset (raw);
        transaction = raw;
    }
    const auto ownPath = wide (places.own + "\\" + endpointId);
    Key own (transaction), effects (transaction);
    const auto noted = own.open (places.hive, ownPath, KEY_QUERY_VALUE);
    if (noted != ERROR_SUCCESS && noted != ERROR_FILE_NOT_FOUND)
        return failed (noted);

    const auto path = wide (places.rootFor (endpointId) + "\\" + deviceKey (endpointId) + "\\FxProperties");
    auto opened = effects.open (places.hive, path, KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (opened == ERROR_ACCESS_DENIED && transaction && endpointId.startsWith (renderEndpoint)
        && ! effects.open (places.hive, path, KEY_QUERY_VALUE))
        opened = createProtected (places, effects, path);
    if (opened != ERROR_SUCCESS && opened != ERROR_FILE_NOT_FOUND && opened != ERROR_PATH_NOT_FOUND)
        return failed (opened);
    const auto slot = effectAt (lastComposite);
    auto list = effects.guidList (slot);
    if (moving && (noted != ERROR_SUCCESS || opened != ERROR_SUCCESS
                   || (! effects.text (effectAt (endpoint)).equalsIgnoreCase (currentClass) && ! list.contains (currentClass, true))))
        return ERROR_RETRY;
    if (opened == ERROR_SUCCESS)
    {
        if (endpointId.startsWith (renderEndpoint) && (own.has (savedOutput) || std::ranges::any_of (list, isOurClass)))
        {
            if (! transaction || (list.isEmpty() && ! effects.missing (slot))) return ERROR_RETRY;
            // A driver update may have changed the list. Only subtract our own entries.
            const auto count = list.size();
            for (int i = count; --i >= 0;)
                if (isOurClass (list[i])) list.remove (i);
            if (count != list.size())
                if (const auto error = list.isEmpty() ? effects.removeValue (slot) : effects.setList (slot, list))
                    return failed (error);
            Key notes (transaction);
            const auto note = effectsNote (endpointId);
            if (! notes.open (places.hive, wide (places.own), KEY_QUERY_VALUE | KEY_SET_VALUE)
                && notes.number (note) == DWORD { 1 } && ! isStreamId (effects.classId (stream))
                && ! isStreamId (effects.classId (legacyStream)) && ! std::ranges::any_of (effects.streamList(), isStreamId))
            {
                if (effects.number (effectsOffValue) == DWORD { 0 } && effects.set (effectsOffValue, DWORD { 1 })) return ERROR_WRITE_FAULT;
                if (notes.removeValue (note)) return ERROR_WRITE_FAULT;
            }
        }
        for (const auto& entry : own.texts (apo::registry::added))
        {
            const auto name = wide (entry.upToFirstOccurrenceOf ("=", false, false));
            if (effects.texts (name) == juce::StringArray (entry.fromFirstOccurrenceOf ("=", false, false)))
                if (const auto status = effects.removeValue (name); status != ERROR_SUCCESS)
                    return failed (status); // the note stays, so this can be repeated
        }
        // Without a note there is still no doubt whose effect this is.
        if (isOurClass (effects.text (effectAt (endpoint))))
            if (const auto status = effects.removeValue (effectAt (endpoint)); status != ERROR_SUCCESS)
                return failed (status);

        // Equalizer APO may have been uninstalled while this device was using VST Connector.
        if (const auto pair = own.texts (savedEqualizer); isEqualizerPair (pair) && equalizerDll() != juce::File())
            if (const auto status = restoreEqualizer (effects, pair); status != ERROR_SUCCESS)
                return failed (status);

        // Without effect of its own, an empty key may stay if Windows does not allow to remove it.
        if (own.number (apo::registry::created) && createProtected (places, effects, path) == ERROR_SUCCESS)
            effects.removeIfEmpty();
    }

    if (transaction)
    {
        if (noted == ERROR_SUCCESS)
            if (const auto error = RegDeleteKeyTransactedW (places.hive, ownPath.c_str(), 0, 0, transaction, nullptr)) return failed (error);
        if (removal && ! CommitTransaction (transaction)) return GetLastError();
        return 0;
    }
    return noted == ERROR_SUCCESS ? failed (RegDeleteKeyW (places.hive, ownPath.c_str())) : 0;
}

juce::File CaptureSetup::equalizerDll() const
{
    const auto file = dllOf (equalizerPostMix);
    if (file.getFileName().equalsIgnoreCase ("EqualizerAPO.dll") && file == dllOf (equalizerPreMix)
        && ! file.getFullPathName().startsWith ("\\\\") && file.existsAsFile())
        return file;
    return {};
}

juce::File CaptureSetup::dllOf (const juce::String& classId) const
{
    Key key;
    if (key.open (places.hive, wide (places.classes + "\\CLSID\\" + classId + "\\InprocServer32"), KEY_QUERY_VALUE) != ERROR_SUCCESS)
        return {};
    const auto path = key.text ({});
    return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

juce::String CaptureSetup::installedBuild() const
{
    const auto file = dllOf (currentClass);
    if (! isCurrent (file)) return {};
    const auto version = file.getVersion();
    return version.isNotEmpty() ? version : sha256 (dll).substring (0, 12);
}

bool CaptureSetup::isCurrent (const juce::File& file) const
{
    juce::MemoryBlock found;
    return file.getParentDirectory() == places.folder && file.getSize() == static_cast<juce::int64> (dll.getSize())
        && file.loadFileAsData (found) && found == dll;
}

/** A DLL in use cannot be replaced, so every copy gets a name of its own. */
juce::uint32 CaptureSetup::registerDll() const
{
    if (isCurrent (dllOf (currentClass)))
        return 0;
    if (dll.isEmpty())
        return ERROR_RESOURCE_DATA_NOT_FOUND;

    const auto file = places.folder.getChildFile (juce::String (streamDll ? "StreamApo-" : "CaptureApo-") + juce::Uuid().toString().substring (0, 8) + ".dll");
    if (! places.folder.createDirectory() || ! file.replaceWithData (dll.getData(), dll.getSize()) || ! isCurrent (file))
    {
        file.deleteFile();
        return ERROR_WRITE_FAULT;
    }

    Key server, effect;
    auto status = server.create (places.hive, wide (places.classes + "\\CLSID\\" + currentClass + "\\InprocServer32"));
    const auto keep = [&] (LSTATUS next) { status = status == ERROR_SUCCESS ? next : status; };
    keep (server.set (L"ThreadingModel", std::wstring (L"Both")));
    keep (effect.create (places.hive, wide (places.classes + effectList + currentClass)));
    for (const auto& [name, value] : std::initializer_list<std::pair<const wchar_t*, std::wstring>> {
             { L"FriendlyName", streamDll ? L"VST Connector SFX" : L"VST Connector Capture" }, { L"Copyright", L"VST Connector" },
             { L"APOInterface0", L"{FD7F2B29-24D0-4B5C-B177-592C39F9CA10}" } }) // IAudioProcessingObject
        keep (effect.set (name, value));
    for (const auto& [name, value] : std::initializer_list<std::pair<const wchar_t*, DWORD>> {
             { L"MajorVersion", 1 }, { L"MinorVersion", 0 }, { L"Flags", APO_FLAG_DEFAULT | APO_FLAG_INPLACE },
             { L"MinInputConnections", 1 }, { L"MaxInputConnections", 1 }, { L"MinOutputConnections", 1 },
             { L"MaxOutputConnections", 1 }, { L"MaxInstances", ~DWORD { 0 } }, { L"NumAPOInterfaces", 1 } })
        keep (effect.set (name, value));
    keep (server.set ({}, wide (file.getFullPathName())));

    if (status != ERROR_SUCCESS)
        file.deleteFile();
    return failed (status);
}

/** Equalizer APO does the same during setup: Windows only loads unsigned effects while this value is 1. */
juce::uint32 CaptureSetup::disableProtectedAudio (std::function<juce::uint32()>* undo) const
{
    Key audio;
    auto status = audio.open (places.hive, wide (places.audio), KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (status != ERROR_SUCCESS)
        return failed (status);
    const auto current = audio.number (protectedAudioValue);
    if (current.has_value() && *current == 1)
        return 0;

    Key own;
    status = own.create (places.hive, wide (places.own));
    if (status != ERROR_SUCCESS)
        return failed (status);
    const auto noted = own.has (savedProtectedAudio) || own.has (savedProtectedAudioMissing);
    if (! noted)
    {
        status = current.has_value() ? own.set (savedProtectedAudio, *current)
                                     : own.set (savedProtectedAudioMissing, DWORD { 1 });
        if (status != ERROR_SUCCESS)
            return failed (status);
    }

    status = audio.set (protectedAudioValue, DWORD { 1 });
    if (status != ERROR_SUCCESS)
    {
        if (! noted)
        {
            own.removeValue (savedProtectedAudio);
            own.removeValue (savedProtectedAudioMissing);
        }
        return failed (status);
    }
    // Failure must restore the pre-attempt value even if another installed effect still owns the original note.
    if (undo)
        *undo = [this, current, noted]() -> juce::uint32
        {
            Key settings, notes;
            const auto opened = settings.open (places.hive, wide (places.audio), KEY_QUERY_VALUE | KEY_SET_VALUE);
            if (opened && opened != ERROR_FILE_NOT_FOUND && opened != ERROR_PATH_NOT_FOUND) return failed (opened);
            if (! opened && settings.number (protectedAudioValue) == DWORD { 1 })
                if (const auto error = current ? settings.set (protectedAudioValue, *current) : settings.removeValue (protectedAudioValue))
                    return failed (error);
            if (! noted && ! notes.open (places.hive, wide (places.own), KEY_QUERY_VALUE | KEY_SET_VALUE))
                return failed (notes.removeValue (current ? savedProtectedAudio : savedProtectedAudioMissing));
            return 0;
        };
    return 0;
}

/** Gives the previous setting back when the last effect goes, unless another program has changed it meanwhile. */
juce::uint32 CaptureSetup::restoreProtectedAudio() const
{
    Key own;
    const auto opened = own.open (places.hive, wide (places.own), KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
        return 0;
    if (opened != ERROR_SUCCESS)
        return failed (opened);
    const auto hadValue = own.has (savedProtectedAudio);
    const auto wasMissing = own.number (savedProtectedAudioMissing).value_or (0) != 0;
    if (! hadValue && ! wasMissing)
        return 0;

    Key audio;
    const auto status = audio.open (places.hive, wide (places.audio), KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
        return 0;
    if (status != ERROR_SUCCESS)
        return failed (status);
    const auto current = audio.number (protectedAudioValue);
    if (! current.has_value() || *current != 1)
        return 0;
    if (wasMissing)
        return failed (audio.removeValue (protectedAudioValue));
    return failed (audio.set (protectedAudioValue, own.number (savedProtectedAudio).value_or (0)));
}

bool CaptureSetup::classesInUse (juce::StringArray& result) const
{
    Key devices, effects;
    for (const auto& root : { places.devices, places.outputs })
    {
        if (root.isEmpty())
            continue;
        if (devices.open (places.hive, wide (root), KEY_ENUMERATE_SUB_KEYS) != ERROR_SUCCESS)
            return false;
        bool complete = false;
        const auto keys = devices.subKeys (&complete);
        if (! complete)
            return false;
        for (const auto& device : keys)
        {
            const auto opened = effects.open (places.hive, wide (root + "\\" + device + "\\FxProperties"), KEY_QUERY_VALUE);
            if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND)
                continue;
            if (opened != ERROR_SUCCESS)
                return false;
            result.addArray (effects.texts (effectAt (endpoint), &complete));
            if (! complete) return false;
            result.addArray (effects.texts (effectAt (stream), &complete));
            if (! complete) return false;
            result.addArray (effects.texts (effectAt (legacyStream), &complete));
            if (! complete) return false;
            result.addArray (effects.texts (effectAt (firstComposite), &complete));
            if (! complete) return false;
            result.addArray (effects.texts (effectAt (lastComposite), &complete));
            if (! complete)
                return false;
        }
    }
    return true;
}

/** Another microphone may still use the same build, or an older one. */
juce::uint32 CaptureSetup::unregisterUnused() const
{
    juce::StringArray used;
    if (! classesInUse (used))
        return 0;
    Key all;
    juce::StringArray known;
    if (all.open (places.hive, wide (places.classes + effectList), KEY_ENUMERATE_SUB_KEYS) == ERROR_SUCCESS)
        known = all.subKeys();

    const auto ours = [this] (const auto& id) { return streamDll ? isStreamId (id) : isOurClass (id); };
    const auto uninstalling = std::none_of (used.begin(), used.end(), ours);
    for (const auto& classId : known)
        if (ours (classId) && ! used.contains (classId, true))
        {
            // audiodg can still need the old COM class after the last endpoint switched to a new one.
            if (! discard (dllOf (classId), uninstalling))
                continue;
            RegDeleteTreeW (places.hive, wide (places.classes + "\\CLSID\\" + classId).c_str());
            RegDeleteTreeW (places.hive, wide (places.classes + effectList + classId).c_str());
        }

    if (uninstalling && std::ranges::none_of (used, isStreamId) && std::ranges::none_of (used, isOurClass))
    {
        const auto restored = restoreProtectedAudio();
        if (restored == 0)
            RegDeleteKeyW (places.hive, wide (places.own).c_str());
        const auto folder = places.folder.getFullPathName();
        if (! RemoveDirectoryW (folder.toWideCharPointer()) && places.needsElevation && places.folder.isDirectory()) // each only if it is empty
            MoveFileExW (folder.toWideCharPointer(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        return restored;
    }
    return 0;
}

/** Windows Audio may keep the DLL loaded for a while. */
bool CaptureSetup::discard (const juce::File& oldDll, bool uninstalling) const
{
    if (oldDll.getParentDirectory() != places.folder || ! oldDll.getFileName().startsWith (streamDll ? "StreamApo-" : "CaptureApo-"))
        return true;
    if (! uninstalling)
        return oldDll.deleteFile(); // If locked, keep both registrations and retry on the next setup.
    for (int attempt = 0; attempt < 10 && oldDll.existsAsFile(); ++attempt)
        if (! oldDll.deleteFile())
            Sleep (200);
    if (places.needsElevation && oldDll.existsAsFile())
        MoveFileExW (oldDll.getFullPathName().toWideCharPointer(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    return true;
}
