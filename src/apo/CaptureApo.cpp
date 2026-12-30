#include "apo/CaptureApo.h"
#include "apo/LockedPages.h"
#if defined(VSTC_STREAM_PROBE)
 #include "apo/StreamProbe.h"
#elif defined(VSTC_STREAM_SFX)
 #include "apo/StreamRoute.h"
 #include "apo/StreamDiagnostics.h"
#endif

#include <baseaudioprocessingobject.h>
#include <cstring>
#include <mutex>
#include <new>
#include <optional>
#include <utility>
#include <wrl/client.h>

extern "C" IMAGE_DOS_HEADER __ImageBase; // the start of this DLL, supplied by the linker

namespace
{

/** Code, constants and tables of this DLL. All instances use them, so they share one lock. */
class LockedImage
{
public:
    HRESULT acquire() noexcept
    {
        const std::scoped_lock guard (mutex);
        const auto* base = reinterpret_cast<const BYTE*> (&__ImageBase);
        const auto& header = *reinterpret_cast<const IMAGE_NT_HEADERS*> (base + __ImageBase.e_lfanew);
        const auto result = users == 0 ? pages.lock (&__ImageBase, header.OptionalHeader.SizeOfImage) : S_OK;
        if (SUCCEEDED (result))
            ++users;
        return result;
    }

    void release() noexcept
    {
        const std::scoped_lock guard (mutex);
        if (--users == 0)
            pages.unlock();
    }

private:
    std::mutex mutex;
    int users = 0;
    apo::LockedPages pages;
};

LockedImage image;
std::atomic<long> outstanding { 0 };

/** The class is filled in by DllGetClassObject: a loaded DLL serves only one. */
APO_REG_PROPERTIES properties {
#if defined(VSTC_STREAM_SFX)
    apo::streamClass, static_cast<APO_FLAG> (APO_FLAG_DEFAULT | APO_FLAG_INPLACE),
    L"VST Connector SFX", L"VST Connector", 1, 0, 1, 1, 1, 1, ULONG_MAX, 1, { __uuidof (IAudioProcessingObject) }
#elif defined(VSTC_STREAM_PROBE)
    apo::probe::classId, static_cast<APO_FLAG> (APO_FLAG_DEFAULT | APO_FLAG_INPLACE),
    L"VST Connector Stream Probe", L"VST Connector", 1, 0, 1, 1, 1, 1, ULONG_MAX, 1, { __uuidof (IAudioProcessingObject) }
#else
    apo::captureClass, static_cast<APO_FLAG> (APO_FLAG_DEFAULT | APO_FLAG_INPLACE),
    L"VST Connector Capture", L"VST Connector", 1, 0, 1, 1, 1, 1, ULONG_MAX, 1, { __uuidof (IAudioProcessingObject) }
#endif
};

class Capture final : public CBaseAudioProcessingObject, public IAudioSystemEffects3
{
public:
    /** Windows Audio creates its effects as part of an object of its own, which then counts the references. */
    explicit Capture (IUnknown* controlling)
        : CBaseAudioProcessingObject (&properties), outer (controlling != nullptr ? *controlling : own)
    {
        ++outstanding;
    }
    ~Capture() override
    {
        bridge.reset();
        unlockMemory();
#if defined(VSTC_STREAM_PROBE)
        if (pulse)
            UnmapViewOfFile (pulse);
#endif
        --outstanding;
    }

