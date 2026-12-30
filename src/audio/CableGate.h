#pragma once

#include "audio/CableEngine.h"

#include <chrono>

/** Recheck the six Windows defaults before a pair can pass samples. Only the manager calls check(). */
struct CableGate
{
    using State = CableEngine::State;
    using Time = std::chrono::steady_clock::time_point;
    std::atomic<State> state { State::starting };
    std::atomic<unsigned> checked { 0 };
    std::optional<Time> since;

    // Closing a control handle starts asynchronous removal. Reusing the IDs too early
    // can attach a client to the old Windows endpoint as it disappears.
    enum class Removal { waiting, complete, timedOut };
    static bool absent (const sar::Endpoints& ids, const juce::StringArray& active, bool valid)
    {
        return valid && ! active.contains (juce::String (ids.playback.id), true)
                     && ! active.contains (juce::String (ids.recording.id), true);
    }

    static Removal removal (const sar::Endpoints& ids, const juce::StringArray& active, bool valid, Time now, Time deadline)
    {
        if (absent (ids, active, valid))
            return Removal::complete;
        return now < deadline ? Removal::waiting : Removal::timedOut;
    }

    bool check (const sar::Endpoints& ids, const juce::StringArray& active, const juce::StringArray& defaults,
                unsigned version, bool valid, Time now)
    {
        const juce::String out (ids.playback.id), in (ids.recording.id);
        const auto count = [&] (const juce::String& id)
        {
            return std::count_if (active.begin(), active.end(), [&] (const auto& device) { return device.equalsIgnoreCase (id); });
        };
        const auto outputs = count (out), inputs = count (in);
        const bool output = defaults.contains (out, true), input = defaults.contains (in, true);
        State next = State::starting;
        if (! valid || outputs > 1 || inputs > 1)
            next = State::blocked;
        else if (output || input)
            next = output && input ? State::defaultBoth : output ? State::defaultOutput : State::defaultInput;
        if (next != State::starting || ! outputs || ! inputs)
            since.reset();
        else if (! since)
            since = now;
        else if (now - *since >= std::chrono::milliseconds (500))
            next = State::ready;
        auto old = state.load();
        if (old != State::failed && state.compare_exchange_strong (old, next))
            checked = version;
        // The Windows callback requests another scan when an endpoint appears or a default changes.
        return next == State::starting && since.has_value();
    }

    bool allows (unsigned version) const noexcept { return checked == version && state == State::ready; }
};
