#include "state/LightHostImport.h"

#include "app/Strings.h"
#include "plugins/PluginHost.h"

#include <algorithm>
#include <limits>
#include <map>

namespace
{

constexpr juce::int64 maxFileBytes = 128 * 1024 * 1024;
constexpr int maxStateBytes = 64 * 1024 * 1024;
constexpr int maxDepth = 16;
constexpr int maxEffects = 512;
constexpr int stableReadAttempts = 5;

using Values = std::map<juce::String, juce::String>;

/** Rejects deep nesting before the recursive XML parser sees it. */
bool isShallowEnough (const juce::String& text)
{
    auto depth = 0;

    for (auto position = text.getCharPointer(); ! position.isEmpty();)
    {
        const auto character = position.getAndAdvance();

        if (character != '<')
            continue;

        const auto next = *position;

        if (next == '/')
        {
            --depth;
            continue;
        }

        if (next == '!' || next == '?')
            continue;

        juce::juce_wchar previous = 0, quote = 0;

        while (! position.isEmpty())
        {
            const auto inside = position.getAndAdvance();

            if (quote != 0)
                quote = inside == quote ? 0 : quote;
            else if (inside == '"' || inside == '\'')
                quote = inside;
            else if (inside == '>')
                break;

            previous = inside;
        }

        if (previous != '/' && ++depth > maxDepth)
            return false;
    }

    return true;
}

std::optional<juce::String> valueOf (const Values& values, const juce::String& type, const juce::String& key)
{
    const auto found = values.find ("plugin-" + type + "-" + key);
    return found == values.end() ? std::nullopt : std::optional (found->second);
}

bool isWholeNumber (const juce::String& text)
{
    const auto digits = text.trim();
    return digits.isNotEmpty() && digits.length() <= 18 && digits.containsOnly ("0123456789");
}

bool isStateCharacter (juce::juce_wchar character)
{
    return (character < 128 && juce::CharacterFunctions::isLetterOrDigit (character)) || character == '.' || character == '+';
}

/** The text is "<size>.<characters>". This is JUCE's own encoding, not Base64. */
bool decodeState (const juce::String& text, juce::MemoryBlock& state)
{
    const auto size = text.upToFirstOccurrenceOf (".", false, false);
    const auto characters = static_cast<juce::int64> (text.length() - size.length() - 1);

    if (! isWholeNumber (size) || size.getLargeIntValue() > maxStateBytes)
        return false;

    // The decoder skips characters it does not know, which would silently shift the data.
    for (auto position = text.getCharPointer(); ! position.isEmpty();)
        if (! isStateCharacter (position.getAndAdvance()))
            return false;

    const auto bytes = size.getLargeIntValue();
    return characters == (bytes * 8 + 5) / 6 && state.fromBase64Encoding (text) && static_cast<juce::int64> (state.getSize()) == bytes;
}

void readState (const Values& values, const juce::String& key, lighthost::Effect& effect)
{
    const auto text = valueOf (values, "state", key);

    if (! text.has_value() || text->isEmpty())
        return;

    effect.stateStatus = decodeState (*text, effect.state) && PluginHost::isKnownState (effect.original.pluginFormatName, effect.state)
                           ? lighthost::StateStatus::present
                           : lighthost::StateStatus::damaged;
}

bool isSamePlugin (const juce::PluginDescription& original, const juce::PluginDescription& installed)
{
    if (original.pluginFormatName != installed.pluginFormatName)
        return false;

    // Files written by an old JUCE only contain the id that is called "deprecated" today.
    const auto sameId = (original.uniqueId != 0 && original.uniqueId == installed.uniqueId)
                     || (original.deprecatedUid != 0
                         && (original.deprecatedUid == installed.deprecatedUid || original.deprecatedUid == installed.uniqueId));

    // Some makers use one id for several products or change it, so the name must agree as well.
    const auto sameName = original.name.equalsIgnoreCase (installed.name)
                       || original.descriptiveName.equalsIgnoreCase (installed.descriptiveName);
    const auto sameVendor = original.manufacturerName.equalsIgnoreCase (installed.manufacturerName);
    return sameName && (sameId || sameVendor);
}

bool isSameFile (const juce::PluginDescription& a, const juce::PluginDescription& b)
{
    return a.fileOrIdentifier.equalsIgnoreCase (b.fileOrIdentifier);
}

} // namespace

juce::File lighthost::defaultSettingsFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("Light Host")
        .getChildFile ("Light Host.settings");
}

