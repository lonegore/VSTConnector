#pragma once

// Private helpers of the WASAPI layer.

#include "app/Strings.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace wasapi
{

using Microsoft::WRL::ComPtr;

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
HRESULT activateClient (const juce::String& endpointId, ComPtr<IAudioClient3>& client);

/** Shared mode always mixes in float32; anything else is reported as unsupported. */
juce::Result getMixFormat (IAudioClient3& client, MixFormat& format);

} // namespace wasapi
