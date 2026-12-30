#include "state/ConfigArchive.h"
#include "audio/ApplicationAudio.h"
#include "state/AtomicFile.h"
#include "state/BuiltinPresets.h"
#include "state/CableStore.h"
#include "state/DirectDrafts.h"
#include "state/ProfileStore.h"

using juce::File;
using juce::String;

bool ConfigArchive::save (const AppPaths& paths, const File& output)
{
    juce::ZipFile::Builder zip;
    for (const auto& file : { paths.settings(), paths.cables(), paths.directDrafts(), paths.applications(), paths.presets() })
        if (file.existsAsFile())
            zip.addFile (file, 6, file.getFileName());
    for (const auto& file : paths.profiles().findChildFiles (File::findFiles, false, "*.vcprofile"))
        zip.addFile (file, 6, "profiles/" + file.getFileName());
    juce::TemporaryFile temp (output);
    {
        juce::FileOutputStream stream (temp.getFile());
        if (! stream.openedOk() || ! zip.writeToStream (stream, nullptr)) return false;
        stream.flush();
        if (stream.getStatus().failed()) return false;
    }
    return read (temp.getFile()) && temp.overwriteTargetFileWithTemporary();
}

std::unique_ptr<ConfigArchive> ConfigArchive::read (const File& input)
{
    constexpr int limit = 256 * 1024 * 1024;
    if (input.getSize() <= 0 || input.getSize() > limit) return {};
    juce::ZipFile zip (input);
    if (zip.getNumEntries() > 1024) return {};
    auto result = std::make_unique<ConfigArchive>();
    juce::StringArray seen;
    int remaining = limit;
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (! entry || entry->isSymbolicLink || entry->uncompressedSize <= 0 || entry->uncompressedSize > remaining)
            return {};
        const auto name = entry->filename.replaceCharacter ('\\', '/');
        if (seen.contains (name, true)) return {};
        seen.add (name);
        const int size = static_cast<int> (entry->uncompressedSize);
        remaining -= size;
        std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (i));
        juce::MemoryBlock bytes;
        if (! in || in->readIntoMemoryBlock (bytes, size + 1) != static_cast<size_t> (size)) return {};
        const auto* data = static_cast<const char*> (bytes.getData());
        if (std::memchr (data, 0, bytes.getSize()) || ! juce::CharPointer_UTF8::isValidString (data, size)) return {};
        const auto text = String::fromUTF8 (data, size);
        if (name == "settings.json")
        {
            const auto json = juce::JSON::parse (text);
            if (! json["version"].isInt() || static_cast<int> (json["version"]) != 1
                || ! json["language"].isString() || ! json["bufferFrames"].isInt()) return {};
        }
        else if (name == "cables.json")
        {
            CableStore::List list;
            if (CableStore::decode (text, list, nullptr) != CableStore::Status::loaded) return {};
        }
        else if (name == "effect-presets.json")
        {
            BuiltinPresets::List presets;
            if (! BuiltinPresets::decode (text, presets)) return {};
        }
        else if (name == "applications.json")
        {
            std::vector<ApplicationAudio::Rule> rules;
            if (size > 1024 * 1024 || ! ApplicationAudio::decode (text, rules)) return {};
        }
        else if (name == "apo-drafts.json")
        {
            juce::TemporaryFile temp;
            std::vector<DirectDraft> drafts;
            if (! temp.getFile().replaceWithData (data, bytes.getSize())
                || DirectDrafts::load (temp.getFile(), drafts) != DirectDrafts::Status::loaded) return {};
        }
        else
        {
            Profile profile;
            if (ProfileStore::parse (text, profile).failed() || (profile.id.length() != 36 && profile.id.length() != 32)
                || ! profile.id.containsOnly ("0123456789abcdef-") || juce::Uuid (profile.id).isNull()
                || (juce::Uuid (profile.id).toDashedString() != profile.id && juce::Uuid (profile.id).toString() != profile.id)
                || name != "profiles/" + profile.id + ".vcprofile") return {};
            ++result->profileCount;
        }
        result->items.push_back ({ name, text });
    }
    if (! seen.contains ("settings.json")) return {};
    return result;
}

bool ConfigArchive::restore (const AppPaths& paths) const
{
    juce::InterProcessLock lock (CableStore::lockName (paths.cables()));
    juce::InterProcessLock presets (BuiltinPresets::lockName (paths.presets()));
    if (items.empty() || ! lock.enter (1500) || ! presets.enter (1500) || paths.profiles().isSymbolicLink()) return false;
    const auto safety = paths.root.getChildFile ("restore-backups");
    if (safety.isSymbolicLink() || safety.createDirectory().failed()
        || ! save (paths, safety.getNonexistentChildFile ("before-" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S"), ".zip")))
        return false;
    std::vector<std::pair<File, juce::MemoryBlock>> previous;
    for (const auto& item : items)
    {
        const auto target = paths.root.getChildFile (item.name);
        if (target.isSymbolicLink() || target.isDirectory() || target.getSiblingFile (target.getFileName() + ".tmp").isSymbolicLink())
            return false;
        auto& copy = previous.emplace_back (target, juce::MemoryBlock());
        if (target.exists() && (! target.loadFileAsData (copy.second) || copy.second.isEmpty())) return false;
    }
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (writeFileAtomically (previous[i].first, items[i].text, true).wasOk()) continue;
        for (size_t j = 0; j < i; ++j)
        {
            const auto& [target, old] = previous[j];
            if (old.isEmpty()) target.deleteFile();
            else target.replaceWithData (old.getData(), old.getSize());
        }
        return false;
    }
    return true;
}
