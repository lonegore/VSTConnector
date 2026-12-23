#include "state/ProfileStore.h"

#include "app/Strings.h"
#include "state/AtomicFile.h"

#include <algorithm>
#include <set>

namespace
{

constexpr auto formatName = "vst-connector-profile";
constexpr auto formatVersion = 1;
constexpr juce::int64 maxFileBytes = 256 * 1024 * 1024;

/** FNV-1a. Detects damaged state data; it is not a protection against tampering. */
juce::String checksum (const juce::MemoryBlock& data)
{
    auto hash = juce::uint64 (14695981039346656037ull);

    for (const auto byte : data)
        hash = (hash ^ static_cast<juce::uint8> (byte)) * juce::uint64 (1099511628211ull);

    return juce::String::toHexString (static_cast<juce::int64> (hash));
}

juce::var toJson (const EffectRecord& effect)
{
    auto* object = new juce::DynamicObject();
    const auto& plugin = effect.plugin;
    object->setProperty ("id", effect.id);
    object->setProperty ("name", plugin.name);
    object->setProperty ("displayName", plugin.descriptiveName);
    object->setProperty ("manufacturer", plugin.manufacturerName);
    object->setProperty ("format", plugin.pluginFormatName);
    object->setProperty ("version", plugin.version);
    object->setProperty ("path", plugin.fileOrIdentifier);
    object->setProperty ("uid", juce::String::toHexString (plugin.uniqueId));
    object->setProperty ("legacyUid", juce::String::toHexString (plugin.deprecatedUid));
    object->setProperty ("bypassed", effect.bypassed);
    object->setProperty ("suspended", effect.suspended);
    if (effect.unloaded)
        object->setProperty ("unloaded", true);
    object->setProperty ("state", juce::Base64::toBase64 (effect.state.getData(), effect.state.getSize()));
    object->setProperty ("stateChecksum", checksum (effect.state));
    return object;
}

juce::Result fromJson (const juce::var& json, EffectRecord& effect)
{
    auto& plugin = effect.plugin;
    effect.id = json["id"].toString();
    plugin.name = json["name"].toString();
    plugin.descriptiveName = json["displayName"].toString();
    plugin.manufacturerName = json["manufacturer"].toString();
    plugin.pluginFormatName = json["format"].toString();
    plugin.version = json["version"].toString();
    plugin.fileOrIdentifier = json["path"].toString();
    plugin.uniqueId = json["uid"].toString().getHexValue32();
    plugin.deprecatedUid = json["legacyUid"].toString().getHexValue32();
    effect.bypassed = json["bypassed"];
    effect.suspended = json["suspended"];
    effect.unloaded = effect.bypassed && ! effect.suspended && json["unloaded"].isBool() && static_cast<bool> (json["unloaded"]);

    if (effect.id.isEmpty() || plugin.name.isEmpty() || plugin.pluginFormatName.isEmpty())
        return juce::Result::fail (tr (Text::profileDamaged));

    juce::MemoryOutputStream state (effect.state, false);

    if (! juce::Base64::convertFromBase64 (state, json["state"].toString()))
        return juce::Result::fail (tr (Text::profileDamaged));

    state.flush();
    effect.state.setSize (state.getDataSize());

    if (checksum (effect.state) != json["stateChecksum"].toString())
        return juce::Result::fail (tr (Text::profileDamaged));

    return juce::Result::ok();
}

juce::Result loadFile (const juce::File& file, Profile& profile)
{
    if (! file.existsAsFile())
        return juce::Result::fail (tr (Text::profileMissing));

    if (file.getSize() > maxFileBytes)
        return juce::Result::fail (tr (Text::profileDamaged));

    return ProfileStore::parse (file.loadFileAsString(), profile);
}

} // namespace

ProfileStore::ProfileStore (juce::File profileDirectory) : directory (std::move (profileDirectory)) {}

juce::File ProfileStore::fileFor (const juce::String& id) const
{
    return directory.getChildFile (juce::File::createLegalFileName (id) + ".vcprofile");
}

