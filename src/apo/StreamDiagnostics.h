#pragma once

#include <windows.h>
#include <evntprov.h>

namespace apo::diag
{
inline constexpr GUID provider { 0x561f9e84, 0x7d70, 0x419a, { 0x97, 0x6a, 0x7c, 0xa6, 0xaa, 0x05, 0x9e, 0x49 } };
enum Stage : USHORT { marker = 1, factory, create, initialize, session, memory, lock };
enum Route : DWORD { unknown, assigned, discovery, raw, capture, noActivity, noRoute };
struct Detail
{
    HRESULT result {};
    Route route {};
    DWORD rate {}, channels {}, frames {}, initBytes {};
};

// Activation only: no registration in DllMain and no tracing in APOProcess.
class Writer
{
public:
    Writer() noexcept { EventRegister (&provider, nullptr, nullptr, &handle); }
    ~Writer() { if (handle) EventUnregister (handle); }
    Writer (const Writer&) = delete;
    Writer& operator= (const Writer&) = delete;

    void send (Stage stage, REFGUID activity = {}, Detail detail = {}) const noexcept
    {
        if (! handle || ! EventProviderEnabled (handle, 4, 0)) return;
        EVENT_DESCRIPTOR event {};
        event.Id = stage;
        event.Level = 4;
        EVENT_DATA_DESCRIPTOR data {};
        EventDataDescCreate (&data, &detail, sizeof (detail));
        EventWriteTransfer (handle, &event, &activity, nullptr, 1, &data);
    }

private:
    REGHANDLE handle {};
};
}
