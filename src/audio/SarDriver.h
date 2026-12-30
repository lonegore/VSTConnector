#pragma once

#include "audio/SarEndpoints.h"
#include "audio/CableFormat.h"
#include "audio/SarHandle.h"
#include "audio/SarPair.h"

#include <cfgmgr32.h>
#include <timeapi.h>
#include <system_error>
#include <vector>

namespace sar
{
// SAR 0.14.0, appendix A. The period in the request is in bytes per channel.
constexpr DWORD setLayout = 0x0022C007, createEndpoint = 0x0022C00B, waitEvents = 0x0022C00C;
struct Layout
{
    Word size = audioBytes, period = periodFrames * sampleBytes, sampleRate = rate, sampleSize = sampleBytes,
         minimumPeriods = 2;
};
struct Mapping
{
    Section* address;
    Word size, registerBase;
};
struct Notification
{
    HANDLE event;
    Word generation, index;
};
static_assert (sizeof (Layout) == 20 && sizeof (Mapping) == 16);
static_assert (sizeof (Notification) == 16 && offsetof (Notification, generation) == 8);

[[noreturn]] inline void fail (const char* operation)
{
    throw std::system_error (static_cast<int> (GetLastError()), std::system_category(), operation);
}

inline std::wstring controlPath()
{
    GUID control { 0xc16e8d6c, 0xc4cc, 0x4c76, { 0xb1, 0x1c, 0x79, 0xb8, 0x41, 0x4e, 0xa9, 0x68 } };
    ULONG length = 0;
    constexpr ULONG present = CM_GET_DEVICE_INTERFACE_LIST_PRESENT;
    if (CM_Get_Device_Interface_List_SizeW (&length, &control, nullptr, present) != CR_SUCCESS || length < 2)
        return {};
    std::vector<wchar_t> paths (length);
    if (CM_Get_Device_Interface_ListW (&control, nullptr, paths.data(), length, present) != CR_SUCCESS)
        return {};
    const auto end = std::find (paths.begin(), paths.end(), L'\0');
    if (end == paths.begin() || paths.end() - end < 2 || end[1] != L'\0')
        return {};
    return paths.data();
}

inline Handle openControl (const std::wstring& path = controlPath())
{
    if (path.empty())
        throw std::runtime_error ("SAR control interface unavailable");
    const auto h = CreateFileW (path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        fail ("Open SAR control interface");
    return Handle (h);
}

inline Handle makeEvent()
{
    Handle event (CreateEventW (nullptr, TRUE, FALSE, nullptr));
    if (! event)
        fail ("CreateEvent");
    return event;
}

inline void request (HANDLE device, DWORD code, void* input, DWORD length, Mapping* mapping = nullptr)
{
    auto done = makeEvent();
    OVERLAPPED op {};
    op.hEvent = done.get();
    DWORD bytes = 0;
    const DWORD expected = mapping ? sizeof (Mapping) : 0;
    if (! DeviceIoControl (device, code, input, length, mapping, expected, &bytes, &op)
        && (GetLastError() != ERROR_IO_PENDING || ! GetOverlappedResult (device, &op, &bytes, TRUE)))
        fail (mapping ? "SAR set layout" : "SAR create endpoint");
    if (bytes != expected)
        throw std::runtime_error ("Unexpected SAR response length");
}

inline Section& createPlayback (HANDLE device, Endpoint playback, Format format = {})
{
    if (! FormatRange { format, format }.valid() || playback.channelCount != format.count)
        throw std::invalid_argument ("Unsupported SAR format");
    // The driver uses this value for the minimum ring size and position accuracy.
    Layout layout { audioBytes, ((format.hz + 999) / 1000) * format.bytes(), format.hz, format.bytes() };
    Mapping mapping {};
    request (device, setLayout, &layout, sizeof (layout), &mapping);
    if (! mapping.address || mapping.registerBase != audioBytes || mapping.size != audioBytes + cell
        || reinterpret_cast<std::uintptr_t> (mapping.address) % alignof (Section) != 0)
        throw std::runtime_error ("Unexpected SAR shared section");
    request (device, createEndpoint, &playback, sizeof (Endpoint));
    return *mapping.address;
}

inline Section& createPair (HANDLE device, Endpoints endpoints, Format format = {})
{
    if (endpoints.recording.channelCount != format.count)
        throw std::invalid_argument ("Unsupported SAR format");
    auto& section = createPlayback (device, endpoints.playback, format);
    request (device, createEndpoint, &endpoints.recording, sizeof (Endpoint));
    return section;
}

// One outstanding wait. A zero-byte completion only wakes us to collect the actual events.
class Events
{
public:
    explicit Events (HANDLE control) : device (control) {}
    ~Events()
    {
        if (pending)
        {
            CancelIoEx (device, &op);
            DWORD bytes = 0;
            if (GetOverlappedResult (device, &op, &bytes, TRUE))
                collect (bytes);
        }
    }

    void poll()
    {
        for (int batch = 0; batch < 4; ++batch)
        {
            DWORD bytes = 0;
            if (pending)
            {
                if (! GetOverlappedResult (device, &op, &bytes, FALSE))
                {
                    if (GetLastError() == ERROR_IO_INCOMPLETE)
                        return;
                    pending = false;
                    fail ("SAR event completion");
                }
                pending = false;
            }
            else
            {
                op = {};
                op.hEvent = ready.get();
                if (! DeviceIoControl (device, waitEvents, nullptr, 0, records, sizeof (records), &bytes, &op))
                {
                    if (GetLastError() != ERROR_IO_PENDING)
                        fail ("SAR wait for events");
                    pending = true;
                    return;
                }
            }
            collect (bytes);
            if (bytes > sizeof (records) || bytes % sizeof (Notification) != 0)
                throw std::runtime_error ("Invalid SAR event batch");
        }
    }

    void signal (Word index, Update update) const
    {
        if (handles[index] && update.matches (generations[index]) && ! SetEvent (handles[index].get()))
            fail ("Signal SAR client");
    }

private:
    void collect (DWORD bytes) noexcept
    {
        for (size_t i = 0; i < std::min (bytes / sizeof (Notification), std::size (records)); ++i)
        {
            const auto& record = records[i];
            Handle event (record.event);
            if (record.index < 2)
            {
                handles[record.index] = std::move (event);
                generations[record.index] = record.generation;
            }
        }
    }

    HANDLE device;
    Handle ready = makeEvent(), handles[2];
    Word generations[2] {};
    Notification records[32] {};
    OVERLAPPED op {};
    bool pending = false;
};

struct TimerResolution
{
    TimerResolution()
    {
        if (timeBeginPeriod (1) != TIMERR_NOERROR)
            throw std::runtime_error ("Cannot request 1 ms timer resolution");
    }
    ~TimerResolution() { timeEndPeriod (1); }
};
}
