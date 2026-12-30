#include "CaptureTest.h"
#include "apo/CaptureApo.h"
#include "apo/StreamProbe.h"
#include "apo/StreamRoute.h"
#include <TraceLoggingProvider.h>
#include <evntprov.h>

#include <array>
#include <bit>
#include <cstring>
#include <ks.h>
#include <ksmedia.h>
#include <psapi.h>
#include <source_location>
#include <span>
#include <vector>
#include <wrl/implements.h>

namespace
{

namespace wrl = Microsoft::WRL;
using wrl::ComPtr;

/** Ends the peer. The exit code is the line of the check. */
struct FailedCheck
{
    int line;
};

void require (bool ok, const std::source_location where = std::source_location::current())
{
    if (! ok)
        throw FailedCheck { static_cast<int> (where.line()) };
}

template <typename Condition>
void waitUntil (Condition condition, const std::source_location where = std::source_location::current())
{
    for (const auto deadline = GetTickCount64() + 10000; ! condition(); Sleep (1))
        require (GetTickCount64() < deadline, where);
}

/** How many pages of a block the process has locked in RAM. */
struct Pages
{
    size_t total = 0, locked = 0;

    static Pages count (const void* start, size_t bytes)
    {
        SYSTEM_INFO system {};
        GetSystemInfo (&system);
        std::vector<PSAPI_WORKING_SET_EX_INFORMATION> pages ((bytes + system.dwPageSize - 1) / system.dwPageSize);
        for (size_t i = 0; i < pages.size(); ++i)
            pages[i].VirtualAddress = static_cast<char*> (const_cast<void*> (start)) + i * system.dwPageSize;
        require (QueryWorkingSetEx (GetCurrentProcess(), pages.data(), static_cast<DWORD> (pages.size() * sizeof (pages[0]))) != FALSE);

        Pages result { pages.size() };
        for (const auto& page : pages)
            if (page.VirtualAttributes.Valid && page.VirtualAttributes.Locked)
                ++result.locked;
        return result;
    }

