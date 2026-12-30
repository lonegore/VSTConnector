#pragma once

// Private helpers of the WASAPI layer.

#include "app/Strings.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace wasapi
{

using Microsoft::WRL::ComPtr;

// The SDK omits IPolicyConfig. Preserve the Windows 10/11 vtable up to the two calls we use.
struct __declspec(uuid("F8679F50-850A-41CF-9C72-430F290290C8")) PolicyConfig : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue() = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue (PCWSTR, BOOL, const PROPERTYKEY&, const PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint (LPCWSTR id, ERole role) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility (LPCWSTR id, BOOL enabled) = 0;
};

inline ComPtr<PolicyConfig> audioPolicy()
{
    constexpr CLSID client { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };
    ComPtr<PolicyConfig> policy;
    CoCreateInstance (client, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&policy));
    return policy;
}

struct CoTaskMemDeleter
{
    void operator() (void* memory) const noexcept { CoTaskMemFree (memory); }
};

using MixFormat = std::unique_ptr<WAVEFORMATEX, CoTaskMemDeleter>;

/** Balances CoInitializeEx on a thread that may already be initialised differently. */
class ComScope
{
public:
    explicit ComScope (DWORD model) : result (CoInitializeEx (nullptr, model)) {}
    ~ComScope()
    {
        if (SUCCEEDED (result))
            CoUninitialize();
    }

    ComScope (const ComScope&) = delete;
    ComScope& operator= (const ComScope&) = delete;

private:
    HRESULT result;
};

/** Combines the operation, a text with one argument, with a readable reason. */
juce::Result failure (Text operation, HRESULT code);

HRESULT createEnumerator (ComPtr<IMMDeviceEnumerator>& enumerator);
juce::String readId (IMMDevice& device);
inline constexpr PROPERTYKEY sarIdentityKey { { 0xf4b15b6f, 0x8c3f, 0x48b6, { 0xa1, 0x15, 0x42, 0xfd, 0xe1, 0x9e, 0xf0, 0x5b } }, 0 };
// An empty string is a device without the property. A failed read leaves the identity unknown.
std::optional<juce::String> sarId (IPropertyStore& properties);
HRESULT activateClient (const juce::String& endpointId, ComPtr<IAudioClient3>& client);

/** Shared mode always mixes in float32; anything else is reported as unsupported. */
juce::Result getMixFormat (IAudioClient3& client, MixFormat& format);

} // namespace wasapi
