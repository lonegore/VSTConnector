#include "state/DirectDrafts.h"
#include "state/AtomicFile.h"
#include "state/ProfileStore.h"

namespace
{
constexpr auto format = "vst-connector-apo-drafts";
constexpr juce::int64 maxBytes = 256 * 1024 * 1024;
using Status = DirectDrafts::Status;

Status readDrafts (const juce::File& file, std::vector<DirectDraft>& groups, bool backup)
{
    if (file.getSize() > maxBytes)
        return Status::unreadable;
    juce::var root;
    if (juce::JSON::parse (file.loadFileAsString(), root).failed() || ! root.isObject())
        return Status::unreadable;
    if (root["format"].toString() != format || ! root["version"].isInt() || static_cast<int> (root["version"]) != 1)
        return Status::unsupported;
    if (! root["groups"].isArray())
        return Status::unreadable;

    std::vector<DirectDraft> loaded;
    for (const auto& item : *root["groups"].getArray())
    {
        const auto direction = item["direction"].toString();
        if ((direction != "capture" && direction != "render") || ! item["endpoint"].isString()
            || ! item["label"].isString() || ! item["sourceProfile"].isString()
            || ! item["bypassed"].isBool() || ! item["expanded"].isBool())
            return Status::unreadable;
        auto& draft = loaded.emplace_back();
        draft.direction = direction == "capture" ? EndpointDirection::capture : EndpointDirection::render;
        draft.device = { item["endpoint"].toString(), item["label"].toString() };
        draft.sourceProfile = item["sourceProfile"].toString();
        draft.bypassed = item["bypassed"];
        draft.expanded = item["expanded"];
        if (item.hasProperty ("effectsOn") && ! item["effectsOn"].isBool())
            return Status::unreadable;
        draft.effectsOn = item.getProperty ("effectsOn", true);
        if (item.hasProperty ("moveTo"))
        {
            if (draft.effectsOn || ! item["moveTo"].isString() || ! item["moveLabel"].isString())
                return Status::unreadable;
            draft.moveTarget = { item["moveTo"].toString(), item["moveLabel"].toString() };
        }
        if (item.hasProperty ("groupId") && ! item["groupId"].isString())
            return Status::unreadable;
        draft.groupId = item["groupId"].toString();
        if (ProfileStore::decodeEffects (item["effects"], draft.effects).failed())
            return Status::unreadable;
    }
    groups = std::move (loaded);
    return backup ? Status::recovered : Status::loaded;
}
} // namespace

DirectDrafts::Status DirectDrafts::load (const juce::File& file, std::vector<DirectDraft>& groups)
{
    const auto backup = backupOf (file);
    if (! file.exists() && ! backup.exists())
        return Status::missing;
    const auto status = readDrafts (file, groups, false);
    if (status != Status::unreadable || ! backup.existsAsFile())
        return status;
    return readDrafts (backup, groups, true);
}

juce::Result DirectDrafts::save (const juce::File& file, const std::vector<DirectDraft>& groups, bool recovered)
{
    juce::Array<juce::var> items;
    for (const auto& group : groups)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("direction", group.direction == EndpointDirection::capture ? "capture" : "render");
        item->setProperty ("endpoint", group.device.id);
        item->setProperty ("label", group.device.label);
        item->setProperty ("sourceProfile", group.sourceProfile);
        item->setProperty ("bypassed", group.bypassed);
        item->setProperty ("expanded", group.expanded);
        if (! group.effectsOn)
            item->setProperty ("effectsOn", false);
        if (group.moveTarget.isSet())
        {
            item->setProperty ("moveTo", group.moveTarget.id);
            item->setProperty ("moveLabel", group.moveTarget.label);
        }
        if (group.groupId.isNotEmpty())
            item->setProperty ("groupId", group.groupId);
        item->setProperty ("effects", ProfileStore::encodeEffects (group.effects));
        items.add (juce::var (item));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", format);
    root->setProperty ("version", 1);
    root->setProperty ("groups", items);
    const auto text = juce::JSON::toString (juce::var (root));
    if (text.getNumBytesAsUTF8() > static_cast<size_t> (maxBytes))
        return juce::Result::fail (file.getFullPathName());
    return writeFileAtomically (file, text, recovered);
}