    bool allLocked() const { return total > 0 && locked == total; }
};

Pages imagePages()
{
    const auto module = GetModuleHandleW (TEST_APO_DLL);
    MODULEINFO info {};
    require (module && GetModuleInformation (GetCurrentProcess(), module, &info, sizeof (info)));
    return Pages::count (info.lpBaseOfDll, info.SizeOfImage);
}

/** An instance is the only thing in its allocation. */
Pages instancePages (const void* instance)
{
    MEMORY_BASIC_INFORMATION region {};
    require (VirtualQuery (instance, &region, sizeof (region)) != 0 && region.AllocationBase == region.BaseAddress);
    return Pages::count (region.BaseAddress, region.RegionSize);
}

/** The view of an instance is not visible from here, so this looks at every mapped block of that size. */
int lockedViews()
{
    auto found = 0;
    MEMORY_BASIC_INFORMATION region {};
    for (const char* address = nullptr; VirtualQuery (address, &region, sizeof (region)) != 0;
         address = static_cast<const char*> (region.BaseAddress) + region.RegionSize)
        if (region.Type == MEM_MAPPED && region.State == MEM_COMMIT && region.RegionSize >= sizeof (apo::Exchange)
            && region.RegionSize < sizeof (apo::Exchange) + 4096
            && Pages::count (region.BaseAddress, region.RegionSize).allLocked())
            ++found;
    return found;
}

/** The limit for locked memory. The DLL must never change it: in Windows Audio it is not ours. */
void setMinimumWorkingSet (size_t bytes)
{
    require (SetProcessWorkingSetSize (GetCurrentProcess(), bytes, bytes + (64u << 20)) != FALSE);
}

/** One of the many that the DLL accepts. */
constexpr CLSID testClass { 0x564dcb87, 0xcd1f, 0x4ac3, { 0xa0, 0x40, 1, 2, 3, 4, 5, 6 } };

constexpr size_t enoughToLock = 16u << 20;

class Devices final : public wrl::RuntimeClass<wrl::RuntimeClassFlags<wrl::ClassicCom>, IMMDeviceCollection,
                                               IMMDevice, IMMEndpoint>
{
public:
    UINT count = 2;
    EDataFlow flow = eCapture;
    PCWSTR id = captureTest::microphone;

    HRESULT STDMETHODCALLTYPE GetCount (UINT* result) override { *result = count; return S_OK; }
    HRESULT STDMETHODCALLTYPE Item (UINT index, IMMDevice** result) override
    {
        // The software connector at index 0 is not the endpoint.
        return index == 1 ? QueryInterface (IID_PPV_ARGS (result)) : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE GetDataFlow (EDataFlow* result) override { *result = flow; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetId (LPWSTR* result) override
    {
        const auto bytes = (wcslen (id) + 1) * sizeof (wchar_t);
        *result = static_cast<LPWSTR> (CoTaskMemAlloc (bytes));
        if (! *result)
            return E_OUTOFMEMORY;
        std::memcpy (*result, id, bytes);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Activate (REFIID, DWORD, PROPVARIANT*, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE OpenPropertyStore (DWORD, IPropertyStore**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetState (DWORD*) override { return E_NOTIMPL; }
};

bool checkEffects (IAudioProcessingObject& object, bool active)
{
    ComPtr<IAudioSystemEffects2> effects;
    ComPtr<IAudioSystemEffects3> controls;
    if (FAILED (object.QueryInterface (IID_PPV_ARGS (&effects))) || FAILED (effects.As (&controls)))
        return false;
    GUID* ids = nullptr;
    AUDIO_SYSTEMEFFECT* list = nullptr;
    UINT count = 10, numControls = 10;
    const auto ok = SUCCEEDED (effects->GetEffectsList (&ids, &count, nullptr))
                 && SUCCEEDED (controls->GetControllableSystemEffectsList (&list, &numControls, nullptr))
                 && count == numControls
                 && (active ? count == 1 && ids && list && *ids == apo::chainEffect && list->id == *ids
                              && ! list->canSetState && list->state == AUDIO_SYSTEMEFFECT_STATE_ON
                            : count == 0 && ! ids && ! list);
    CoTaskMemFree (ids);
    CoTaskMemFree (list);
    return ok;
}

template <typename Init>
bool checkDiscovery (IClassFactory& factory, Devices& devices, REFCLSID clsid = testClass)
{
    ComPtr<IAudioProcessingObject> object;
    ComPtr<IAudioProcessingObjectConfiguration> configuration;
    Init init {};
    init.APOInit = { sizeof (init), clsid };
    init.pDeviceCollection = &devices;
    init.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_DEFAULT;
    init.InitializeForDiscoveryOnly = TRUE;
    return SUCCEEDED (factory.CreateInstance (nullptr, IID_PPV_ARGS (&object)))
        && SUCCEEDED (object->Initialize (sizeof (init), reinterpret_cast<BYTE*> (&init)))
        && checkEffects (*object.Get(), clsid == testClass) && SUCCEEDED (object.As (&configuration))
        && configuration->LockForProcess (0, nullptr, 0, nullptr) == E_UNEXPECTED;
}

template <typename Init = APOInitSystemEffects2>
bool checkPassthrough (IClassFactory& factory, Devices& devices, REFGUID mode, REFCLSID clsid = testClass,
                       apo::probe::GainPulse* pulse = nullptr)
{
    ComPtr<IAudioProcessingObject> object;
    ComPtr<IAudioProcessingObjectConfiguration> configuration;
    ComPtr<IAudioProcessingObjectRT> capture;
    Init init {};
    init.APOInit = { sizeof (init), clsid };
    init.pDeviceCollection = &devices;
    init.AudioProcessingMode = mode;
    HNSTIME latency = -1;
    WAVEFORMATEX audio { WAVE_FORMAT_IEEE_FLOAT, 1, 44100, 44100 * 4, 4, 32, 0 };
    ComPtr<IAudioMediaType> format;
    if (FAILED (factory.CreateInstance (nullptr, IID_PPV_ARGS (&object)))
        || FAILED (object->Initialize (sizeof (init), reinterpret_cast<BYTE*> (&init)))
        || ! checkEffects (*object.Get(), false) || FAILED (object->GetLatency (&latency)) || latency != 0
        || FAILED (object.As (&configuration)) || FAILED (object.As (&capture))
        || FAILED (CreateAudioMediaType (&audio, sizeof (audio), &format)))
        return false;

    std::array<float, 4> source { 0.25f, -0.5f, 0.75f, 0.0f }, result { 0, 0, 0, 1 };
    APO_CONNECTION_DESCRIPTOR input { APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR> (source.data()),
                                       4, format.Get(), APO_CONNECTION_DESCRIPTOR_SIGNATURE };
    auto output = input;
    output.pBuffer = reinterpret_cast<UINT_PTR> (result.data());
    auto* in = &input;
    auto* out = &output;
    if (FAILED (configuration->LockForProcess (1, &in, 1, &out)))
        return false;
    APO_CONNECTION_PROPERTY a { input.pBuffer, 3, BUFFER_VALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    APO_CONNECTION_PROPERTY b { output.pBuffer, 0, BUFFER_INVALID, APO_CONNECTION_PROPERTY_SIGNATURE };
    auto* from = &a;
    auto* to = &b;
    const auto original = source;
    capture->APOProcess (1, &from, 1, &from);
    if (source != original || a.u32ValidFrameCount != 3 || a.u32BufferFlags != BUFFER_VALID)
        return false;
    capture->APOProcess (1, &from, 1, &to);
    if (b.u32ValidFrameCount != 3 || b.u32BufferFlags != BUFFER_VALID
        || result != std::array<float, 4> { 0.25f, -0.5f, 0.75f, 1.0f })
        return false;
    if (pulse)
    {
        const auto now = GetTickCount64();
        pulse->start.store (now);
        if (! pulse->applies (pulse->key, now) || pulse->applies (testClass, now)
            || pulse->applies (pulse->key, now - 1) || pulse->applies (pulse->key, now + pulse->durationMs))
            return false;
        capture->APOProcess (1, &from, 1, &to);
        if (result != std::array<float, 4> { 0.0625f, -0.125f, 0.1875f, 1.0f })
            return false;
        capture->APOProcess (1, &from, 1, &from);
        if (source != std::array<float, 4> { 0.0625f, -0.125f, 0.1875f, 0.0f })
            return false;
        pulse->start.store (now - pulse->durationMs);
        source = original;
        capture->APOProcess (1, &from, 1, &to);
        if (result != std::array<float, 4> { 0.25f, -0.5f, 0.75f, 1.0f })
            return false;
    }
    a.u32BufferFlags = BUFFER_SILENT;
    capture->APOProcess (1, &from, 1, &to);
    return b.u32ValidFrameCount == 3 && b.u32BufferFlags == BUFFER_SILENT
        && result == std::array<float, 4> { 0, 0, 0, 1 } && SUCCEEDED (configuration->UnlockForProcess());
}

// Stand-in for audiodg. Only a synthetic thread activity and the in-memory Devices above.
void checkStreamProbe (HMODULE module, PCWSTR key)
{
    using namespace apo::probe;
    const auto getClass = std::bit_cast<decltype (&DllGetClassObject)> (GetProcAddress (module, "DllGetClassObject"));
    ComPtr<IClassFactory> factory;
    require (getClass && getClass (testClass, IID_PPV_ARGS (&factory)) == CLASS_E_CLASSNOTAVAILABLE);
    require (SUCCEEDED (getClass (classId, IID_PPV_ARGS (&factory))));
    const auto devices = wrl::Make<Devices>();
    require (devices != nullptr);
    GUID id {};
    require (SUCCEEDED (CLSIDFromString (key, &id)) && id != GUID_NULL);
    auto previous = id;
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_SET_ID, &previous) == ERROR_SUCCESS);
    {
        ComPtr<IAudioProcessingObject> invalid;
        require (SUCCEEDED (factory->CreateInstance (nullptr, IID_PPV_ARGS (&invalid))));
        require (invalid->Initialize (0, nullptr) == E_INVALIDARG);
    }
    require (checkPassthrough (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_DEFAULT, classId));
    devices->flow = eRender;
    require (checkDiscovery<APOInitSystemEffects2> (*factory.Get(), *devices.Get(), classId));
    require (checkDiscovery<APOInitSystemEffects3> (*factory.Get(), *devices.Get(), classId));
    require (checkPassthrough (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_RAW, classId));
    const PulseName name (GetCurrentProcessId());
    const apo::Handle mapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (GainPulse), name.text));
    require (mapping && GetLastError() != ERROR_ALREADY_EXISTS);
    auto* view = MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (GainPulse));
    require (view != nullptr);
    auto* pulse = new (view) GainPulse {};
    pulse->key = id;
    require (checkPassthrough (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_DEFAULT, classId, pulse));
    require (UnmapViewOfFile (view) != FALSE);
    require (checkPassthrough<APOInitSystemEffects3> (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_COMMUNICATIONS, classId));
    GUID current {};
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_SET_ID, &current) == ERROR_SUCCESS && current == id);
    require (checkPassthrough (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_DEFAULT, classId));
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_SET_ID, &previous) == ERROR_SUCCESS);
}

