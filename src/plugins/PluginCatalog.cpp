#include "plugins/PluginCatalog.h"
#include "plugins/BuiltinEffect.h"
#include "app/Strings.h"

#include "state/AtomicFile.h"

#include <algorithm>
#include <array>
#include <map>

namespace
{

constexpr auto formatVersion = 1;
constexpr std::array outcomeNames { "ok", "none", "x86", "crash", "timeout", "invalid" };

bool isEffect (const juce::PluginDescription& plugin)
{
    return ! plugin.isInstrument;
}

bool contains (const juce::PluginDescription& plugin, const juce::String& searchText)
{
    return displayName (plugin).containsIgnoreCase (searchText) || plugin.manufacturerName.containsIgnoreCase (searchText)
        || plugin.descriptiveName.containsIgnoreCase (searchText);
}

} // namespace

const ScannedModule* PluginCatalog::find (const juce::String& path) const
{
    const auto found = std::find_if (scanned.begin(), scanned.end(), [&path] (const ScannedModule& module)
                                     { return module.file.path.equalsIgnoreCase (path); });
    return found == scanned.end() ? nullptr : &*found;
}

const juce::PluginDescription* PluginCatalog::resolve (const juce::PluginDescription& wanted) const
{
    if (wanted.pluginFormatName == BuiltinEffect::format) return BuiltinEffect::resolve (wanted);
    const auto* original = find (wanted.fileOrIdentifier);
    const juce::PluginDescription* moved = nullptr;
    for (const auto& module : scanned)
    {
        if (module.outcome != ScanOutcome::ok || (original && original != &module)) continue;
        for (const auto& p : module.plugins)
        {
            if (p.pluginFormatName != wanted.pluginFormatName) continue;
            if (p.isDuplicateOf (wanted)) return &p;
            // A moved plug-in must have exactly one scanned match, including vendor and version.
            if (! original && wanted.uniqueId && p.uniqueId == wanted.uniqueId && p.name == wanted.name
                && p.manufacturerName.isNotEmpty() && p.manufacturerName == wanted.manufacturerName
                && p.version == wanted.version && p.deprecatedUid == wanted.deprecatedUid)
            {
                if (moved) return nullptr;
                moved = &p;
            }
        }
    }
    return moved;
}

void PluginCatalog::put (ScannedModule module)
{
    if (const auto* existing = find (module.file.path))
        scanned[static_cast<size_t> (existing - scanned.data())] = std::move (module);
    else
        scanned.push_back (std::move (module));
}

void PluginCatalog::keepOnly (const std::vector<PluginCandidate>& present)
{
    std::erase_if (scanned, [&present] (const ScannedModule& module)
    {
        return std::none_of (present.begin(), present.end(), [&module] (const PluginCandidate& candidate)
                             { return candidate.path.equalsIgnoreCase (module.file.path); });
    });
}

std::vector<PluginCatalog::Vendor> PluginCatalog::vendors (const juce::String& searchText) const
{
    // "NorthWind" and "Northwind" are the same company; the first spelling is shown.
    std::map<juce::String, Vendor> byName;
    const auto wanted = searchText.trim();

    for (const auto& module : scanned)
        for (const auto& plugin : module.plugins)
            if (isEffect (plugin) && (wanted.isEmpty() || contains (plugin, wanted)))
            {
                const auto name = plugin.manufacturerName.trim();
                auto& vendor = byName[name.toLowerCase()];

                if (vendor.plugins.empty())
                    vendor.name = name;

                vendor.plugins.push_back (plugin);
            }

    std::vector<Vendor> result;

    for (auto& [key, vendor] : byName)
    {
        std::stable_sort (vendor.plugins.begin(), vendor.plugins.end(), [] (const auto& a, const auto& b)
        {
            if (const auto order = shortName (a).compareNatural (shortName (b)); order != 0)
                return order < 0;

            if (a.pluginFormatName != b.pluginFormatName)
                return a.pluginFormatName < b.pluginFormatName;

            return a.fileOrIdentifier < b.fileOrIdentifier;
        });
        result.push_back (std::move (vendor));
    }

    // The unknown vendor goes last.
    std::stable_sort (result.begin(), result.end(), [] (const Vendor& a, const Vendor& b)
    {
        if (a.name.isEmpty() != b.name.isEmpty())
            return b.name.isEmpty();

        return a.name.compareNatural (b.name) < 0;
    });
    Vendor builtins { tr (Text::builtins), {} };
    for (const auto& plugin : BuiltinEffect::list())
        if (wanted.isEmpty() || contains (plugin, wanted) || builtins.name.containsIgnoreCase (wanted))
            builtins.plugins.push_back (plugin);
    if (! builtins.plugins.empty()) result.insert (result.begin(), std::move (builtins));
    return result;
}

std::vector<ScannedModule> PluginCatalog::problems() const
{
    std::vector<ScannedModule> result;
    std::copy_if (scanned.begin(), scanned.end(), std::back_inserter (result), [] (const ScannedModule& module)
                  { return module.outcome != ScanOutcome::ok && module.outcome != ScanOutcome::notAPlugin; });
    return result;
}

juce::Result PluginCatalog::save (const juce::File& file) const
{
    juce::XmlElement root ("CATALOG");
    root.setAttribute ("version", formatVersion);

    for (const auto& module : scanned)
    {
        auto* element = root.createNewChildElement ("MODULE");
        element->setAttribute ("path", module.file.path);
        element->setAttribute ("format", module.file.formatName);
        element->setAttribute ("stamp", module.file.stamp);
        element->setAttribute ("outcome", outcomeNames[static_cast<size_t> (module.outcome)]);

        for (const auto& plugin : module.plugins)
            element->addChildElement (plugin.createXml().release());
    }

    return writeFileAtomically (file, root.toString());
}

PluginCatalog PluginCatalog::load (const juce::File& file)
{
    PluginCatalog catalog;
    const auto root = juce::parseXML (file);

    if (root == nullptr || ! root->hasTagName ("CATALOG") || root->getIntAttribute ("version") != formatVersion)
        return catalog;

    for (const auto* element : root->getChildWithTagNameIterator ("MODULE"))
    {
        ScannedModule module;
        module.file = { element->getStringAttribute ("path"), element->getStringAttribute ("format"),
                        element->getStringAttribute ("stamp") };

        const auto name = element->getStringAttribute ("outcome");
        const auto known = std::find_if (outcomeNames.begin(), outcomeNames.end(), [&name] (const char* n) { return name == n; });
        module.outcome = known == outcomeNames.end() ? ScanOutcome::invalidAnswer
                                                     : static_cast<ScanOutcome> (known - outcomeNames.begin());

        for (const auto* child : element->getChildIterator())
            if (juce::PluginDescription plugin; plugin.loadFromXml (*child))
                module.plugins.push_back (std::move (plugin));

        catalog.scanned.push_back (std::move (module));
    }

    return catalog;
}

juce::String displayName (const juce::PluginDescription& plugin)
{
    if (BuiltinEffect::resolve (plugin)) return BuiltinEffect::name (BuiltinEffect::Kind (plugin.uniqueId));
    return plugin.name.isNotEmpty() ? plugin.name : plugin.descriptiveName;
}

juce::String shortName (const juce::PluginDescription& plugin)
{
    const auto name = displayName (plugin);
    const auto vendor = plugin.manufacturerName.trim();

    if (vendor.isNotEmpty() && name.startsWithIgnoreCase (vendor + " "))
        return name.substring (vendor.length()).trim();

    return name;
}
