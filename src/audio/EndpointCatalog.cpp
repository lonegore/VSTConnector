#include "audio/EndpointCatalog.h"

#include "audio/Wasapi.h"

#include <atomic>
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

namespace wasapi
{

juce::Result failure (Text operation, HRESULT code)
{
    const auto reason = [code]
    {
        switch (code)
        {
            case AUDCLNT_E_DEVICE_INVALIDATED:         return tr (Text::reasonInvalidated);
            case AUDCLNT_E_DEVICE_IN_USE:              return tr (Text::reasonInUse);
            case AUDCLNT_E_UNSUPPORTED_FORMAT:         return tr (Text::reasonFormat);
            case AUDCLNT_E_INVALID_DEVICE_PERIOD:      return tr (Text::reasonPeriod);
            case AUDCLNT_E_ENGINE_PERIODICITY_LOCKED:  return tr (Text::reasonLocked);
            case AUDCLNT_E_SERVICE_NOT_RUNNING:        return tr (Text::reasonService);
            case AUDCLNT_E_ENDPOINT_CREATE_FAILED:     return tr (Text::reasonCreate);
            case E_ACCESSDENIED:                       return tr (Text::reasonDenied);
            case E_INVALIDARG: // what Windows returns for an unknown device id
            case HRESULT_FROM_WIN32 (ERROR_NOT_FOUND): return tr (Text::reasonNotFound);
            default: return tr (Text::reasonOther, { "0x" + juce::String::toHexString (static_cast<int> (code)) });
        }
    }();

    return juce::Result::fail (tr (operation, { reason }));
}

HRESULT createEnumerator (ComPtr<IMMDeviceEnumerator>& enumerator)
{
    return CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&enumerator));
}

HRESULT activateClient (const juce::String& endpointId, ComPtr<IAudioClient3>& client)
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;

    if (const auto code = createEnumerator (enumerator); FAILED (code))
        return code;

    if (const auto code = enumerator->GetDevice (endpointId.toWideCharPointer(), &device); FAILED (code))
        return code;

    return device->Activate (__uuidof (IAudioClient3), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**> (client.GetAddressOf()));
}

juce::Result getMixFormat (IAudioClient3& client, MixFormat& format)
{
    WAVEFORMATEX* raw = nullptr;

    if (const auto code = client.GetMixFormat (&raw); FAILED (code))
        return failure (Text::audioOpen, code);

    format.reset (raw);
    const auto isFloat = raw->wBitsPerSample == 32
                      && (raw->wFormatTag == WAVE_FORMAT_IEEE_FLOAT
                          || (raw->wFormatTag == WAVE_FORMAT_EXTENSIBLE
                              && reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (raw)->SubFormat
                                     == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));

    return isFloat ? juce::Result::ok()
                   : failure (Text::audioOpen, AUDCLNT_E_UNSUPPORTED_FORMAT);
}

juce::String readId (IMMDevice& device)
{
    LPWSTR raw = nullptr;
    if (FAILED (device.GetId (&raw)))
        return {};
    const std::unique_ptr<wchar_t, CoTaskMemDeleter> id (raw);
    return juce::String (id.get());
}

std::optional<juce::String> sarId (IPropertyStore& properties)
{
    PROPVARIANT value {};
    std::optional<juce::String> id;
    if (SUCCEEDED (properties.GetValue (sarIdentityKey, &value)))
    {
        if (value.vt == VT_EMPTY)
            id.emplace();
        else if (value.vt == VT_LPWSTR && value.pwszVal)
            id.emplace (value.pwszVal);
    }
    PropVariantClear (&value);
    return id;
}

} // namespace wasapi

namespace
{
// PKEY_AudioEngine_DeviceFormat from mmdeviceapi.h, without defining every COM GUID here.
constexpr PROPERTYKEY deviceFormatKey { { 0xf19f064d, 0x082c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } }, 0 };

using wasapi::ComPtr;
using wasapi::readId;