void checkWithoutSession (IClassFactory& factory, Devices& devices)
{
    require (checkDiscovery<APOInitSystemEffects2> (factory, devices));
    require (checkDiscovery<APOInitSystemEffects3> (factory, devices));
    require (checkPassthrough (factory, devices, AUDIO_SIGNALPROCESSINGMODE_RAW));
    devices.id = L"Unassigned";
    require (checkPassthrough (factory, devices, AUDIO_SIGNALPROCESSINGMODE_COMMUNICATIONS));
    devices.id = captureTest::microphone;
}

/** The way Windows Audio creates an effect: as a part of its own object. */
class Aggregate final : public IUnknown
{
public:
    explicit Aggregate (IClassFactory& factory)
    {
        void* result = nullptr;
        require (factory.CreateInstance (this, __uuidof (IAudioProcessingObject), &result) == CLASS_E_NOAGGREGATION && ! result);
        require (SUCCEEDED (factory.CreateInstance (this, IID_PPV_ARGS (&inner))));
    }

    HRESULT STDMETHODCALLTYPE QueryInterface (REFIID iid, void** result) override
    {
        if (iid != __uuidof (IUnknown))
            return inner->QueryInterface (iid, result);
        *result = static_cast<IUnknown*> (this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }

    ULONG refs = 1;
    ComPtr<IUnknown> inner;
};

void checkAggregation (IClassFactory& factory)
{
    Aggregate whole (factory);
    {
        ComPtr<IAudioProcessingObject> object;
        ComPtr<IAudioProcessingObjectRT> capture;
        ComPtr<IUnknown> identity;
        require (SUCCEEDED (whole.QueryInterface (IID_PPV_ARGS (&object))) && whole.refs == 2);
        require (SUCCEEDED (object.As (&capture)) && SUCCEEDED (capture.As (&identity)) && whole.refs == 4);
        require (identity.Get() == &whole);
    }
    require (whole.refs == 1);
}

/** One APO instance and its only connection, driven the way the Windows capture engine would. */
class Stream
{
public:
    explicit Stream (IClassFactory& factory, REFCLSID clsid = testClass)
    {
        require (SUCCEEDED (factory.CreateInstance (nullptr, IID_PPV_ARGS (&object))));
        require (SUCCEEDED (object.As (&configuration)) && SUCCEEDED (object.As (&capture)));
        init.APOInit = { sizeof (init), clsid };
        init.AudioProcessingMode = AUDIO_SIGNALPROCESSINGMODE_COMMUNICATIONS;
    }

