#pragma once

#include "apo/CaptureSession.h"

#include <array>
#include <string>

/** What the test host and the test peer agree on. None of this is a way to reach Windows Audio. */
namespace captureTest
{

inline constexpr auto microphone = L"VstcTestMicrophone";
inline constexpr apo::BlockFormat format { 480, 2, 48000 };

/** Set by the peer in its own process, read by the test DLL: how the names of the sessions begin. */
inline constexpr auto prefixVariable = L"VSTC_TEST_CAPTURE_PREFIX";

/** In each session the peer sends full packets, then these lengths, then checks a late reply. The last length
    lets full packets follow again. */
inline constexpr int fullPackets = 16;
inline constexpr std::array<unsigned, 11> packetLengths { 1, 479, 240, 37, 480, 480, 3, 160, 160, 441, format.maxFrames };

/** Everything a session could leave behind in a process. */
struct Resources
{
    int handles = 0;
    int mappedViews = 0;

    static Resources count() noexcept
    {
        Resources result;
        DWORD handles = 0;
        GetProcessHandleCount (GetCurrentProcess(), &handles);
        result.handles = static_cast<int> (handles);
        MEMORY_BASIC_INFORMATION region {};
        for (const char* address = nullptr; VirtualQuery (address, &region, sizeof (region)) != 0;
             address = static_cast<const char*> (region.BaseAddress) + region.RegionSize)
            if (region.Type == MEM_MAPPED && region.BaseAddress == region.AllocationBase)
                ++result.mappedViews;
        return result;
    }

    /** Compare the first and the last of several cycles, counted at the same point. A leak grows with every
        cycle; the margin of half a handle per cycle is for what Windows and the plugins open on their own. */
    bool leakedSince (const Resources& before, int cycles) const noexcept
    {
        return 2 * (handles - before.handles) > cycles || 2 * (mappedViews - before.mappedViews) > cycles;
    }
};

} // namespace captureTest
