#pragma once

#include "SarSession.h"

#include <atomic>
#include <exception>
#include <thread>

namespace sar
{
constexpr size_t changingPair = 3;

// Windows may briefly republish a recording endpoint before removing it again.
struct EndpointReadiness
{
    unsigned long long since = 0;
    bool tracking = false;

    bool ready(bool bothActive, unsigned long long nowMs)
    {
        if (!tracking)
            since = nowMs;
        tracking = bothActive;
        return tracking && nowMs - since >= 500;
    }
};

// Only Activate can raise this, before opening the gate or sending any pattern.
struct InvalidatedActivation : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

template <class Attempt, class Pause>
void verifyRestored(Attempt attempt, Pause pause)
{
    for (unsigned retries = 0;; ++retries)
    {
        try
        {
            attempt();
            return;
        }
        catch (const InvalidatedActivation& error)
        {
            if (retries == 4)
                throw;
            pause(error.what(), 100u << retries);
        }
    }
}

// Ordinary tests require every gate. On reconnect the fourth client may come and go,
// but may never transfer alone after the other six have stopped.
struct TransferGates
{
    bool reconnect, group, fourth = false;

    void include(size_t index, bool enabled)
    {
        if (reconnect && index == changingPair)
            fourth = enabled;
        else
            group &= enabled;
    }

    bool allows(size_t index) const { return group && (!reconnect || index != changingPair || fourth); }
};

struct ReconnectEvents
{
    Handle remove, restore;

    ReconnectEvents(const std::wstring& prefix, bool host)
    {
        if (prefix.empty())
            throw std::runtime_error("Reconnect requires a supervisor");
        const auto event = [host](const std::wstring& name)
        {
            Handle h(host ? CreateEventW(nullptr, TRUE, FALSE, name.c_str())
                          : OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str()));
            if (!h || (host && GetLastError() == ERROR_ALREADY_EXISTS))
                throw std::runtime_error("Missing or duplicate SAR reconnect event");
            return h;
        };
        remove = event(prefix + L"Remove4");
        restore = event(prefix + L"Restore4");
    }
};

// Only the clock thread can hand the cable to the worker, between two complete wakes.
// The worker may block closing the old control and publishing a new pair.
struct Reconnect
{
    enum Phase
    {
        initial,
        requested,
        detached,
        restored,
        failed
    };
    std::atomic<Phase> phase{initial};
    std::exception_ptr error;

    bool connected()
    {
        const auto state = phase.load();
        if (state == failed)
            std::rethrow_exception(error);
        if (state == requested)
            phase = detached;
        return state == initial || state == restored;
    }

    template <class Cable, class Create>
    std::jthread start(const ReconnectEvents& events, std::unique_ptr<Cable>& cable, Create create)
    {
        const auto work = [this, &events, &cable, create](std::stop_token stop)
        {
            const auto wait = [&](const Handle& event)
            {
                while (!stop.stop_requested())
                {
                    const auto status = WaitForSingleObject(event.get(), 10);
                    if (status == WAIT_OBJECT_0)
                        return !stop.stop_requested();
                    if (status != WAIT_TIMEOUT)
                        throw std::runtime_error("Cannot wait for SAR reconnect command");
                }
                return false;
            };
            try
            {
                if (!wait(events.remove))
                    return;
                phase = requested;
                while (phase != detached)
                {
                    if (stop.stop_requested())
                        return;
                    Sleep(1);
                }
                cable.reset();
                if (!wait(events.restore))
                    return;
                cable = create();
                phase = restored;
            }
            catch (...)
            {
                error = std::current_exception();
                phase = failed;
            }
        };
        return std::jthread(work);
    }
};
} // namespace sar
