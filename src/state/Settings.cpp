#include "state/Settings.h"

#include "app/Strings.h"
#include "state/AtomicFile.h"

#include <windows.h>

#include <shlobj.h>

namespace
{

constexpr auto formatVersion = 1;

juce::String toString (ChannelChoice choice)
{
    switch (choice)
    {
        case ChannelChoice::first:  return "1";
        case ChannelChoice::second: return "2";
        case ChannelChoice::both:   break;
    }

    return "1+2";
}

ChannelChoice channelsFrom (const juce::var& value)
{
    if (value.toString() == "1")
        return ChannelChoice::first;

    return value.toString() == "2" ? ChannelChoice::second : ChannelChoice::both;
}

juce::var toJson (const DeviceChoice& device)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("id", device.id);
    object->setProperty ("label", device.label);
    return object;
}

DeviceChoice deviceFrom (const juce::var& json)
{
    return { json["id"].toString(), json["label"].toString() };
}

juce::File knownFolder (REFKNOWNFOLDERID id)
{
    PWSTR path = nullptr;
    const auto found = SUCCEEDED (SHGetKnownFolderPath (id, 0, nullptr, &path));
    const auto folder = found ? juce::File (juce::String (path)) : juce::File();
    CoTaskMemFree (path);
    return folder;
}

bool parse (const juce::String& text, Settings& settings)
{
    juce::var json;

    if (juce::JSON::parse (text, json).failed() || ! json.isObject() || static_cast<int> (json["version"]) != formatVersion)
        return false;

    settings.language = json["language"].toString() == "ru" ? Language::russian : Language::english;
    settings.input = deviceFrom (json["input"]);
    settings.output = deviceFrom (json["output"]);
    settings.monitor = deviceFrom (json["monitor"]);
    settings.voiceInput = deviceFrom (json["voiceInput"]);
    settings.voiceOutput = deviceFrom (json["voiceOutput"]);
    settings.voiceSource = json["voiceSource"].toString();
    settings.voicePanelArrangement = json["voicePanelArrangement"].toString();
    settings.inputChannels = channelsFrom (json["inputChannels"]);
    settings.outputChannels = channelsFrom (json["outputChannels"]);
    settings.bufferFrames = juce::jlimit (16, 16384, static_cast<int> (json["bufferFrames"]));
    settings.monitorLevelDb = juce::jlimit (-60.0f, 0.0f, static_cast<float> (json["monitorLevelDb"]));
    settings.muted = json["muted"];
    settings.voices.clear();
    if (const auto* voices = json["voiceSpeed"].getArray())
        for (const auto& item : *voices)
            if (item["source"].isString() && item["percent"].isInt() && item["limit"].isInt() && item["sensitivity"].isInt())
            {
                const VoiceSpeed::Options value { item["percent"], item["limit"], item["sensitivity"] };
                settings.voices[item["source"].toString()] = VoiceSpeed::Options::unpack (value.pack());
            }
    settings.activeProfileId = json["activeProfile"].toString();
    settings.confirmedStart = json["confirmedStart"].toString();
    settings.startMinimised = json["startMinimised"];
    settings.startProcessing = json["startProcessing"];
    settings.trayHintShown = json["trayHintShown"];
    settings.windowState = json["windowState"].toString();
    settings.panelArrangement = json["panelArrangement"].toString();
    settings.directPanelArrangement = json["directPanelArrangement"].toString();
    if (const auto* order = json["directRowOrder"].getArray())
        for (const auto& entry : *order)
            if (entry.isString()) settings.directRowOrder.add (entry.toString());
    settings.virtualCableArrangement = json["virtualCableArrangement"].toString();
    settings.folders.clear();

    if (const auto* folders = json["folders"].getArray())
        for (const auto& folder : *folders)
            settings.folders.push_back ({ folder["path"].toString(), folder["enabled"] });

    return true;
}

} // namespace