    HRESULT initialize (Devices& devices, bool legacy = false)
    {
        if (legacy)
        {
            APOInitSystemEffects first {};
            first.APOInit = { sizeof (first), init.APOInit.clsid };
            first.pDeviceCollection = &devices;
            return object->Initialize (sizeof (first), reinterpret_cast<BYTE*> (&first));
        }
        init.pDeviceCollection = &devices;
        return object->Initialize (sizeof (init), bytes());
    }

    /** A failed attempt must leave the instance usable, so all of them share this one. */
    void checkInvalidInitialization (Devices& devices)
    {
        init.pDeviceCollection = nullptr;
        require (FAILED (object->Initialize (sizeof (init), bytes())));
        init.APOInit.cbSize = 0;
        require (initialize (devices) == E_INVALIDARG);
        init.APOInit.cbSize = sizeof (init);
        require (FAILED (object->Initialize (sizeof (init) - 1, bytes())));
        devices.count = 0;
        require (initialize (devices) == E_INVALIDARG);
        devices.count = 2;
        devices.flow = eAll;
        require (initialize (devices) == E_INVALIDARG);
        devices.flow = eCapture;
        init.APOInit.clsid = CLSID_NULL;
        require (initialize (devices) == APOERR_INVALID_APO_CLSID);
        init.APOInit.clsid = testClass;
    }

    void checkInitialized (Devices& devices)
    {
        require (checkEffects (*object.Get(), true));
        require (initialize (devices) == APOERR_ALREADY_INITIALIZED);
        require (latency() == 0); // no format yet
        APO_REG_PROPERTIES* properties = nullptr;
        require (SUCCEEDED (object->GetRegistrationProperties (&properties)) && properties->clsid == testClass);
        CoTaskMemFree (properties);
    }

    HNSTIME latency()
    {
        HNSTIME result = -1;
        require (SUCCEEDED (object->GetLatency (&result)));
        return result;
    }

    void checkUnsupportedFormats()
    {
        require (FAILED (lock ({ WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0 })));
        require (FAILED (lock (stereo, frames, 0)));
    }

    /** More than two channels and very long packets are left alone: the sound must not suffer. */
    void checkUnprocessedFormats()
    {
        require (SUCCEEDED (lock (stereo, apo::Exchange::maxFrames + 1)));
        require (latency() == 0 && process (0.5f) == BUFFER_VALID && data[0] == 0.5f);
        unlock();
    }

    HRESULT tryLock() { return lock (stereo); }
    void lock() { require (SUCCEEDED (tryLock())); }
    void unlock() { require (SUCCEEDED (configuration->UnlockForProcess())); }
    void reset() { require (SUCCEEDED (object->Reset())); }
    const void* address() const { return object.Get(); }

    /** Sends a packet of +level and -level in place and returns the flags of the answer. */
    UINT32 process (float level, unsigned length = frames)
    {
        for (unsigned i = 0; i < length; ++i)
        {
            data[i * 2] = level;
            data[i * 2 + 1] = -level;
        }

        APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (data.data()), length, BUFFER_VALID,
                                         APO_CONNECTION_PROPERTY_SIGNATURE };
        auto* property = &buffer;
        capture->APOProcess (1, &property, 1, &property);
        require (buffer.u32ValidFrameCount == length);
        return buffer.u32BufferFlags;
    }

    void expectSilence (float level, const std::source_location where = std::source_location::current())
    {
        require (process (level) == BUFFER_SILENT, where);
        require (std::all_of (data.begin(), data.end(), [] (float x) { return x == 0.0f; }), where);
    }

