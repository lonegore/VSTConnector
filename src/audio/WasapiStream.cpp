#include "audio/WasapiStream.h"

#include "audio/Wasapi.h"

#include <avrt.h>
#include <audioclientactivationparams.h>
#include <juce_audio_basics/juce_audio_basics.h>

namespace
{

constexpr auto idleTimeoutMs = 200;
constexpr auto maxIdleTimeouts = 15; // three seconds without a signal means the device is gone
constexpr auto shortestSafeQueueSeconds = 0.005;

class EventHandle
{
public:
    explicit EventHandle (bool manualReset) : handle (CreateEventW (nullptr, manualReset, FALSE, nullptr)) {}
    ~EventHandle()
    {
        if (handle != nullptr)
            CloseHandle (handle);
    }

    EventHandle (const EventHandle&) = delete;
    EventHandle& operator= (const EventHandle&) = delete;

    HANDLE get() const noexcept { return handle; }

private:
    HANDLE handle;
};

} // namespace

struct WasapiStream::Device
{
    wasapi::ComPtr<IAudioClient> audioClient;
    wasapi::ComPtr<IAudioCaptureClient> captureClient;
    wasapi::ComPtr<IAudioRenderClient> renderClient;
    EventHandle bufferReady { false };
    EventHandle stopRequested { true };
    bool process = false;
};

WasapiStream::WasapiStream (EndpointDirection streamDirection, Client& streamClient)
    : direction (streamDirection)
    , client (streamClient)
{
}

WasapiStream::~WasapiStream()
{
    close();
}

std::unique_ptr<WasapiStream::Client> WasapiStream::openMeter (const juce::String& endpointId)
{
    // The APO already reports the processed peak. Discard the shared capture packets here.
    struct Meter final : Client
    {
        WasapiStream input { EndpointDirection::capture, *this };
    };
    EndpointFormat format;
    auto meter = std::make_unique<Meter>();
    if (EndpointCatalog::queryFormat (endpointId, format).failed()
        || meter->input.open (endpointId, format.defaultPeriodFrames).failed()
        || meter->input.start().failed())
        return {};
    return meter;
}

double WasapiStream::nowSeconds() noexcept
{
    return juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks());
}

