#pragma once

#include <windows.h>
#include <memory>

namespace sar
{
struct Close
{
    void operator() (HANDLE h) const noexcept { CloseHandle (h); }
};
using Handle = std::unique_ptr<void, Close>;
}