    /** The host has doubled the previous block with VST2, then added 0.1 with VST3. */
    void expectReply (float level, float previous, const std::source_location where = std::source_location::current())
    {
        const std::vector<float> levels (frames, previous);
        expectReply (level, levels, where);
    }

    /** The same for a packet of any length whose reply belongs to several earlier ones. */
    void expectReply (float level, std::span<const float> earlier, const std::source_location where = std::source_location::current())
    {
        require (process (level, static_cast<unsigned> (earlier.size())) == BUFFER_VALID, where);
        for (size_t i = 0; i < earlier.size(); ++i)
            require (std::abs (data[i * 2] - (0.1f + 2.0f * earlier[i])) <= 1.0e-5f
                     && std::abs (data[i * 2 + 1] - (0.1f - 2.0f * earlier[i])) <= 1.0e-5f, where);
    }

    bool isReply (float level, float previous)
    {
        return process (level) == BUFFER_VALID
            && std::abs (data.front() - (0.1f + 2.0f * previous)) <= 1.0e-5f && std::abs (data.back() - (0.1f - 2.0f * previous)) <= 1.0e-5f;
    }

    void expectUnprocessed (float level, float previous, const std::source_location where = std::source_location::current())
    {
        require (process (level) == BUFFER_VALID, where);
        for (size_t i = 0; i < frames; ++i)
            require (data[i * 2] == previous && data[i * 2 + 1] == -previous, where);
    }

private:
    static constexpr auto frames = captureTest::format.maxFrames;
    static constexpr WAVEFORMATEX stereo { WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0 };

    BYTE* bytes() { return reinterpret_cast<BYTE*> (&init); }

    HRESULT lock (const WAVEFORMATEX& audio, UINT32 blockFrames = frames, UINT32 inputs = 1)
    {
        ComPtr<IAudioMediaType> format;
        require (SUCCEEDED (CreateAudioMediaType (&audio, sizeof (audio), &format)));
        APO_CONNECTION_DESCRIPTOR connection { APO_CONNECTION_BUFFER_TYPE_EXTERNAL, reinterpret_cast<UINT_PTR> (data.data()),
                                               blockFrames, format.Get(), APO_CONNECTION_DESCRIPTOR_SIGNATURE };
        auto* descriptor = &connection;
        return configuration->LockForProcess (inputs, &descriptor, 1, &descriptor);
    }

    APOInitSystemEffects3 init {};
    ComPtr<IAudioProcessingObject> object;
    ComPtr<IAudioProcessingObjectConfiguration> configuration;
    ComPtr<IAudioProcessingObjectRT> capture;
    std::array<float, frames * 2> data {};
};

TRACELOGGING_DEFINE_PROVIDER (testClient, "VstConnector.TestClient",
    (0xb4db42cb, 0x7780, 0x47c6, 0x95, 0x44, 0x51, 0x75, 0xa4, 0x7f, 0xe5, 0xd9));