juce::Result WasapiStream::open (const juce::String& endpointId, int periodFrames, Mode mode)
{
    close();
    const bool loopback = mode == Mode::loopback;
    auto candidate = std::make_unique<Device>();
    wasapi::ComPtr<IAudioClient3> audio;

    if (const auto code = wasapi::activateClient (endpointId, audio); FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    if (mode == Mode::communications)
    {
        AudioClientProperties options { sizeof (AudioClientProperties), FALSE, AudioCategory_Communications, AUDCLNT_STREAMOPTIONS_NONE };
        if (const auto code = audio->SetClientProperties (&options); FAILED (code))
            return wasapi::failure (Text::audioOpen, code);
    }

    wasapi::MixFormat mix;

    if (const auto result = wasapi::getMixFormat (*audio.Get(), mix); result.failed())
        return result;

    if (const auto code = loopback ? audio->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, mix.get(), nullptr)
                               : audio->InitializeSharedAudioStream (AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                    static_cast<UINT32> (periodFrames), mix.get(), nullptr);
        FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    UINT32 bufferFrames = 0;
    REFERENCE_TIME latency = 0;

    if (const auto code = audio->GetBufferSize (&bufferFrames); FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    if (const auto code = audio->SetEventHandle (candidate->bufferReady.get()); FAILED (code))
        return wasapi::failure (Text::audioOpen, code);

    audio->GetStreamLatency (&latency);
    const auto serviceCode = direction == EndpointDirection::capture
                               ? audio->GetService (IID_PPV_ARGS (&candidate->captureClient))
                               : audio->GetService (IID_PPV_ARGS (&candidate->renderClient));

    if (FAILED (serviceCode))
        return wasapi::failure (Text::audioOpen, serviceCode);

    // Read back the period: another program may already have fixed it.
    WAVEFORMATEX* currentRaw = nullptr;
    UINT32 currentPeriod = static_cast<UINT32> (periodFrames);
    audio->GetCurrentSharedModeEnginePeriod (&currentRaw, &currentPeriod);
    const wasapi::MixFormat current (currentRaw);

    streamFormat = {};
    streamFormat.sampleRateHz = mix->nSamplesPerSec;
    streamFormat.channels = mix->nChannels;
    streamFormat.periodFrames = static_cast<int> (currentPeriod);
    streamFormat.bufferFrames = static_cast<int> (bufferFrames);
    streamFormat.deviceLatencySeconds = static_cast<double> (latency) * 1.0e-7;

    // One period is enough while it leaves time for the thread to wake up.
    const auto shortPeriod = streamFormat.periodFrames < shortestSafeQueueSeconds * streamFormat.sampleRateHz;
    streamFormat.queuedFrames = juce::jmin (streamFormat.bufferFrames, streamFormat.periodFrames * (shortPeriod ? 2 : 1));

    candidate->audioClient = audio;
    candidate->process = loopback;
    device = std::move (candidate);
    return juce::Result::ok();
}

juce::Result WasapiStream::openProcess (unsigned pid)
{
    close();
    if (! pid || pid == GetCurrentProcessId() || direction != EndpointDirection::capture)
        return wasapi::failure (Text::audioOpen, E_INVALIDARG);

    // Keep the activation blob and event alive even if the operation completes after our timeout.
    struct Completion final : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                                            IActivateAudioInterfaceCompletionHandler, Microsoft::WRL::FtmBase>
    {
        AUDIOCLIENT_ACTIVATION_PARAMS request {};
        PROPVARIANT params {};
        EventHandle done { true };
        HRESULT STDMETHODCALLTYPE ActivateCompleted (IActivateAudioInterfaceAsyncOperation*) override
        {
            SetEvent (done.get());
            return S_OK;
        }
    };
    auto callback = Microsoft::WRL::Make<Completion>();
    if (! callback || ! callback->done.get())
        return wasapi::failure (Text::audioOpen, E_OUTOFMEMORY);
    callback->request.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    callback->request.ProcessLoopbackParams = { pid, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE };
    callback->params.vt = VT_BLOB;
    callback->params.blob = { sizeof (callback->request), reinterpret_cast<BYTE*> (&callback->request) };
    wasapi::ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    auto hr = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof (IAudioClient),
                                           &callback->params, callback.Get(), &op);
    if (SUCCEEDED (hr) && WaitForSingleObject (callback->done.get(), 3000) != WAIT_OBJECT_0)
        hr = HRESULT_FROM_WIN32 (ERROR_TIMEOUT);
    HRESULT activated = E_FAIL;
    wasapi::ComPtr<IUnknown> result;
    if (SUCCEEDED (hr)) hr = op->GetActivateResult (&activated, &result);
    if (SUCCEEDED (hr)) hr = activated;
    auto candidate = std::make_unique<Device>();
    if (SUCCEEDED (hr)) hr = result.As (&candidate->audioClient);
    // Process loopback does not implement GetMixFormat. Request float stereo explicitly.
    WAVEFORMATEX format { WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0 };
    auto& audio = candidate->audioClient;
    if (SUCCEEDED (hr)) hr = audio->Initialize (AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 1000000, 0, &format, nullptr);
    if (SUCCEEDED (hr)) hr = audio->SetEventHandle (candidate->bufferReady.get());
    if (SUCCEEDED (hr)) hr = audio->GetService (IID_PPV_ARGS (&candidate->captureClient));
    if (FAILED (hr)) return wasapi::failure (Text::audioOpen, hr);
    streamFormat = { 48000, 2, 480, 4800, 480 };
    candidate->process = true;
    device = std::move (candidate);
    return juce::Result::ok();
}

juce::Result WasapiStream::start()
{
    jassert (device != nullptr && ! thread.joinable());

    if (direction == EndpointDirection::render)
    {
        BYTE* data = nullptr;
        const auto frames = static_cast<UINT32> (streamFormat.queuedFrames);

        if (const auto code = device->renderClient->GetBuffer (frames, &data); FAILED (code))
            return wasapi::failure (Text::audioStart, code);

        device->renderClient->ReleaseBuffer (frames, AUDCLNT_BUFFERFLAGS_SILENT);
    }

    failureCode.store (S_OK);
    lateCount.store (0);

    if (const auto code = device->audioClient->Start(); FAILED (code))
        return wasapi::failure (Text::audioStart, code);

    running.store (true, std::memory_order_release);
    thread = std::thread ([this] { run(); });
    return juce::Result::ok();
}

void WasapiStream::close()
{
    if (thread.joinable())
    {
        SetEvent (device->stopRequested.get());
        thread.join();
    }

    device.reset();
}

juce::Result WasapiStream::failure() const
{
    const auto code = static_cast<HRESULT> (failureCode.load (std::memory_order_acquire));
    return FAILED (code) ? wasapi::failure (Text::audioStoppedByItself, code) : juce::Result::ok();
}

void WasapiStream::run() noexcept
{
    const wasapi::ComScope com (COINIT_MULTITHREADED);
    const juce::ScopedNoDenormals noDenormals;
    DWORD taskIndex = 0;
    const auto task = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);

    const HANDLE events[] { device->stopRequested.get(), device->bufferReady.get() };
    const auto periodSeconds = streamFormat.periodFrames / streamFormat.sampleRateHz;
    auto previousWakeup = nowSeconds();
    auto timeouts = 0;
    HRESULT code = S_OK;

    while (SUCCEEDED (code))
    {
        const auto signal = WaitForMultipleObjects (2, events, FALSE, idleTimeoutMs);

        if (signal == WAIT_OBJECT_0)
            break;

        if (signal != WAIT_OBJECT_0 + 1)
        {
            client.streamIdle();
            if (device->process)
            {
                // A silent process or render loopback can go indefinitely without events.
                continue;
            }
            UINT32 padding = 0;
            code = device->audioClient->GetCurrentPadding (&padding);

            if (SUCCEEDED (code) && ++timeouts >= maxIdleTimeouts)
                code = AUDCLNT_E_DEVICE_INVALIDATED;

            continue;
        }

        timeouts = 0;
        const auto now = nowSeconds();

        if (now - previousWakeup > periodSeconds + streamFormat.queuedFrames / streamFormat.sampleRateHz)
            lateCount.fetch_add (1, std::memory_order_relaxed);

        previousWakeup = now;
        code = direction == EndpointDirection::capture ? serviceCapture (now) : serviceRender (now);
    }

    device->audioClient->Stop();
    failureCode.store (code, std::memory_order_release);
    running.store (false, std::memory_order_release);

    if (task != nullptr)
        AvRevertMmThreadCharacteristics (task);
}

