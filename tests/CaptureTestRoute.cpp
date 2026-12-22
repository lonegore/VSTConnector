#include "CaptureTest.h"
#include "apo/CaptureApo.h"

/** Linked only into the test DLL: one made-up microphone, whose names stay within this Windows session. */
HRESULT apo::findSessionPlace (PCWSTR endpointId, SessionPlace& place) noexcept
{
    if (wcscmp (endpointId, captureTest::microphone) != 0)
        return S_FALSE;

    wchar_t prefix[SessionPlace::maxLength] {};
    const auto length = GetEnvironmentVariableW (captureTest::prefixVariable, prefix, ARRAYSIZE (prefix));
    if (! length || length >= ARRAYSIZE (prefix))
        return E_FAIL;
    return StringCchPrintfW (place.name, ARRAYSIZE (place.name), L"%s%s", prefix, endpointId);
}