void checkContinuous (HMODULE module, PCWSTR diagnostic, bool legacy)
{
    const auto getClass = std::bit_cast<decltype (&DllGetClassObject)> (GetProcAddress (module, "DllGetClassObject"));
    ComPtr<IClassFactory> factory;
    require (getClass && SUCCEEDED (getClass (apo::streamClass, IID_PPV_ARGS (&factory))));
    const auto devices = wrl::Make<Devices>();
    devices->flow = eRender;
    devices->id = L"synthetic-output";
    GUID id {}, other {};
    require (SUCCEEDED (CoCreateGuid (&id)) && SUCCEEDED (CoCreateGuid (&other)));
    if (diagnostic) require (SUCCEEDED (CLSIDFromString (diagnostic, &id)));
    Stream target (*factory.Get(), apo::streamClass), control (*factory.Get(), apo::streamClass);
    auto previous = id;
    require (! EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_SET_ID, &previous));
    require (SUCCEEDED (target.initialize (*devices.Get(), legacy)));
    require (! EventActivityIdControl (EVENT_ACTIVITY_CTRL_SET_ID, &other));
    require (SUCCEEDED (control.initialize (*devices.Get(), legacy && ! diagnostic)));
    require (! EventActivityIdControl (EVENT_ACTIVITY_CTRL_SET_ID, &previous));
    target.lock();
    control.lock();
    if (diagnostic)
    {
        target.unlock();
        control.unlock();
        return;
    }
    apo::SessionPlace place;
    require (apo::streamPlace (place, id, true));
    apo::Handle mapping (OpenFileMappingW (FILE_MAP_READ, FALSE, apo::SessionNames (place.name, 0).block));
    require (mapping != nullptr);
    apo::View view (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_READ, 0, 0, sizeof (apo::Exchange))));
    require (view && view->left && ! TraceLoggingRegister (testClient));
    for (int i = 0; i < 400 && view->left; ++i)
    {
        target.expectUnprocessed (0.001f, 0.001f);
        TraceLoggingWriteActivity (testClient, "IAudioRenderClient::GetBuffer", &id, nullptr);
        TraceLoggingWriteActivity (testClient, "IAudioRenderClient::ReleaseBuffer", &id, nullptr);
        Sleep (20);
    }
    TraceLoggingUnregister (testClient);
    require (! view->left);
    // A distinct first block makes the one-block delay unambiguous even with alternating polarity.
    float level = 0.00075f;
    control.expectUnprocessed (level, level);
    target.expectSilence (level);
    unsigned stages {};
    for (int i = 0; i < 180; ++i)
    {
        Sleep (10);
        for (int j = 0; j < 100 && view->state != apo::Exchange::State::output; ++j) Sleep (1);
        require (view->state == apo::Exchange::State::output);
        const auto next = i % 2 == 0 ? -0.001f : 0.001f;
        control.expectUnprocessed (next, next);
        const auto gain = view->stereo[0][0] / level;
        require (gain == 0.25f || gain == 0.5f || gain == 1.0f);
        stages |= gain == 1.0f ? 4u : gain == 0.5f ? 2u : 1u;
        target.expectUnprocessed (next, level * gain);
        level = next;
    }
    require (! view->lost && stages == 7);
    // Simulate a host that misses one deadline on the second stream, then replies late.
    require (apo::streamPlace (place, other, true));
    apo::Handle lateMap (OpenFileMappingW (FILE_MAP_WRITE, FALSE, apo::SessionNames (place.name, 0).block));
    require (lateMap != nullptr);
    apo::View late (static_cast<apo::Exchange*> (MapViewOfFile (lateMap.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
    apo::BlockFormat format;
    require (late && late->left && apo::attach (*late, devices->id, format));
    control.expectSilence (level);
    require (late->state == apo::Exchange::State::input);
    control.expectUnprocessed (-level, -level);
    require (late->lost == 1);
    late->state = apo::Exchange::State::output;
    control.expectSilence (-level);
    require (late->state == apo::Exchange::State::input && late->stereo[0][0] == -level);
    late->state = apo::Exchange::State::output;
    control.expectUnprocessed (level, -level);
    late->left = 1;
    control.expectUnprocessed (-level, -level);
    require (late->lost == 1);
    control.unlock();
    target.unlock();
}

void checkProfileStream (HMODULE module, PCWSTR key)
{
    using namespace apo::probe;
    const auto getClass = std::bit_cast<decltype (&DllGetClassObject)> (GetProcAddress (module, "DllGetClassObject"));
    ComPtr<IClassFactory> factory;
    require (getClass && SUCCEEDED (getClass (classId, IID_PPV_ARGS (&factory))));
    const auto devices = wrl::Make<Devices>();
    require (devices != nullptr);
    devices->flow = eRender;
    devices->id = L"synthetic-output";
    GUID id {};
    require (SUCCEEDED (CLSIDFromString (key, &id)) && id != GUID_NULL);
    apo::SessionPlace place;
    require (streamName (place.name, id, true));
    const std::wstring prefix (place.name);
    apo::Handle ready (OpenEventW (EVENT_MODIFY_STATE, FALSE, (prefix + L"-ready").c_str()));
    apo::Handle step (OpenEventW (SYNCHRONIZE, FALSE, (prefix + L"-step").c_str()));
    const PulseName name (GetCurrentProcessId());
    require (ready && step && name.text[0] == L'L');
    apo::Handle mapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (GainPulse), name.text));
    require (mapping && GetLastError() != ERROR_ALREADY_EXISTS);
    auto* view = MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (GainPulse));
    require (view != nullptr);
    auto* pulse = new (view) GainPulse {};
    pulse->key = id;
    pulse->vst = true;
    require (SUCCEEDED (CoCreateGuid (&pulse->reference)));
    Stream target (*factory.Get(), classId), control (*factory.Get(), classId);
    auto previous = id;
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_SET_ID, &previous) == ERROR_SUCCESS);
    require (SUCCEEDED (target.initialize (*devices.Get())));
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_SET_ID, &pulse->reference) == ERROR_SUCCESS);
    require (SUCCEEDED (control.initialize (*devices.Get())));
    require (EventActivityIdControl (EVENT_ACTIVITY_CTRL_SET_ID, &previous) == ERROR_SUCCESS);
    target.lock();
    control.lock();
    target.expectUnprocessed (0.001f, 0.001f);
    require (SetEvent (ready.get()) && WaitForSingleObject (step.get(), 4000) == WAIT_OBJECT_0);
    pulse->start = GetTickCount64();
    float level = 0.001f;
    target.expectSilence (level);
    for (int i = 0; i < 128; ++i)
    {
        control.expectUnprocessed (level, level);
        require (WaitForSingleObject (step.get(), 4000) == WAIT_OBJECT_0);
        target.expectUnprocessed (-level, level * 0.25f);
        level = -level;
    }
    // No answer to request 129: this and all later calls must pass the current packet.
    target.expectUnprocessed (0.002f, 0.002f);
    target.expectUnprocessed (-0.001f, -0.001f);
    control.expectUnprocessed (0.001f, 0.001f);
    require (pulse->applies (id, GetTickCount64()));
    control.unlock();
    target.unlock();
    require (UnmapViewOfFile (view) != FALSE);
}

