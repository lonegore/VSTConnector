#include "state/BuiltinPresets.h"
#include "app/Strings.h"
#include "state/AtomicFile.h"
#include <set>

namespace BuiltinPresets
{
using namespace juce;
constexpr int maxBytes = 1024 * 1024;

String lockName (const File& target)
{
    return "VstConnector-presets-" + String::toHexString (target.hashCode64());
}

bool decode (const String& text, List& result)
{
    if (text.getNumBytesAsUTF8() > maxBytes) return false;
    const auto object = JSON::parse (text);
    const auto* items = object["presets"].getArray();
    if (! items || ! object["version"].isInt() || int (object["version"]) != 1) return false;
    std::set<String> ids;
    std::set<std::pair<int, String>> names;
    List entries;
    for (const auto& item : *items)
    {
        const auto id = item["id"].toString(), name = item["name"].toString(), data = item["data"].toString();
        if (! item["id"].isString() || id.length() != 32 || ! id.containsOnly ("0123456789abcdef")
            || ! ids.insert (id).second || ! item["name"].isString() || name.trim() != name || name.isEmpty()
            || name.length() > 80 || name.containsAnyOf ("\r\n\t") || ! item["data"].isString() || data.length() > 40) return false;
        Entry entry { Uuid (id), name, {} };
        MemoryBlock bytes;
        if (entry.id.isNull() || ! bytes.fromBase64Encoding (data) || bytes.toBase64Encoding() != data
            || ! BuiltinEffect::decodeSettings (bytes, entry.values)
            || ! names.emplace (entry.values.kind, name.toLowerCase()).second) return false;
        entries.push_back (std::move (entry));
    }
    result = std::move (entries);
    return true;
}

bool load (List& entries)
{
    if (file == File() || ! file.exists()) { entries.clear(); return true; }
    return file.existsAsFile() && file.getSize() <= maxBytes && decode (file.loadFileAsString(), entries);
}

Result edit (const Entry* before, const Entry* after)
{
    InterProcessLock lock (lockName (file));
    List entries;
    if (file == File() || ! lock.enter (500) || ! load (entries)) return Result::fail (tr (Text::presetError));
    // Reread under the lock so independent workers cannot overwrite each other's changes.
    if (before)
    {
        const auto it = std::ranges::find (entries, *before);
        if (it == entries.end()) return Result::fail (tr (Text::presetChanged));
        entries.erase (it);
    }
    if (after)
    {
        for (const auto& entry : entries)
            if (entry.values.kind == after->values.kind && entry.name.equalsIgnoreCase (after->name))
                return Result::fail (tr (Text::presetDuplicate));
        entries.push_back (*after);
    }
    Array<var> items;
    for (const auto& entry : entries)
    {
        auto* item = new DynamicObject();
        item->setProperty ("id", entry.id.toString());
        item->setProperty ("name", entry.name);
        item->setProperty ("data", BuiltinEffect::encodeSettings (entry.values).toBase64Encoding());
        items.add (var (item));
    }
    var root (new DynamicObject());
    root.getDynamicObject()->setProperty ("version", 1);
    root.getDynamicObject()->setProperty ("presets", items);
    const auto text = JSON::toString (root);
    List check;
    if (! decode (text, check) || check != entries) return Result::fail (tr (Text::presetError));
    return writeFileAtomically (file, text);
}
}