long WasapiStream::serviceCapture (double now) noexcept
{
    for (int packet = 0; packet < 32; ++packet)
    {
        if (device->process)
        {
            // Some Windows 10 builds keep returning packets on blind GetBuffer calls.
            UINT32 available = 0;
            const auto hr = device->captureClient->GetNextPacketSize (&available);
            if (FAILED (hr) || ! available) return hr;
        }
        BYTE* data = nullptr;
        UINT32 frames = 0;
        DWORD flags = 0;
        const auto code = device->captureClient->GetBuffer (&data, &frames, &flags, nullptr, nullptr);

        if (code == AUDCLNT_S_BUFFER_EMPTY)
            return S_OK;

        if (FAILED (code))
            return code;

        // A silent packet may contain anything, so the client gets no data pointer for it.
        const auto* samples = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 ? nullptr : reinterpret_cast<const float*> (data);
        client.captured (samples, static_cast<int> (frames), streamFormat.channels,
                         (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0, now);

        if (const auto released = device->captureClient->ReleaseBuffer (frames); FAILED (released))
            return released;
    }
    return S_OK;
}

long WasapiStream::serviceRender (double now) noexcept
{
    UINT32 padding = 0;

    if (const auto code = device->audioClient->GetCurrentPadding (&padding); FAILED (code))
        return code;

    const auto frames = streamFormat.queuedFrames - static_cast<int> (padding);

    if (frames <= 0)
        return S_OK;

    BYTE* data = nullptr;

    if (const auto code = device->renderClient->GetBuffer (static_cast<UINT32> (frames), &data); FAILED (code))
        return code;

    client.render (reinterpret_cast<float*> (data), frames, streamFormat.channels, now);
    return device->renderClient->ReleaseBuffer (static_cast<UINT32> (frames), 0);
}