juce::String readName (IMMDevice& device, juce::String& sarId, unsigned& speakerMask)
{
    ComPtr<IPropertyStore> properties;
    PROPVARIANT value;
    PropVariantInit (&value);
    juce::String name;

    if (SUCCEEDED (device.OpenPropertyStore (STGM_READ, &properties)))
    {
        sarId = wasapi::sarId (*properties.Get()).value_or (juce::String());
        if (sarId.isNotEmpty())
        {
            if (SUCCEEDED (properties->GetValue (deviceFormatKey, &value))
                && value.vt == VT_BLOB && value.blob.cbSize >= sizeof (WAVEFORMATEXTENSIBLE) && value.blob.pBlobData)
            {
                WAVEFORMATEXTENSIBLE fmt {};
                std::memcpy (&fmt, value.blob.pBlobData, sizeof (fmt));
                if (fmt.Format.wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt.Format.cbSize >= 22)
                    speakerMask = fmt.dwChannelMask;
            }
            PropVariantClear (&value);
        }
        if (SUCCEEDED (properties->GetValue (PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
            name = value.pwszVal;
    }

    PropVariantClear (&value);
    return name;
}

void appendEndpoints (IMMDeviceEnumerator& enumerator, EndpointDirection direction, std::vector<Endpoint>& result)
{
    const auto flow = direction == EndpointDirection::capture ? eCapture : eRender;
    ComPtr<IMMDevice> defaultDevice;
    juce::String defaultId;

    if (SUCCEEDED (enumerator.GetDefaultAudioEndpoint (flow, eConsole, &defaultDevice)))
        defaultId = readId (*defaultDevice.Get());

    ComPtr<IMMDeviceCollection> devices;
    UINT count = 0;

    if (FAILED (enumerator.EnumAudioEndpoints (flow, DEVICE_STATE_ACTIVE, &devices)) || FAILED (devices->GetCount (&count)))
        return;

    for (UINT i = 0; i < count; ++i)
    {
        ComPtr<IMMDevice> device;

        if (FAILED (devices->Item (i, &device)))
            continue;

        const auto id = readId (*device.Get());

        if (id.isNotEmpty())
        {
            juce::String sarId;
            unsigned mask = 0;
            result.push_back ({ id, readName (*device.Get(), sarId, mask), direction, id == defaultId, sarId, mask });
        }
    }
}

} // namespace

bool EndpointFormat::supportsPeriod (int frames) const noexcept
{
    return frames >= minPeriodFrames && frames <= maxPeriodFrames
        && (fundamentalPeriodFrames == 0 || frames % fundamentalPeriodFrames == 0);
}

// Windows calls the notification methods on its own threads; the AsyncUpdater moves them here.
class EndpointCatalog::Watcher final : public Source, private juce::AsyncUpdater
{
public:
    explicit Watcher (EndpointCatalog& owner) : catalog (owner)
    {
        if (SUCCEEDED (wasapi::createEnumerator (enumerator)))
        {
            client = Microsoft::WRL::Make<Client> (*this);
            enumerator->RegisterEndpointNotificationCallback (client.Get());
        }
    }

    ~Watcher() override
    {
        // Unregistering waits for callbacks in progress, so none can arrive afterwards.
        if (client != nullptr)
            enumerator->UnregisterEndpointNotificationCallback (client.Get());

        cancelPendingUpdate();
    }

    std::vector<Endpoint> list() const override
    {
        std::vector<Endpoint> found;
        if (enumerator != nullptr)
        {
            appendEndpoints (*enumerator.Get(), EndpointDirection::capture, found);
            appendEndpoints (*enumerator.Get(), EndpointDirection::render, found);
        }
        return found;
    }

    juce::Result format (const juce::String& id, EndpointFormat& result) const override { return queryFormat (id, result); }

private:
    class Client final : public Microsoft::WRL::RuntimeClass<
                             Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMMNotificationClient>
    {
    public:
        explicit Client (Watcher& owner) : watcher (owner) {}

        STDMETHODIMP OnDeviceStateChanged (LPCWSTR, DWORD) override { return notify(); }
        STDMETHODIMP OnDeviceAdded (LPCWSTR) override { return notify(); }
        STDMETHODIMP OnDeviceRemoved (LPCWSTR) override { return notify(); }
        STDMETHODIMP OnDefaultDeviceChanged (EDataFlow, ERole, LPCWSTR) override { return notify(); }
        STDMETHODIMP OnPropertyValueChanged (LPCWSTR, const PROPERTYKEY key) override
        {
            return IsEqualPropertyKey (key, PKEY_Device_FriendlyName) || IsEqualPropertyKey (key, deviceFormatKey)
                || IsEqualPropertyKey (key, wasapi::sarIdentityKey)
                     ? notify() : S_OK;
        }

    private:
        HRESULT notify()
        {
            watcher.triggerAsyncUpdate();
            return S_OK;
        }

        Watcher& watcher;
    };

    void handleAsyncUpdate() override
    {
        const auto before = catalog.known;
        catalog.refresh();

        if (catalog.known != before && catalog.onChange != nullptr)
            catalog.onChange();
    }

    EndpointCatalog& catalog;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<Client> client;
};

EndpointCatalog::EndpointCatalog (Source* devices)
    : watcher (devices == nullptr ? std::make_unique<Watcher> (*this) : nullptr), source (devices ? *devices : *watcher)
{
    refresh();
}

EndpointCatalog::~EndpointCatalog() = default;

void EndpointCatalog::refresh()
{
    known = source.list();
}

const Endpoint* EndpointCatalog::find (const juce::String& id, EndpointDirection direction) const noexcept
{
    for (const auto& endpoint : known)
        if (endpoint.id == id && endpoint.direction == direction)
            return &endpoint;

    return nullptr;
}

juce::String EndpointCatalog::savedOutputIdentity (const juce::String& id, bool capture)
{
    const auto guid = id.fromLastOccurrenceOf (".", false, false);
    if (id != (capture ? "{0.0.1.00000000}." : "{0.0.0.00000000}.") + guid || guid.length() != 38 || ! guid.containsOnly ("{}-0123456789abcdefABCDEF"))
        return {};
    return juce::WindowsRegistry::getValue (juce::String ("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\")
                                          + (capture ? "Capture\\" : "Render\\")
                                          + guid + "\\Properties\\{f4b15b6f-8c3f-48b6-a115-42fde19ef05b},0");
}

const Endpoint* EndpointCatalog::replacementOutput (const juce::String& saved, const juce::String& identity) const
{
    if (! identity.startsWithIgnoreCase ("VstcOut") || identity.length() != 39 || find (saved, EndpointDirection::render))
        return nullptr;
    const Endpoint* match = nullptr;
    for (const auto& device : known)
        if (device.direction == EndpointDirection::render && device.sarId.equalsIgnoreCase (identity))
        {
            if (match)
                return nullptr;
            match = &device;
        }
    return match;
}

bool EndpointCatalog::wouldFeedBack (const juce::String& input, const juce::String& output, std::initializer_list<Connection> running) const
{
    // Follow only known VST Connector pairs, never infer a connection from a Windows display name.
    const auto returnsTo = [&] (const juce::String& capture, const Endpoint& render)
    {
        const auto* in = find (capture, EndpointDirection::capture);
        return in && in->sarId.startsWithIgnoreCase ("VstcIn") && in->sarId.length() == 38
               && render.sarId.equalsIgnoreCase ("VstcOut" + in->sarId.substring (6));
    };
    juce::StringArray outputs { output };
    for (int i = 0; i < outputs.size(); ++i)
        if (const auto* render = find (outputs[i], EndpointDirection::render); render && render->sarId.isNotEmpty())
        {
            if (returnsTo (input, *render))
                return true;
            for (const auto& [capture, target] : running)
                if (target.isNotEmpty() && returnsTo (capture, *render))
                    outputs.addIfNotAlreadyThere (target);
        }
    return false;
}

juce::Result EndpointCatalog::queryFormat (const juce::String& id, EndpointFormat& format)
{
    ComPtr<IAudioClient3> client;

    if (const auto code = wasapi::activateClient (id, client); FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    wasapi::MixFormat mix;

    if (const auto result = wasapi::getMixFormat (*client.Get(), mix); result.failed())
        return result;

    UINT32 defaultPeriod = 0, fundamental = 0, minimum = 0, maximum = 0;

    if (const auto code = client->GetSharedModeEnginePeriod (mix.get(), &defaultPeriod, &fundamental, &minimum, &maximum);
        FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    format = { static_cast<double> (mix->nSamplesPerSec), mix->nChannels,          static_cast<int> (defaultPeriod),
               static_cast<int> (fundamental),            static_cast<int> (minimum), static_cast<int> (maximum) };
    return juce::Result::ok();
}