/** The host process does what it is asked to do and says when it is done. */
class Host
{
public:
    explicit Host (const std::wstring& prefix)
        : name (prefix + captureTest::microphone),
          next (OpenEventW (EVENT_MODIFY_STATE, FALSE, (prefix + L"next").c_str())), done (OpenEventW (SYNCHRONIZE, FALSE, (prefix + L"done").c_str()))
    {
        require (next && done);
    }

    /** Alternately starts and stops the processing. */
    void change() const
    {
        require (SetEvent (next.get()) != FALSE && WaitForSingleObject (done.get(), 20000) == WAIT_OBJECT_0);
    }

    apo::View open (int slot = 0) const
    {
        const apo::Handle mapping (OpenFileMappingW (FILE_MAP_WRITE, FALSE, apo::SessionNames (name.c_str(), slot).block));
        return mapping ? apo::View (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange)))) : nullptr;
    }

    /** The peer waits between two callbacks, never within one. */
    void waitForReply() const
    {
        // The host may still have been holding the first name when the stream was replaced.
        auto exchange = open();
        if (exchange == nullptr)
            exchange = open (1);
        require (exchange != nullptr);
        waitUntil ([&] { return exchange->state.load() == apo::Exchange::State::output; });
    }

private:
    const std::wstring name;
    const apo::Handle next, done;
};

/** Every stream has its own levels, so that a sample of another one cannot pass unnoticed. */
constexpr float levelFor (int cycle, int packet)
{
    return static_cast<float> (packet + 1) / 64.0f + static_cast<float> (cycle) / 1000.0f;
}

/** A new stream is silent for a second, because the host may only just be connecting. */
void checkSilentStart (Stream& stream, int cycle)
{
    constexpr auto patience = static_cast<int> (captureTest::format.sampleRate / captureTest::format.maxFrames);
    for (int n = 0; n < patience; ++n)
        stream.expectSilence (levelFor (cycle, 0));
}

void checkMicrophoneItself (Stream& stream, int cycle)
{
    stream.process (levelFor (cycle, 0)); // fades in
    stream.expectUnprocessed (levelFor (cycle, 1), levelFor (cycle, 0));
    stream.expectUnprocessed (levelFor (cycle, 2), levelFor (cycle, 1));
}

/** The host joins a running stream. Afterwards the previous packet had levelFor (cycle, 0). */
void waitForHost (Stream& stream, const Host& host, int cycle)
{
    waitUntil ([&]
    {
        Sleep (5);
        return stream.isReply (levelFor (cycle, 0), levelFor (cycle, 0));
    });
    host.waitForReply();
}

void exchangePackets (Stream& stream, const Host& host, int cycle)
{
    const auto level = [cycle] (int n) { return levelFor (cycle, n); };

    for (int n = 1; n < captureTest::fullPackets; ++n)
    {
        if (n == 8)
        {
            stream.reset();
            stream.expectSilence (level (n));
        }
        else
            stream.expectReply (level (n), level (n - 1));
        host.waitForReply();
    }

    // Whatever the lengths, every frame comes back exactly one full packet later.
    auto next = captureTest::fullPackets;
    std::vector<float> timeline (captureTest::format.maxFrames, level (next - 1));
    size_t position = 0;
    for (const auto length : captureTest::packetLengths)
    {
        stream.expectReply (level (next), std::span (timeline).subspan (position, length));
        timeline.insert (timeline.end(), length, level (next++));
        position += length;
        host.waitForReply();
    }
}

/** A refused lock is an error of LockForProcess, leaves nothing behind and can be repeated. */
void checkLocking (Stream& stream, const Host& host)
{
    const auto isUnlocked = [&]
    {
        return imagePages().locked == 0 && instancePages (stream.address()).locked == 0 && lockedViews() == 0 && ! host.open();
    };

    setMinimumWorkingSet (20 * 4096); // the smallest that Windows accepts
    require (isUnlocked());
    require (stream.tryLock() == HRESULT_FROM_WIN32 (ERROR_WORKING_SET_QUOTA));
    require (isUnlocked());
    setMinimumWorkingSet (enoughToLock);

    stream.lock();
    require (EmptyWorkingSet (GetCurrentProcess()) != FALSE); // removes everything that is not locked
    require (imagePages().allLocked() && instancePages (stream.address()).allLocked() && lockedViews() == 1);
    stream.unlock();
    require (isUnlocked());
}

