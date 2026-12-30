#pragma once

#include <windows.h>
#include <objbase.h>
#include <atomic>
#include <cwchar>

namespace apo::probe
{
inline constexpr CLSID classId { 0x43dcda4a, 0x50e0, 0x4ca8, { 0x89, 0x5c, 0xdd, 0xfc, 0xb9, 0x96, 0xfe, 0x7b } };
inline constexpr GUID provider { 0x68529743, 0xbf89, 0x468f, { 0xbd, 0x1f, 0xc3, 0x4c, 0x49, 0xcd, 0x4e, 0x01 } };
inline constexpr USHORT initialized = 1, missingActivity = 2;
inline constexpr USHORT factoryRequested = 3, createRequested = 4, initializeEntered = 5,
                        discoveryOnly = 6, rawStream = 7, captureStream = 8;

GUID currentActivity() noexcept;
void report (USHORT eventId, REFGUID activity = GUID {}) noexcept;

// The observer selects the mode before opening streams and publishes the key only once.
struct GainPulse
{
    std::atomic<bool> vst { false };
    GUID key {}, reference {};
    struct Meter
    {
        std::atomic<float> input { 0 }, output { 0 };
        std::atomic<unsigned> packets { 0 };
    } selected, control;
    std::atomic<ULONGLONG> start { 0 };
    static constexpr ULONGLONG durationMs = 1200;

    bool applies (REFGUID activity, ULONGLONG now) const noexcept
    {
        const auto issued = start.load (std::memory_order_acquire);
        return issued && now - issued < durationMs && activity != GUID {} && activity == key;
    }

    Meter* meter (REFGUID activity, ULONGLONG now) noexcept
    {
        const auto issued = start.load (std::memory_order_acquire);
        if (! issued || now - issued < 150 || now - issued >= durationMs - 150 || activity == GUID {})
            return nullptr;
        return activity == key ? &selected : activity == reference ? &control : nullptr;
    }
};
static_assert (std::atomic<float>::is_always_lock_free);
static_assert (std::atomic<ULONGLONG>::is_always_lock_free);

struct PulseName
{
    wchar_t text[80] {};
    explicit PulseName (DWORD host) noexcept
    {
        DWORD session {};
        if (ProcessIdToSessionId (host, &session))
            std::swprintf (text, 80, L"%ls\\VstcStreamTest-43dcda4a-%lu", session ? L"Local" : L"Global", host);
    }
};
GainPulse* openPulse() noexcept;

inline bool streamName (wchar_t (&name)[200], REFGUID activity, bool local = false) noexcept
{
    wchar_t key[40] {};
    return activity != GUID {} && StringFromGUID2 (activity, key, 40)
        && std::swprintf (name, 200, L"%ls\\VstcStreamVst-43dcda4a-%ls", local ? L"Local" : L"Global", key) > 0;
}
}