juce::String Settings::startSignature() const
{
    return juce::StringArray { input.id, output.id, toString (inputChannels), toString (outputChannels),
                               juce::String (bufferFrames), activeProfileId }
        .joinIntoString ("|");
}

std::vector<PluginFolder> Settings::standardFolders()
{
    const auto programFiles = knownFolder (FOLDERID_ProgramFilesX64);
    std::vector<PluginFolder> folders;

    for (const auto& folder : { knownFolder (FOLDERID_ProgramFilesCommonX64).getChildFile ("VST3"),
                                programFiles.getChildFile ("Steinberg").getChildFile ("VstPlugins"),
                                programFiles.getChildFile ("VstPlugins") })
        if (folder.isDirectory())
            folders.push_back ({ folder.getFullPathName(), true });

    return folders;
}

Settings Settings::defaults()
{
    Settings settings;
    settings.language = PRIMARYLANGID (GetUserDefaultUILanguage()) == LANG_RUSSIAN ? Language::russian : Language::english;
    settings.folders = standardFolders();
    return settings;
}

Settings Settings::load (const juce::File& file, juce::String& warning)
{
    auto settings = defaults();

    if (! file.existsAsFile() || parse (file.loadFileAsString(), settings))
        return settings;

    if (settings = defaults(); parse (backupOf (file).loadFileAsString(), settings))
    {
        warning = tr (Text::settingsFromBackup);
        return settings;
    }

    warning = tr (Text::settingsReset);
    return defaults();
}

juce::Result Settings::save (const juce::File& file) const
{
    juce::Array<juce::var> folderList;

    for (const auto& folder : folders)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("path", folder.path);
        object->setProperty ("enabled", folder.enabled);
        folderList.add (object);
    }

    auto* json = new juce::DynamicObject();
    const juce::var owner (json);
    json->setProperty ("version", formatVersion);
    json->setProperty ("language", language == Language::russian ? "ru" : "en");
    json->setProperty ("input", toJson (input));
    json->setProperty ("output", toJson (output));
    json->setProperty ("monitor", toJson (monitor));
    json->setProperty ("voiceInput", toJson (voiceInput));
    json->setProperty ("voiceOutput", toJson (voiceOutput));
    json->setProperty ("voiceSource", voiceSource);
    json->setProperty ("voicePanelArrangement", voicePanelArrangement);
    json->setProperty ("inputChannels", toString (inputChannels));
    json->setProperty ("outputChannels", toString (outputChannels));
    json->setProperty ("bufferFrames", bufferFrames);
    json->setProperty ("monitorLevelDb", monitorLevelDb);
    json->setProperty ("muted", muted);
    if (! voices.empty())
    {
        juce::Array<juce::var> entries;
        for (const auto& [id, voice] : voices)
        {
            auto* entry = new juce::DynamicObject();
            entries.add (entry);
            entry->setProperty ("source", id);
            entry->setProperty ("percent", voice.percent);
            entry->setProperty ("limit", voice.limitSeconds);
            entry->setProperty ("sensitivity", voice.sensitivityDb);
        }
        json->setProperty ("voiceSpeed", entries);
    }
    json->setProperty ("folders", folderList);
    json->setProperty ("activeProfile", activeProfileId);
    json->setProperty ("confirmedStart", confirmedStart);
    json->setProperty ("startMinimised", startMinimised);
    json->setProperty ("startProcessing", startProcessing);
    json->setProperty ("trayHintShown", trayHintShown);
    json->setProperty ("windowState", windowState);
    json->setProperty ("panelArrangement", panelArrangement);
    json->setProperty ("directPanelArrangement", directPanelArrangement);
    if (! directRowOrder.isEmpty()) json->setProperty ("directRowOrder", directRowOrder);
    json->setProperty ("virtualCableArrangement", virtualCableArrangement);
    return writeFileAtomically (file, juce::JSON::toString (owner));
}
