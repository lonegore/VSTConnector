#include "state/SessionGuard.h"

SessionGuard::SessionGuard (juce::File markerFile) : marker (std::move (markerFile))
{
    if (! marker.existsAsFile())
        return;

    juce::var json;
    interruption.emplace();

    if (juce::JSON::parse (marker.loadFileAsString(), json).wasOk())
    {
        interruption->stage = json["stage"].toString();
        interruption->effectId = json["effectId"].toString();
        interruption->effectName = json["effectName"].toString();
    }
}

void SessionGuard::enter (const juce::String& stage, const juce::String& effectId, const juce::String& effectName)
{
    auto* json = new juce::DynamicObject();
    const juce::var owner (json);
    json->setProperty ("stage", stage);
    json->setProperty ("effectId", effectId);
    json->setProperty ("effectName", effectName);
    marker.getParentDirectory().createDirectory();
    marker.replaceWithText (juce::JSON::toString (owner));
}

void SessionGuard::finishedCleanly()
{
    marker.deleteFile();
}
