#pragma once

#include "apo/CaptureSession.h"

#include <audioengineextensionapo.h>

namespace apo
{

/** Windows Audio keeps a component that it has loaded once and never looks for a newer file of the same class. So the
    last six bytes belong to one build of the DLL: the setup takes them from its contents. */
inline constexpr CLSID captureClass { 0x564dcb87, 0xcd1f, 0x4ac3, { 0xa0, 0x40, 0, 0, 0, 0, 0, 0 } };
inline constexpr int buildBytes = 6;

inline bool isCaptureClass (REFCLSID id) noexcept
{
    return std::memcmp (&id, &captureClass, sizeof (CLSID) - buildBytes) == 0;
}

// A user-defined VST chain has no single Windows effect type.
inline constexpr GUID chainEffect { 0xa19d40d7, 0x1686, 0x4636, { 0xb2, 0xbf, 0x94, 0x2c, 0x0e, 0x54, 0xa8, 0xd6 } };

/** Where to offer the sound of an endpoint. S_FALSE: the user has not enabled it, so its sound passes through.
    CaptureRoute.cpp asks the registry, the test DLL has an implementation of its own. */
HRESULT findSessionPlace (PCWSTR endpointId, SessionPlace& place) noexcept;

} // namespace apo
