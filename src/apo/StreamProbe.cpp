#include "apo/StreamProbe.h"
#include <evntprov.h>
#include <aclapi.h>

namespace apo::probe
{
GainPulse* openPulse() noexcept
{
    const PulseName name (GetCurrentProcessId());
    if (! *name.text)
        return nullptr;
    const auto mapping = OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, name.text);
    if (! mapping)
        return nullptr;
    // The global diagnostic is created by the elevated observer, never an arbitrary client.
    PSID owner {};
    PSECURITY_DESCRIPTOR descriptor {};
    const bool trusted = name.text[0] == L'L'
        || (GetSecurityInfo (mapping, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr,
                             nullptr, nullptr, &descriptor) == ERROR_SUCCESS && owner
            && IsWellKnownSid (owner, WinBuiltinAdministratorsSid));
    LocalFree (descriptor);
    auto* pulse = trusted ? static_cast<GainPulse*> (MapViewOfFile (mapping, FILE_MAP_WRITE, 0, 0, sizeof (GainPulse))) : nullptr;
    CloseHandle (mapping);
    return pulse;
}

GUID currentActivity() noexcept
{
    GUID id {};
    return EventActivityIdControl (EVENT_ACTIVITY_CTRL_GET_ID, &id) == ERROR_SUCCESS ? id : GUID {};
}

// Only during activation. Only a validated render stream carries an activity ID.
void report (USHORT eventId, REFGUID activity) noexcept
{
    REGHANDLE handle {};
    if (EventRegister (&provider, nullptr, nullptr, &handle) == ERROR_SUCCESS)
    {
        EVENT_DESCRIPTOR event {};
        event.Id = eventId;
        event.Level = 4;
        EventWriteTransfer (handle, &event, &activity, nullptr, 0, nullptr);
        EventUnregister (handle);
    }
}
}
