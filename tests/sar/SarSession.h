#pragma once

#include "audio/SarHandle.h"

#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>

namespace sar
{
inline std::wstring sessionPrefix()
{
    wchar_t tag[64]{};
    const auto length = GetEnvironmentVariableW(L"VSTC_SAR_SESSION", tag, DWORD(std::size(tag)));
    if (length >= std::size(tag))
        throw std::runtime_error("Invalid SAR session");
    return length ? std::wstring(L"Local\\VstcSar") + tag : std::wstring{};
}

constexpr int partialExit = 3;

// A meter reports the maximum since the last read. Discard the interval containing
// the request, then require two consecutive zero readings after the probe has left.
struct MeterTail
{
    unsigned reads = 0, zeros = 0;
    bool silent(float peak)
    {
        zeros = reads && peak == 0 ? zeros + 1 : 0;
        ++reads;
        return zeros >= 2;
    }
};

struct ProbeGate
{
    Handle gate;
    explicit ProbeGate(const std::wstring& name)
        : gate(CreateMutexW(nullptr, FALSE, name.c_str()))
    {
        if (!gate || GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("Cannot create a unique probe gate");
    }

    bool enabled() const
    {
        // Only the probe holds the mutex across ticks. Windows releases it if the probe dies.
        const auto status = WaitForSingleObject(gate.get(), 0);
        if (status == WAIT_TIMEOUT)
            return true;
        if (status == WAIT_FAILED || !ReleaseMutex(gate.get()))
            throw std::runtime_error("Check probe gate failed");
        if (status == WAIT_ABANDONED)
            throw std::runtime_error("Probe terminated during transfer");
        return false;
    }
};

// Each startup order has its own pair of events. Keep servicing WASAPI while waiting for the peer.
struct SharedReady
{
    Handle mine, peer;

    SharedReady(const std::wstring& prefix, bool right, bool captureFirst)
    {
        if (prefix.empty())
            throw std::runtime_error("Shared processes require a supervisor");
        const auto key = prefix + (captureFirst ? L"CaptureFirst" : L"PlaybackFirst");
        mine.reset(OpenEventW(EVENT_MODIFY_STATE, FALSE, (key + (right ? L"Right" : L"Left")).c_str()));
        peer.reset(OpenEventW(SYNCHRONIZE, FALSE, (key + (right ? L"Left" : L"Right")).c_str()));
        if (!mine || !peer)
            throw std::runtime_error("Missing shared client events");
    }

    void announce() const
    {
        if (!SetEvent(mine.get()))
            throw std::runtime_error("Cannot signal shared client readiness");
    }

    bool ready() const
    {
        const auto status = WaitForSingleObject(peer.get(), 0);
        if (status == WAIT_FAILED)
            throw std::runtime_error("Cannot check shared client readiness");
        return status == WAIT_OBJECT_0;
    }
};

inline Handle openStop(const std::wstring& prefix)
{
    if (prefix.empty())
        throw std::runtime_error("Stress run requires a supervisor");
    Handle event(OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"Stop").c_str()));
    if (!event)
        throw std::runtime_error("Missing SAR stop event");
    return event;
}

inline bool stopRequested(const Handle& stop)
{
    if (!stop)
        return false;
    const auto result = WaitForSingleObject(stop.get(), 0);
    if (result != WAIT_TIMEOUT && result != WAIT_OBJECT_0)
        throw std::runtime_error("Cannot check SAR stop event");
    return result == WAIT_OBJECT_0;
}
} // namespace sar
