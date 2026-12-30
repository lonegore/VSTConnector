#pragma once

#include <array>
#include <cstdint>

namespace sar
{
// One budget per isolated process. A successful launch alone must not reset a crash loop.
struct ProfileRecovery
{
    static constexpr std::array<unsigned, 3> delayMs { 2000, 5000, 30000 };
    unsigned attempts = 0, recovered = 0;
    std::uint64_t due = 0, healthySince = 0;
    int lastError = 0;
    bool awaitingHeartbeat = false;

    void failed (int code, std::uint64_t now)
    {
        lastError = code;
        awaitingHeartbeat = false;
        healthySince = due = 0;
        if ((code == -1 || code == -7 || code == -8) && attempts < delayMs.size())
            due = now + delayMs[attempts];
    }

    bool restart (std::uint64_t now, bool allowed)
    {
        if (! allowed || ! due || now < due) return false;
        ++attempts;
        awaitingHeartbeat = true;
        due = 0;
        return true;
    }

    void healthy (std::uint64_t now)
    {
        if (awaitingHeartbeat)
        {
            awaitingHeartbeat = false;
            ++recovered;
        }
        if (! healthySince) healthySince = now;
        if (now - healthySince >= 60000) attempts = 0;
    }
};
}
