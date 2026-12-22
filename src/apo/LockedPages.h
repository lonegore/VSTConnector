#pragma once

#include <windows.h>

namespace apo
{

/** Keeps memory in RAM, so that the audio callback can use it without a page fault. Never call this within
    the callback. Windows locks whole pages and does not count: two objects must not cover the same page. */
class LockedPages
{
public:
    LockedPages() = default;
    ~LockedPages() { unlock(); }
    LockedPages (const LockedPages&) = delete;
    LockedPages& operator= (const LockedPages&) = delete;

    /** Fails if the minimum working set of the process is too small. That limit belongs to the process owner. */
    HRESULT lock (void* start, size_t bytes) noexcept
    {
        unlock();
        if (! VirtualLock (start, bytes))
            return HRESULT_FROM_WIN32 (GetLastError());

        address = start;
        size = bytes;
        return S_OK;
    }

    void unlock() noexcept
    {
        if (address != nullptr)
            VirtualUnlock (address, size);
        address = nullptr;
    }

private:
    void* address = nullptr;
    size_t size = 0;
};

} // namespace apo
