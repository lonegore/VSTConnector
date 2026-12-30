#pragma once

#include <windows.h>
#include <psapi.h>

struct ProcessorUsage
{
    double cpu = -1, residentMiB = -1;
    unsigned pid = 0;
};

// Sample on the control thread. CPU is expressed in units of one logical core.
class UsageSampler
{
public:
    ProcessorUsage read (HANDLE handle, bool thread = false)
    {
        const auto now = GetTickCount64();
        if (! handle)
        {
            *this = {};
            return {};
        }
        if (last && now - last < 1000 && previous == handle) return usage;
        FILETIME created {}, exited {}, kernel {}, user {};
        const auto ok = thread ? GetThreadTimes (handle, &created, &exited, &kernel, &user)
                               : GetProcessTimes (handle, &created, &exited, &kernel, &user);
        const auto ticks = [] (FILETIME t) { return (ULONGLONG (t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        const auto total = ticks (kernel) + ticks (user);
        usage = {};
        if (ok && last && previous == handle && birth == ticks (created) && total >= prior && now > last)
            usage.cpu = static_cast<double> (total - prior) / (100.0 * static_cast<double> (now - last));
        last = ok ? now : 0;
        prior = total;
        previous = handle;
        birth = ticks (created);
        if (! thread)
        {
            usage.pid = GetProcessId (handle);
            PROCESS_MEMORY_COUNTERS counters {};
            if (GetProcessMemoryInfo (handle, &counters, sizeof (counters)))
                usage.residentMiB = static_cast<double> (counters.WorkingSetSize) / 1048576.0;
        }
        return usage;
    }

private:
    ProcessorUsage usage;
    HANDLE previous = nullptr;
    ULONGLONG birth = 0, prior = 0, last = 0;
};