juce::Result lighthost::readStableText (const juce::File& file, juce::String& text)
{
    for (int attempt = 0; attempt < stableReadAttempts; ++attempt)
    {
        if (attempt > 0)
            juce::Thread::sleep (100);

        if (file.getSize() > maxFileBytes)
            return juce::Result::fail (tr (Text::importTooLarge));

        juce::MemoryBlock first, second;

        if (! file.loadFileAsData (first) || ! file.loadFileAsData (second) || first != second || first.isEmpty())
            continue;

        text = first.toString();

        // A half-written file has no end tag.
        if (text.trimEnd().endsWithChar ('>'))
            return juce::Result::ok();
    }

    return juce::Result::fail (tr (file.existsAsFile() ? Text::importFileChanging : Text::importNotSettings));
}

juce::Result lighthost::parse (const juce::String& text, Chain& chain)
{
    // juce::XmlDocument resolves no external files here: the text comes without a source.
    const auto root = isShallowEnough (text) ? juce::parseXML (text) : nullptr;

    if (root == nullptr || ! root->hasTagName ("PROPERTIES"))
        return juce::Result::fail (tr (Text::importNotSettings));

    Values values;
    const juce::XmlElement* active = nullptr;
    const juce::XmlElement* devices = nullptr;

    for (const auto* value : root->getChildWithTagNameIterator ("VALUE"))
    {
        const auto name = value->getStringAttribute ("name");

        if (name == "pluginListActive")
            active = value->getFirstChildElement();
        else if (name == "audioDeviceState")
            devices = value->getChildByName ("DEVICESETUP");
        else if (value->hasAttribute ("val"))
            values[name] = value->getStringAttribute ("val");
    }

    if (devices != nullptr)
    {
        chain.inputDevice = devices->getStringAttribute ("audioInputDeviceName");
        chain.outputDevice = devices->getStringAttribute ("audioOutputDeviceName");
    }

    if (active == nullptr || active->getFirstChildElement() == nullptr)
        return juce::Result::fail (tr (Text::importNoEffects));

    std::map<juce::String, int> keyCounts;

    for (const auto* element : active->getChildWithTagNameIterator ("PLUGIN"))
    {
        Effect effect;

        if (! effect.original.loadFromXml (*element) || static_cast<int> (chain.effects.size()) >= maxEffects)
            continue;

        // Every lookup uses the attributes exactly as they were stored.
        const auto key = effect.original.name + effect.original.version + effect.original.pluginFormatName;
        ++keyCounts[key];

        if (const auto order = valueOf (values, "order", key); order.has_value() && isWholeNumber (*order))
        {
            effect.hasOrder = true;
            effect.order = order->getLargeIntValue();
        }
        else
        {
            effect.order = std::numeric_limits<juce::int64>::max();
        }

        if (const auto bypass = valueOf (values, "bypass", key))
            effect.bypassed = *bypass == "1" || bypass->equalsIgnoreCase ("true");

        readState (values, key, effect);
        chain.effects.push_back (std::move (effect));
    }

    for (auto& effect : chain.effects)
        effect.keyConflict = keyCounts[effect.original.name + effect.original.version + effect.original.pluginFormatName] > 1;

    // The numbers can be positions or, for effects that were never moved, Unix times. Only their
    // order means something.
    std::stable_sort (chain.effects.begin(), chain.effects.end(), [] (const Effect& a, const Effect& b) { return a.order < b.order; });

    return chain.effects.empty() ? juce::Result::fail (tr (Text::importNoEffects)) : juce::Result::ok();
}

lighthost::Match lighthost::match (const Effect& effect, const PluginCatalog& catalog)
{
    Match result;

    for (const auto& module : catalog.modules())
        for (const auto& plugin : module.plugins)
            if (isSamePlugin (effect.original, plugin))
                result.candidates.push_back (plugin);

    if (result.candidates.empty())
        return result;

    const auto rank = [&effect] (const juce::PluginDescription& plugin)
    {
        return (plugin.version == effect.original.version ? 0 : 2) + (isSameFile (plugin, effect.original) ? 0 : 1);
    };

    std::stable_sort (result.candidates.begin(), result.candidates.end(),
                      [&rank] (const auto& a, const auto& b) { return rank (a) < rank (b); });

    const auto& best = result.candidates.front();

    if (best.version != effect.original.version)
        result.status = MatchStatus::otherVersion;
    else if (isSameFile (best, effect.original) || result.candidates.size() == 1 || rank (result.candidates[1]) > rank (best))
        result.status = MatchStatus::found;
    else
        result.status = MatchStatus::ambiguous;

    return result;
}

EffectRecord lighthost::makeRecord (const Effect& effect, const juce::PluginDescription* chosen)
{
    EffectRecord record;
    record.plugin = chosen != nullptr ? *chosen : effect.original;
    record.bypassed = effect.bypassed;
    record.state = effect.state;
    return record;
}
