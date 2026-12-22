#include "apo/CaptureApo.h"
#include "apo/RegistryNames.h"

/** The entry was written with administrator rights when the user enabled the microphone. */
HRESULT apo::findSessionPlace (PCWSTR endpointId, SessionPlace& place) noexcept
{
    wchar_t key[SessionPlace::maxLength + 60] {};
    auto result = StringCchPrintfW (key, ARRAYSIZE (key), L"%s\\%s", registry::ownKey, endpointId);
    if (FAILED (result))
        return result;

    DWORD bytes = sizeof (place.user);
    const auto status = RegGetValueW (HKEY_LOCAL_MACHINE, key, registry::user, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, place.user, &bytes);
    if (status == ERROR_FILE_NOT_FOUND)
        return S_FALSE;
    if (status != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32 (status);
    if (place.user[0] == 0)
        return S_FALSE;
    return StringCchPrintfW (place.name, ARRAYSIZE (place.name), L"%s%s", systemPrefix, endpointId);
}
