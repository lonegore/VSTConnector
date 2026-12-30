#pragma once

#include "audio/SarEndpoints.h"
#include <juce_core/juce_core.h>
#include <array>
#include <chrono>
#include <vector>

// Manager thread only. A batch of cables may take over the same Windows role several times.
struct CableDefaults
{
    using Time = std::chrono::steady_clock::time_point;
    using Roles = std::array<juce::String, 6>; // render, capture; console, multimedia, communications
    struct Scan
    {
        Roles windows, sar;
        std::array<juce::StringArray, 2> active;
        juce::StringArray identities;
    };

    bool pending() const { return ! arrivals.empty(); }

    void opened (const sar::Endpoints& ids, const Scan& before, Time now)
    {
        if (! pending())
        {
            original = before.windows;
            unidentified = {};
        }
        for (size_t flow = 0; flow < 2; ++flow)
        {
            const juce::String id (flow == 0 ? ids.playback.id : ids.recording.id);
            if (id.isNotEmpty() && ! before.identities.contains (id, true))
                arrivals.push_back ({ id, flow, now + std::chrono::seconds (12) });
        }
    }

    void closed (const sar::Endpoints& ids)
    {
        std::erase_if (arrivals, [&] (const auto& a)
        {
            return a.id.equalsIgnoreCase (ids.playback.id) || a.id.equalsIgnoreCase (ids.recording.id);
        });
    }

    // Read again immediately before writing. A console change may also change multimedia.
    template <typename Read, typename Set>
    bool restore (const Scan& scan, Time now, Read read, Set set)
    {
        std::erase_if (arrivals, [now] (const auto& a) { return now >= a.until; });
        if (! pending())
            return false;
        for (auto& a : arrivals)
            if (scan.identities.contains (a.id, true))
                a.until = std::min (a.until, now + std::chrono::milliseconds (500));

        bool attempted = false;
        for (size_t i = 0; i < original.size(); ++i)
        {
            auto& target = original[i];
            const auto flow = i / 3;
            if (target.isEmpty() || target.equalsIgnoreCase (scan.windows[i]))
                continue;
            auto found = std::find_if (arrivals.begin(), arrivals.end(), [&] (const auto& a)
            {
                return a.flow == flow && a.id.equalsIgnoreCase (scan.sar[i]);
            });
            if (found == arrivals.end() && scan.sar[i].isEmpty())
            {
                // A new endpoint can appear before Windows has populated its SAR property.
                if (unidentified[i].isEmpty())
                    unidentified[i] = scan.windows[i];
                continue;
            }
            if (found == arrivals.end() || ! scan.active[flow].contains (target, true)
                || (unidentified[i].isNotEmpty() && ! unidentified[i].equalsIgnoreCase (scan.windows[i])))
            {
                // A different device was selected, or the original one disappeared.
                target.clear();
                continue;
            }
            if (found->tried[i % 3] || std::count_if (scan.identities.begin(), scan.identities.end(),
                    [&] (const auto& id) { return id.equalsIgnoreCase (found->id); }) != 1)
                continue;
            found->tried[i % 3] = true;
            if (i % 3 != 2)
            {
                const auto other = flow * 3 + (1 - i % 3);
                const auto linked = read (other);
                if (! target.equalsIgnoreCase (original[other])
                    || (! linked.equalsIgnoreCase (target) && ! linked.equalsIgnoreCase (scan.windows[i])))
                    continue;
            }
            if (! read (i).equalsIgnoreCase (scan.windows[i]))
                continue;
            set (i, target);
            attempted = true;
        }
        return attempted;
    }

private:
    struct Arrival
    {
        juce::String id;
        size_t flow;
        Time until;
        std::array<bool, 3> tried {};
    };
    Roles original, unidentified;
    std::vector<Arrival> arrivals;
};
