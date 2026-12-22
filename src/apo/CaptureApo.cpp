#include "apo/CaptureApo.h"
#include "apo/LockedPages.h"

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
    apo::captureClass, static_cast<APO_FLAG> (APO_FLAG_DEFAULT | APO_FLAG_INPLACE),
    L"VST Connector Capture", L"VST Connector", 1, 0, 1, 1, 1, 1, ULONG_MAX, 1, { __uuidof (IAudioProcessingObject) }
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
        if (m_bIsInitialized)
            return APOERR_ALREADY_INITIALIZED;
        if (! bytes)
            return E_INVALIDARG;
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
        *latency = session.exchange() ? (10000000LL * format.maxFrames + format.sampleRate / 2) / format.sampleRate : 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE LockForProcess (UINT32 inputs, APO_CONNECTION_DESCRIPTOR** in,
                                               UINT32 outputs, APO_CONNECTION_DESCRIPTOR** out) override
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
        silence = assigned && apo::isSupported (format) && FAILED (session.open (place, endpointId, format)) && microphone;

        auto result = lockMemory();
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
        else if (bridge)
            bridge->process (**in, **out);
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
        auto result = image.acquire();
        imageLocked = SUCCEEDED (result);
        if (SUCCEEDED (result))
            result = instancePages.lock (this, sizeof (*this));
        if (SUCCEEDED (result) && session.exchange())
            result = viewPages.lock (session.exchange(), sizeof (apo::Exchange));
        return result;
    }

    void unlockMemory() noexcept
    {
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

        // A program that asks for the raw microphone gets it. An unreadable entry must not cost the user the sound.
        microphone = flow == eCapture;
        assigned = init.AudioProcessingMode != AUDIO_SIGNALPROCESSINGMODE_RAW
                && apo::findSessionPlace (endpointId, place) == S_OK;
        discovery = init.InitializeForDiscoveryOnly != FALSE;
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
    if (! apo::isCaptureClass (clsid))
        return CLASS_E_CLASSNOTAVAILABLE;
    properties.clsid = clsid;
    return factory.QueryInterface (iid, result);
}

STDAPI DllCanUnloadNow()
{
    return outstanding == 0 ? S_OK : S_FALSE;
}