    // An instance has its pages to itself, so locking it does not concern anything else.
    static void* operator new (size_t bytes, const std::nothrow_t&) noexcept
    {
        return VirtualAlloc (nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    static void operator delete (void* memory) noexcept { VirtualFree (memory, 0, MEM_RELEASE); }
    static void operator delete (void* memory, const std::nothrow_t&) noexcept { operator delete (memory); }

    IUnknown& ownIdentity() noexcept { return own; }

    HRESULT STDMETHODCALLTYPE QueryInterface (REFIID iid, void** result) override { return outer.QueryInterface (iid, result); }
    ULONG STDMETHODCALLTYPE AddRef() override { return outer.AddRef(); }
    ULONG STDMETHODCALLTYPE Release() override { return outer.Release(); }

    HRESULT STDMETHODCALLTYPE Initialize (UINT32 size, BYTE* bytes) override
    {
#if defined(VSTC_STREAM_PROBE)
        // Read before any COM call can change the calling thread's activity.
        activity = apo::probe::currentActivity();
        apo::probe::report (apo::probe::initializeEntered);
#elif defined(VSTC_STREAM_SFX)
        if (EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_ID, &activity) != ERROR_SUCCESS) activity = {};
        const auto status = initializeEffect (size, bytes);
        diagnostics.send (apo::diag::initialize, activity, { status, route, 0, 0, 0, size });
        return status;
    }

    HRESULT initializeEffect (UINT32 size, BYTE* bytes)
    {
#endif
        if (m_bIsInitialized)
            return APOERR_ALREADY_INITIALIZED;
        if (! bytes)
            return E_INVALIDARG;
#if defined(VSTC_STREAM_SFX)
        if (size == sizeof (APOInitSystemEffects))
        {
            // Legacy pre-mix initialization has neither a processing mode nor a discovery flag.
            APOInitSystemEffects legacy;
            std::memcpy (&legacy, bytes, sizeof (legacy));
            if (legacy.APOInit.cbSize != size) return E_INVALIDARG;
            APOInitSystemEffects2 init {};
            init.APOInit = { sizeof (init), legacy.APOInit.clsid };
            init.pDeviceCollection = legacy.pDeviceCollection;
            init.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_DEFAULT;
            return initializeSystemEffect<APOInitSystemEffects2> (reinterpret_cast<const BYTE*> (&init));
        }
#endif
        if (size == sizeof (APOInitSystemEffects2))
            return initializeSystemEffect<APOInitSystemEffects2> (bytes);
        if (size == sizeof (APOInitSystemEffects3))
            return initializeSystemEffect<APOInitSystemEffects3> (bytes);
        return E_INVALIDARG;
    }

    HRESULT STDMETHODCALLTYPE GetEffectsList (GUID** effects, UINT* count, HANDLE) override
    {
        return listEffect (effects, count, apo::chainEffect);
    }

    HRESULT STDMETHODCALLTYPE GetControllableSystemEffectsList (AUDIO_SYSTEMEFFECT** effects, UINT* count, HANDLE) override
    {
        return listEffect (effects, count, AUDIO_SYSTEMEFFECT { apo::chainEffect, FALSE, AUDIO_SYSTEMEFFECT_STATE_ON });
    }

    HRESULT STDMETHODCALLTYPE SetAudioSystemEffectState (GUID, AUDIO_SYSTEMEFFECT_STATE) override
    {
        return E_NOTIMPL;
    }

    HRESULT STDMETHODCALLTYPE GetLatency (HNSTIME* latency) override
    {
        if (! latency)
            return E_POINTER;
        if (! m_bIsInitialized)
            return APOERR_NOT_INITIALIZED;
#if defined(VSTC_STREAM_SFX)
        if (! sent) { *latency = 0; return S_OK; }
#endif
        *latency = session.exchange() ? (10000000LL * format.maxFrames + format.sampleRate / 2) / format.sampleRate : 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE LockForProcess (UINT32 inputs, APO_CONNECTION_DESCRIPTOR** in,
                                               UINT32 outputs, APO_CONNECTION_DESCRIPTOR** out) override
#if defined(VSTC_STREAM_SFX)
    {
        const auto status = prepareStream (inputs, in, outputs, out);
        diagnostics.send (apo::diag::lock, activity, { status, route, format.sampleRate, format.channels, format.maxFrames });
        return status;
    }

    HRESULT prepareStream (UINT32 inputs, APO_CONNECTION_DESCRIPTOR** in,
                           UINT32 outputs, APO_CONNECTION_DESCRIPTOR** out)
#endif
    {
        if (! m_bIsInitialized)
            return APOERR_NOT_INITIALIZED;
        if (discovery)
            return E_UNEXPECTED;
        if (m_bIsLocked)
            return APOERR_APO_LOCKED;
        if (inputs != 1 || outputs != 1)
            return APOERR_NUM_CONNECTIONS_INVALID;
        if (! in || ! out || ! *in || ! *out || ! in[0]->pFormat || ! out[0]->pFormat)
            return E_POINTER;
        const auto frames = in[0]->u32MaxFrameCount;
        if (! frames || out[0]->u32MaxFrameCount != frames)
            return APOERR_INVALID_CONNECTION_FORMAT;
        UNCOMPRESSEDAUDIOFORMAT audio {};
        if (FAILED (in[0]->pFormat->GetUncompressedAudioFormat (&audio)))
            return APOERR_INVALID_CONNECTION_FORMAT;

        // Windows creates more instances than it uses, so only the one that gets the sound offers it.
        format = { frames, audio.dwSamplesPerFrame, static_cast<UINT32> (audio.fFramesPerSecond) };
        // A third overlapping capture must never bypass the mute of the two existing streams.
#if defined(VSTC_STREAM_SFX)
        sent = false;
        if (assigned && apo::isSupported (format) && format.channels == 2 && format.sampleRate == 48000)
        {
            const auto opened = session.open (place, endpointId, format);
            diagnostics.send (apo::diag::session, activity, { opened });
        }
#else
        silence = assigned && apo::isSupported (format) && FAILED (session.open (place, endpointId, format)) && microphone;
#endif
#if defined(VSTC_STREAM_PROBE)
        if (vst && apo::isSupported (format) && format.channels == 2 && format.sampleRate == 48000)
            session.open (place, endpointId, format);
#endif

        auto result = lockMemory();
#if defined(VSTC_STREAM_SFX)
        diagnostics.send (apo::diag::memory, activity, { result });
        if (FAILED (result))
        {
            unlockMemory();
            session.close();
            result = S_OK; // Resource pressure must not prevent other apps from opening the speakers.
        }
#endif
        if (SUCCEEDED (result))
            result = CBaseAudioProcessingObject::LockForProcess (inputs, in, outputs, out);
        if (FAILED (result))
        {
            unlockMemory();
            session.close();
            return result;
        }
        if (session.exchange())
            bridge.emplace (*session.exchange(), format, session.requestEvent());
        isReady = true;
        return result;
    }

    HRESULT STDMETHODCALLTYPE UnlockForProcess() override
    {
        const auto result = CBaseAudioProcessingObject::UnlockForProcess();
        if (SUCCEEDED (result))
        {
            isReady = false;
            bridge.reset();
            unlockMemory();
            session.close();
        }
        return result;
    }

    HRESULT STDMETHODCALLTYPE Reset() override
    {
#if defined(VSTC_STREAM_SFX)
        sent = false;
#endif
        if (! m_bIsInitialized)
            return APOERR_NOT_INITIALIZED;
        if (bridge)
            bridge.emplace (*session.exchange(), format, session.requestEvent());
        return S_OK;
    }

    void STDMETHODCALLTYPE APOProcess (UINT32 inputs, APO_CONNECTION_PROPERTY** in,
                                        UINT32 outputs, APO_CONNECTION_PROPERTY** out) override
    {
        if (outputs != 1 || ! out || ! *out)
            return;
        if (inputs != 1 || ! in || ! *in || ! isReady)
        {
            (*out)->u32ValidFrameCount = 0;
            (*out)->u32BufferFlags = BUFFER_INVALID;
        }
#if defined(VSTC_STREAM_PROBE)
        else if (vst)
        {
            // A diagnostic window is one-shot. On a missed deadline stay dry until the stream closes.
            const auto now = GetTickCount64();
            const bool active = pulseReady && pulse->applies (activity, now);
            auto* meter = pulseReady ? pulse->meter (activity, now) : nullptr;
            const auto peak = [this] (const APO_CONNECTION_PROPERTY& packet)
            {
                float value = 0;
                if (packet.u32BufferFlags == BUFFER_VALID && packet.pBuffer && packet.u32ValidFrameCount <= format.maxFrames)
                    for (size_t i = 0; i < size_t (packet.u32ValidFrameCount) * format.channels; ++i)
                        value = std::max (value, std::abs (reinterpret_cast<const float*> (packet.pBuffer)[i]));
                return value;
            };
            const float before = meter ? peak (**in) : 0;
            if (! (*in)->u32ValidFrameCount)
                passThrough (**in, **out);
            else if (bridge && active
                && ! session.exchange()->left.load() && (! sent || session.exchange()->state == apo::Exchange::State::output))
            {
                bridge->process (**in, **out);
                sent = true;
            }
            else
            {
                if (sent && active)
                    ++session.exchange()->lost;
                if (sent)
                    pulseReady = false;
                passThrough (**in, **out);
            }
            if (meter && before > 0)
            {
                meter->input.store (std::max (meter->input.load(), before));
                meter->output.store (std::max (meter->output.load(), peak (**out)));
                ++meter->packets;
            }
        }
#endif
#if defined(VSTC_STREAM_SFX)
        else if (bridge && (*in)->u32ValidFrameCount)
        {
            auto& block = *session.exchange();
            const auto state = block.state.load();
            if (block.left || state == apo::Exchange::State::input || (sent && state != apo::Exchange::State::output))
            {
                if (sent && ! block.left) ++block.lost;
                sent = false;
                passThrough (**in, **out);
            }
            else
            {
                // Discard the delay line and any late response on (re)attachment.
                if (! sent) bridge.emplace (block, format, session.requestEvent());
                bridge->process (**in, **out);
                sent = true;
            }
        }
#else
        else if (bridge)
            bridge->process (**in, **out);
#endif
        else
            passThrough (**in, **out);
    }

private:
    HRESULT findInterface (REFIID iid, void** result)
    {
        if (! result)
            return E_POINTER;
        if (iid == __uuidof (IUnknown))
        {
            *result = &own;
            own.AddRef();
            return S_OK;
        }
        if (iid == __uuidof (IAudioProcessingObject))
            *result = static_cast<IAudioProcessingObject*> (this);
        else if (iid == __uuidof (IAudioProcessingObjectRT))
            *result = static_cast<IAudioProcessingObjectRT*> (this);
        else if (iid == __uuidof (IAudioProcessingObjectConfiguration))
            *result = static_cast<IAudioProcessingObjectConfiguration*> (this);
        else if (iid == __uuidof (IAudioSystemEffects) || iid == __uuidof (IAudioSystemEffects2)
                 || iid == __uuidof (IAudioSystemEffects3))
            *result = static_cast<IAudioSystemEffects3*> (this);
        else
        {
            *result = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    /** Everything APOProcess touches, except the stack and the buffers of the caller. */
    HRESULT lockMemory() noexcept
    {
#if defined(VSTC_STREAM_SFX)
        if (place.name[0] == L'L') return S_OK;
#endif
#if defined(VSTC_STREAM_PROBE)
        // The offline peer has no real-time thread or working-set privilege. Session 0 always pins pages.
        if (vst && place.name[0] == L'L')
        {
            sent = false;
            pulseReady = true;
            return S_OK;
        }
#endif
        auto result = image.acquire();
        imageLocked = SUCCEEDED (result);
        if (SUCCEEDED (result))
            result = instancePages.lock (this, sizeof (*this));
        if (SUCCEEDED (result) && session.exchange())
            result = viewPages.lock (session.exchange(), sizeof (apo::Exchange));
#if defined(VSTC_STREAM_PROBE)
        sent = false;
        pulseReady = SUCCEEDED (result) && pulse && SUCCEEDED (controlPages.lock (pulse, sizeof (*pulse)));
#endif
        return result;
    }

    void unlockMemory() noexcept
    {
#if defined(VSTC_STREAM_PROBE)
        controlPages.unlock();
#endif
        viewPages.unlock();
        instancePages.unlock();
        if (std::exchange (imageLocked, false))
            image.release();
    }

    template <typename Init>
    HRESULT initializeSystemEffect (const BYTE* bytes)
    {
        Init init;
        std::memcpy (&init, bytes, sizeof (init));
        if (init.APOInit.cbSize != sizeof (init) || ! init.pDeviceCollection)
            return E_INVALIDARG;
        if (init.APOInit.clsid != properties.clsid)
            return APOERR_INVALID_APO_CLSID;

        // The last device is the endpoint; the software connector can belong to a different device.
        UINT count = 0;
        Microsoft::WRL::ComPtr<IMMDevice> device;
        Microsoft::WRL::ComPtr<IMMEndpoint> endpoint;
        EDataFlow flow {};
        if (FAILED (init.pDeviceCollection->GetCount (&count)) || count == 0
            || FAILED (init.pDeviceCollection->Item (count - 1, &device)) || ! device
            || FAILED (device.As (&endpoint)) || ! endpoint
            || FAILED (endpoint->GetDataFlow (&flow)) || (flow != eCapture && flow != eRender))
            return E_INVALIDARG;

        LPWSTR id = nullptr;
        auto result = device->GetId (&id);
        if (SUCCEEDED (result))
            result = id && *id ? StringCchCopyW (endpointId, ARRAYSIZE (endpointId), id) : E_INVALIDARG;
        CoTaskMemFree (id);
        if (FAILED (result))
            return result;

#if defined(VSTC_STREAM_PROBE)
        discovery = init.InitializeForDiscoveryOnly != FALSE;
        if (discovery)
            apo::probe::report (apo::probe::discoveryOnly);
        else if (flow != eRender)
            apo::probe::report (apo::probe::captureStream);
        else if (init.AudioProcessingMode == AUDIO_SIGNALPROCESSINGMODE_RAW)
            apo::probe::report (apo::probe::rawStream);
        else
        {
            if (activity != GUID {})
                pulse = apo::probe::openPulse();
            vst = pulse && pulse->vst.load();
            if (vst)
            {
                // The offline peer runs in the user's session; audiodg uses the global exchange.
                DWORD sessionId {};
                if (! ProcessIdToSessionId (GetCurrentProcessId(), &sessionId)
                    || ! apo::probe::streamName (place.name, activity, sessionId != 0))
                    return E_FAIL;
                if (! sessionId) StringCchCopyW (place.user, ARRAYSIZE (place.user), L"BA");
            }
            apo::probe::report (activity == GUID {} ? apo::probe::missingActivity : apo::probe::initialized, activity);
        }
#else
 #if defined(VSTC_STREAM_SFX)
        DWORD sessionId {};
        discovery = init.InitializeForDiscoveryOnly != FALSE;
        assigned = ! discovery && flow == eRender && init.AudioProcessingMode != AUDIO_SIGNALPROCESSINGMODE_RAW
                && ProcessIdToSessionId (GetCurrentProcessId(), &sessionId) && apo::streamPlace (place, activity, sessionId != 0);
        route = discovery ? apo::diag::discovery : flow != eRender ? apo::diag::capture
              : init.AudioProcessingMode == AUDIO_SIGNALPROCESSINGMODE_RAW ? apo::diag::raw
              : activity == GUID {} ? apo::diag::noActivity : assigned ? apo::diag::assigned : apo::diag::noRoute;
 #else
        // A program that asks for the raw microphone gets it. An unreadable entry must not cost the user the sound.
        microphone = flow == eCapture;
        assigned = init.AudioProcessingMode != AUDIO_SIGNALPROCESSINGMODE_RAW
                && apo::findSessionPlace (endpointId, place) == S_OK;
        discovery = init.InitializeForDiscoveryOnly != FALSE;
 #endif
#endif
        m_bIsInitialized = true;
        return S_OK;
    }

    // The effect list is immutable for the lifetime of this instance.
    template <typename Effect>
    HRESULT listEffect (Effect** effects, UINT* count, const Effect& value) const
    {
        if (! effects || ! count)
            return E_POINTER;
        *effects = nullptr;
        *count = 0;
        if (! m_bIsInitialized)
            return APOERR_NOT_INITIALIZED;
        if (! assigned)
            return S_OK;
        *effects = static_cast<Effect*> (CoTaskMemAlloc (sizeof (Effect)));
        if (! *effects)
            return E_OUTOFMEMORY;
        **effects = value;
        *count = 1;
        return S_OK;
    }

    void passThrough (const APO_CONNECTION_PROPERTY& input, APO_CONNECTION_PROPERTY& output) const noexcept
    {
        const auto frames = input.u32ValidFrameCount;
        const auto flags = silence ? BUFFER_SILENT : input.u32BufferFlags;
        auto* destination = reinterpret_cast<float*> (output.pBuffer);
        if (frames > format.maxFrames || ! destination || (flags != BUFFER_SILENT && (flags != BUFFER_VALID || ! input.pBuffer)))
        {
            output.u32ValidFrameCount = 0;
            output.u32BufferFlags = BUFFER_INVALID;
            return;
        }
        const auto samples = static_cast<size_t> (frames) * format.channels;
        if (flags == BUFFER_SILENT)
            std::fill_n (destination, samples, 0.0f);
        else if (input.pBuffer != output.pBuffer)
            std::memmove (destination, reinterpret_cast<const float*> (input.pBuffer), samples * sizeof (float));
#if defined(VSTC_STREAM_PROBE)
        if (! vst && flags == BUFFER_VALID && pulseReady && pulse->applies (activity, GetTickCount64()))
            for (size_t i = 0; i < samples; ++i)
                destination[i] *= 0.25f;
#endif
        output.u32ValidFrameCount = frames;
        output.u32BufferFlags = flags;
    }

    /** The only IUnknown that is not passed on to the controlling object. */
    class OwnIdentity final : public IUnknown
    {
    public:
        explicit OwnIdentity (Capture& capture) : owner (capture) {}
        HRESULT STDMETHODCALLTYPE QueryInterface (REFIID iid, void** result) override { return owner.findInterface (iid, result); }
        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
        ULONG STDMETHODCALLTYPE Release() override
        {
            const auto count = --refs;
            if (! count)
                delete &owner;
            return count;
        }

    private:
        Capture& owner;
        std::atomic<ULONG> refs { 1 };
    };

    OwnIdentity own { *this };
    IUnknown& outer;
    wchar_t endpointId[apo::Exchange::maxIdLength] {};
#if defined(VSTC_STREAM_PROBE)
    GUID activity {};
    apo::probe::GainPulse* pulse = nullptr;
    apo::LockedPages controlPages;
    bool pulseReady = false, vst = false, sent = false;
#elif defined(VSTC_STREAM_SFX)
    GUID activity {};
    apo::diag::Writer diagnostics;
    apo::diag::Route route {};
    std::atomic<bool> sent { false };
#endif
    apo::SessionPlace place;
    bool assigned = false, discovery = false, isReady = false;
    bool microphone = false, silence = false;
    apo::BlockFormat format;
    apo::CaptureSession session;
    std::optional<apo::CaptureBridge> bridge;
    bool imageLocked = false;
    apo::LockedPages instancePages, viewPages;
};

class Factory final : public IClassFactory
{
public:
    HRESULT STDMETHODCALLTYPE QueryInterface (REFIID iid, void** result) override
    {
        if (! result)
            return E_POINTER;
        *result = nullptr;
        if (iid != __uuidof (IUnknown) && iid != __uuidof (IClassFactory))
            return E_NOINTERFACE;
        *result = static_cast<IClassFactory*> (this);
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG> (++outstanding); }
    ULONG STDMETHODCALLTYPE Release() override { return static_cast<ULONG> (--outstanding); }
    HRESULT STDMETHODCALLTYPE LockServer (BOOL lock) override
    {
        outstanding += lock ? 1 : -1;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance (IUnknown* outer, REFIID iid, void** result) override
    {
#if defined(VSTC_STREAM_PROBE)
        apo::probe::report (apo::probe::createRequested);
#elif defined(VSTC_STREAM_SFX)
        apo::diag::Writer().send (apo::diag::create);
#endif
        if (! result)
            return E_POINTER;
        *result = nullptr;
        if (outer && iid != __uuidof (IUnknown))
            return CLASS_E_NOAGGREGATION; // the controlling object needs the identity of the instance
        auto* instance = new (std::nothrow) Capture (outer);
        if (! instance)
            return E_OUTOFMEMORY;
        const auto status = instance->ownIdentity().QueryInterface (iid, result);
        instance->ownIdentity().Release();
        return status;
    }
};

Factory factory;

} // namespace

STDAPI DllGetClassObject (REFCLSID clsid, REFIID iid, void** result)
{
    if (! result)
        return E_POINTER;
    *result = nullptr;
#if defined(VSTC_STREAM_PROBE)
    if (clsid != apo::probe::classId)
        return CLASS_E_CLASSNOTAVAILABLE;
    apo::probe::report (apo::probe::factoryRequested);
#elif defined(VSTC_STREAM_SFX)
    if (! apo::isStreamClass (clsid)) return CLASS_E_CLASSNOTAVAILABLE;
    apo::diag::Writer().send (apo::diag::factory);
    properties.clsid = clsid;
#else
    if (! apo::isCaptureClass (clsid))
        return CLASS_E_CLASSNOTAVAILABLE;
    properties.clsid = clsid;
#endif
    return factory.QueryInterface (iid, result);
}

STDAPI DllCanUnloadNow()
{
    return outstanding == 0 ? S_OK : S_FALSE;
}