/** While Windows replaces a stream both may exist. One more than there are names must not take over or fail. */
void checkManyStreams (IClassFactory& factory, Devices& devices, const Host& host)
{
    std::array<std::unique_ptr<Stream>, apo::sessionSlots + 1> streams;
    for (auto& stream : streams)
    {
        stream = std::make_unique<Stream> (factory);
        require (SUCCEEDED (stream->initialize (devices)));
        stream->lock();
        require (stream->latency() == (&stream == &streams.back() ? 0 : 100000));
    }
    const auto first = host.open (0), second = host.open (1);
    require (first && second && first->session != second->session && first->closed.load() == 0);
    require (streams.back()->process (0.5f) == static_cast<UINT32> (devices.flow == eCapture ? BUFFER_SILENT : BUFFER_VALID));
    streams.front()->unlock();
    require (first->closed.load() == 1 && second->closed.load() == 0 && ! host.open (0));
    require (imagePages().allLocked()); // still in use
}

void run (HMODULE module, const std::wstring& prefix, int cycles)
{
    const auto getClass = std::bit_cast<decltype (&DllGetClassObject)> (GetProcAddress (module, "DllGetClassObject"));
    ComPtr<IClassFactory> factory;
    require (getClass && getClass (CLSID_NULL, IID_PPV_ARGS (&factory)) == CLASS_E_CLASSNOTAVAILABLE);
    require (SUCCEEDED (getClass (testClass, IID_PPV_ARGS (&factory))));
    const auto devices = wrl::Make<Devices>();
    require (devices != nullptr);

    const Host host (prefix);
    require (checkPassthrough (*factory.Get(), *devices.Get(), AUDIO_SIGNALPROCESSINGMODE_DEFAULT)); // no place can be found
    require (SetEnvironmentVariableW (captureTest::prefixVariable, prefix.c_str()) != FALSE);
    checkWithoutSession (*factory.Get(), *devices.Get());
    checkAggregation (*factory.Get());
    devices->flow = eRender;
    checkManyStreams (*factory.Get(), *devices.Get(), host);
    devices->flow = eCapture;
    checkManyStreams (*factory.Get(), *devices.Get(), host);
    captureTest::Resources afterFirst;

    for (int cycle = 0; cycle < cycles; ++cycle)
    {
        Stream stream (*factory.Get());
        if (cycle == 0)
            stream.checkInvalidInitialization (*devices.Get());
        require (SUCCEEDED (stream.initialize (*devices.Get())));
        if (cycle == 0)
        {
            stream.checkInitialized (*devices.Get());
            stream.checkUnsupportedFormats();
            stream.checkUnprocessedFormats();
            checkLocking (stream, host);
        }

        stream.lock();
        require (stream.latency() == 100000);
        if (cycle == 0)
        {
            checkSilentStart (stream, cycle);
            checkMicrophoneItself (stream, cycle);
        }

        host.change();
        waitForHost (stream, host, cycle);
        exchangePackets (stream, host, cycle);

        // Windows opens the device anew: the host follows by itself.
        stream.unlock();
        stream.lock();
        waitForHost (stream, host, cycle);

        // The last reply of a host that has stopped must not be heard: the microphone comes back at once.
        host.change();
        checkMicrophoneItself (stream, cycle);
        stream.unlock();
        require (! host.open());

        const auto resources = captureTest::Resources::count();
        if (cycle == 0)
            afterFirst = resources;
        if (cycle == cycles - 1)
            require (! resources.leakedSince (afterFirst, cycle));
    }

    require (imagePages().locked == 0);
}

} // namespace

/** CapturePeer <prefix of the session names> <cycles> */
int wmain (int argc, wchar_t** argv)
{
    if (argc != 3)
        return 1;
    const bool profile = wcscmp (argv[1], L"--stream-profile") == 0;
    const bool probe = profile || wcscmp (argv[1], L"--stream-probe") == 0;

    try
    {
        if (! profile) setMinimumWorkingSet (enoughToLock);
        const bool diagnostic = ! wcscmp (argv[1], L"--diagnostic");
        const bool continuous = diagnostic || ! wcscmp (argv[1], L"--continuous");
        const auto dll = continuous ? STREAM_DLL : probe ? STREAM_PROBE_DLL : TEST_APO_DLL;
        const auto module = LoadLibraryExW (dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        require (module != nullptr);
        if (continuous)
            checkContinuous (module, diagnostic ? argv[2] : nullptr, diagnostic || ! wcscmp (argv[2], L"legacy"));
        else if (profile)
            checkProfileStream (module, argv[2]);
        else if (probe)
            checkStreamProbe (module, argv[2]);
        else
            run (module, argv[1], _wtoi (argv[2]));
        const auto canUnload = std::bit_cast<decltype (&DllCanUnloadNow)> (GetProcAddress (module, "DllCanUnloadNow"));
        require (canUnload && canUnload() == S_OK);
        require (FreeLibrary (module) != FALSE && GetModuleHandleW (dll) == nullptr);
    }
    catch (const FailedCheck& failed)
    {
        return failed.line;
    }

    return 0;
}