std::vector<ProfileStore::Entry> ProfileStore::list() const
{
    std::vector<Entry> entries;

    for (const auto& file : directory.findChildFiles (juce::File::findFiles, false, "*.vcprofile"))
    {
        Profile profile;
        juce::String warning;

        if (load (file.getFileNameWithoutExtension(), profile, warning).wasOk())
            entries.push_back ({ profile.id, profile.name });
    }

    std::sort (entries.begin(), entries.end(),
               [] (const Entry& a, const Entry& b) { return a.name.compareNatural (b.name) < 0; });
    return entries;
}

juce::Result ProfileStore::load (const juce::String& id, Profile& profile, juce::String& warning) const
{
    const auto file = fileFor (id);
    const auto result = loadFile (file, profile);

    if (result.wasOk())
        return result;

    profile = {};

    if (loadFile (backupOf (file), profile).wasOk())
    {
        warning = tr (Text::profileFromBackup);
        return juce::Result::ok();
    }

    return result;
}

juce::Result ProfileStore::save (const Profile& profile) const
{
    return writeFileAtomically (fileFor (profile.id), serialise (profile));
}

juce::Result ProfileStore::remove (const juce::String& id) const
{
    const auto file = fileFor (id);

    if (file.existsAsFile() && ! file.moveToTrash())
        return juce::Result::fail (tr (Text::saveFailed, { file.getFullPathName() }));

    backupOf (file).moveToTrash();
    return juce::Result::ok();
}

juce::String ProfileStore::uniqueName (const juce::String& wanted) const
{
    const auto entries = list();
    const auto isTaken = [&entries] (const juce::String& name)
    {
        return std::any_of (entries.begin(), entries.end(),
                            [&name] (const Entry& entry) { return entry.name.equalsIgnoreCase (name); });
    };

    auto name = wanted;

    for (int number = 2; isTaken (name); ++number)
        name = wanted + " (" + juce::String (number) + ")";

    return name;
}

juce::var ProfileStore::encodeEffects (const std::vector<EffectRecord>& records)
{
    juce::Array<juce::var> effects;

    for (const auto& effect : records)
        effects.add (toJson (effect));
    return effects;
}

juce::String ProfileStore::serialise (const Profile& profile)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("format", formatName);
    object->setProperty ("version", formatVersion);
    object->setProperty ("id", profile.id);
    object->setProperty ("name", profile.name);
    object->setProperty ("effects", encodeEffects (profile.effects));
    return juce::JSON::toString (juce::var (object));
}

juce::Result ProfileStore::parse (const juce::String& text, Profile& profile)
{
    juce::var json;

    if (const auto result = juce::JSON::parse (text, json); result.failed() || json["format"].toString() != formatName)
        return juce::Result::fail (tr (Text::profileDamaged));

    if (static_cast<int> (json["version"]) > formatVersion)
        return juce::Result::fail (tr (Text::profileTooNew));

    Profile loaded;
    loaded.id = json["id"].toString();
    loaded.name = json["name"].toString();

    if (loaded.id.isEmpty() || loaded.name.isEmpty())
        return juce::Result::fail (tr (Text::profileDamaged));

    if (auto result = decodeEffects (json["effects"], loaded.effects); result.failed())
        return result;
    profile = std::move (loaded);
    return juce::Result::ok();
}

juce::Result ProfileStore::decodeEffects (const juce::var& data, std::vector<EffectRecord>& effects)
{
    if (! data.isArray())
        return juce::Result::fail (tr (Text::profileDamaged));

    std::vector<EffectRecord> loaded;
    std::set<juce::String> ids;
    for (const auto& item : *data.getArray())
    {
        EffectRecord effect;

        if (const auto result = fromJson (item, effect); result.failed())
            return result;
        if (! ids.insert (effect.id).second)
            return juce::Result::fail (tr (Text::profileDamaged));

        loaded.push_back (std::move (effect));
    }

    effects = std::move (loaded);
    return juce::Result::ok();
}
