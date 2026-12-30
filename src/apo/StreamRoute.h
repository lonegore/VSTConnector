#pragma once

#include "apo/CaptureApo.h"

namespace apo
{
inline constexpr CLSID streamClass { 0x5987c55e, 0x9056, 0x4ab7, { 0xbb, 0xe7, 0, 0, 0, 0, 0, 0 } };
inline bool isStreamClass (REFCLSID id) noexcept
{
    return std::memcmp (&id, &streamClass, sizeof (CLSID) - buildBytes) == 0;
}

inline bool streamPlace (SessionPlace& place, const GUID& activity, bool local = false) noexcept
{
    wchar_t key[40] {};
    if (activity == GUID {} || ! StringFromGUID2 (activity, key, ARRAYSIZE (key))) return false;
    if (! local) StringCchCopyW (place.user, ARRAYSIZE (place.user), L"BA");
    return SUCCEEDED (StringCchPrintfW (place.name, ARRAYSIZE (place.name), L"%s\\VstcStreamSfx-v1-%s",
                                         local ? L"Local" : L"Global", key));
}
}
