#include "state/SessionGuard.h"
#include <windows.h>

namespace
{
// The interface and the APO engine share a logon, even when Windows launches them separately.
juce::String logonId()
{
    TOKEN_STATISTICS info {};
    DWORD bytes = 0;
    if (! GetTokenInformation (GetCurrentProcessToken(), TokenStatistics, &info, sizeof (info), &bytes))
        return {};
    return juce::String::toHexString (&info.AuthenticationId, sizeof (info.AuthenticationId));
}
}

SessionGuard::SessionGuard (juce::File markerFile) : marker (std::move (markerFile))
{
    if (! marker.existsAsFile())
        return;

    // Windows may reuse a logon ID after a reboot.
    if (marker.getLastModificationTime().toMilliseconds() < juce::Time::currentTimeMillis() - static_cast<juce::int64> (GetTickCount64()))
        return;

    const auto json = juce::JSON::parse (marker);
    const auto logon = json["logon"].toString();
    if (logon.isEmpty() || logon != logonId())
        return;

    Interruption previous { json["stage"].toString(), json["effectId"].toString(), json["effectName"].toString() };
    if ((previous.stage == "loading" || previous.stage == "editor") && previous.effectId.isNotEmpty() && previous.effectName.isNotEmpty())
        interruption = std::move (previous);
}

void SessionGuard::enter (const juce::String& stage, const juce::String& effectId, const juce::String& effectName)
{
    auto* json = new juce::DynamicObject();
    const juce::var owner (json);
    json->setProperty ("logon", logonId());
    json->setProperty ("stage", stage);
    json->setProperty ("effectId", effectId);
    json->setProperty ("effectName", effectName);
    marker.getParentDirectory().createDirectory();
    marker.replaceWithText (juce::JSON::toString (owner));
}
