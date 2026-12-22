#include "state/EqualizerImport.h"
#include "plugins/PluginHost.h"

#include <charconv>

namespace
{
const juce::PluginDescription* match (const PluginCatalog& catalog, const juce::String& path)
{
    const juce::PluginDescription* found = nullptr;
    const auto name = path.fromLastOccurrenceOf ("\\", false, false);
    for (const auto& module : catalog.modules())
    {
        if (module.outcome != ScanOutcome::ok || module.file.formatName != PluginHost::vst2FormatName
            || ! module.file.path.fromLastOccurrenceOf ("\\", false, false).equalsIgnoreCase (name))
            continue;
        if (juce::File::isAbsolutePath (path) && ! module.file.path.equalsIgnoreCase (path))
            continue;
        if (found || module.plugins.size() != 1)
            return nullptr;
        found = &module.plugins.front();
    }
    return found;
}

bool readState (const juce::StringArray& tokens, EffectRecord& effect)
{
    if (tokens.size() == 2)
        return true;
    if (tokens.size() % 2 != 0)
        return false;
    if (tokens[2].equalsIgnoreCase ("ChunkData"))
    {
        juce::MemoryOutputStream chunk;
        if (tokens.size() != 4 || ! juce::Base64::convertFromBase64 (chunk, tokens[3]) || ! chunk.getDataSize())
            return false;
        // A VST2 single-program chunk, in the FXP container accepted by JUCE.
        juce::MemoryOutputStream out (effect.state, false);
        out.write ("CcnK", 4);
        out.writeIntBigEndian (static_cast<int> (chunk.getDataSize()) + 52);
        out.write ("FPCh", 4);
        out.writeIntBigEndian (1);
        out.writeIntBigEndian (effect.plugin.uniqueId);
        out.writeIntBigEndian (0);
        out.writeIntBigEndian (1);
        out.writeRepeatedByte (0, 28);
        out.writeIntBigEndian (static_cast<int> (chunk.getDataSize()));
        out.write (chunk.getData(), chunk.getDataSize());
        return true;
    }

    // Parameter indices are only known after the user loads the plugin.
    juce::XmlElement state ("EqualizerParameters");
    juce::StringArray names;
    for (int i = 2; i < tokens.size(); i += 2)
    {
        auto text = tokens[i + 1].toStdString();
        const auto end = text.data() + text.size();
        float value = 0;
        const auto result = std::from_chars (text.data(), end, value);
        if (tokens[i].isEmpty() || ! names.addIfNotAlreadyThere (tokens[i]) || result.ec != std::errc() || result.ptr != end
            || ! std::isfinite (value) || value < 0 || value > 1)
            return false;
        auto* parameter = state.createNewChildElement ("p");
        parameter->setAttribute ("name", tokens[i]);
        parameter->setAttribute ("value", tokens[i + 1]);
    }
    juce::AudioProcessor::copyXmlToBinary (state, effect.state);
    return true;
}
} // namespace

EqualizerImport EqualizerImport::read (const juce::File& file, const PluginCatalog& catalog, const std::vector<Endpoint>& devices)
{
    EqualizerImport result;
    if (! file.existsAsFile() || file.getSize() > 16 * 1024 * 1024)
        return result;
    std::vector<const Endpoint*> selected;
    std::vector<EffectRecord> chain;
    const auto finish = [&]
    {
        if (! selected.empty() && ! chain.empty())
        {
            ++result.groups;
            const auto group = selected.size() > 1 ? juce::Uuid().toString() : juce::String();
            for (const auto* device : selected)
            {
                for (auto& effect : chain)
                    effect.id = EffectRecord().id;
                result.drafts.push_back ({ device->direction, { device->id, device->name }, {}, chain, false, false, group });
            }
        }
        selected.clear();
        chain.clear();
    };

    int conditionalDepth = 0;
    for (auto line : juce::StringArray::fromLines (file.loadFileAsString()))
    {
        line = line.trim();
        if (line.isEmpty())
            continue;
        const auto disabled = line.startsWithChar ('#');
        if (disabled)
            line = line.substring (1).trimStart();
        const auto command = line.upToFirstOccurrenceOf (":", false, false).trim();
        const auto rest = line.fromFirstOccurrenceOf (":", false, false).trim();
        // A Device inside a conditional cannot safely become an unconditional route.
        if (! disabled && command.equalsIgnoreCase ("If"))
        {
            finish();
            ++conditionalDepth;
        }
        if (conditionalDepth > 0)
        {
            if (! disabled && command.equalsIgnoreCase ("EndIf"))
                --conditionalDepth;
            if (! disabled)
                ++result.skipped;
            continue;
        }
        if (command.equalsIgnoreCase ("Device") && ! disabled)
        {
            finish();
            for (auto name : juce::StringArray::fromTokens (rest, ";", "\""))
            {
                const auto guid = name.trim().fromLastOccurrenceOf ("{", true, false);
                const auto device = std::find_if (devices.begin(), devices.end(), [&] (const auto& e)
                    { return guid.length() == 38 && e.id.endsWithIgnoreCase ("." + guid); });
                if (device != devices.end() && std::find (selected.begin(), selected.end(), &*device) == selected.end())
                    selected.push_back (&*device);
                else
                    ++result.skipped;
            }
            continue;
        }
        if (! command.equalsIgnoreCase ("VSTPlugin") || selected.empty())
        {
            if (! disabled)
            {
                ++result.skipped;
                if (command.equalsIgnoreCase ("Include") || command.equalsIgnoreCase ("Else") || command.equalsIgnoreCase ("ElseIf"))
                    finish();
            }
            continue;
        }
        auto tokens = juce::StringArray::fromTokens (rest, " \t", "\"");
        tokens.removeEmptyStrings();
        for (auto& token : tokens)
            token = token.unquoted();
        if (! tokens[0].equalsIgnoreCase ("Library") || ! tokens[1].endsWithIgnoreCase (".dll"))
        {
            ++result.skipped;
            continue;
        }
        EffectRecord effect;
        effect.bypassed = disabled;
        const auto name = tokens[1].fromLastOccurrenceOf ("\\", false, false);
        if (const auto* plugin = match (catalog, tokens[1]))
            effect.plugin = *plugin;
        else
        {
            effect.plugin.name = name;
            effect.plugin.pluginFormatName = PluginHost::vst2FormatName;
            effect.suspended = true;
            result.missing.addIfNotAlreadyThere (name);
        }
        if (! readState (tokens, effect))
        {
            ++result.skipped;
            continue;
        }
        if (! disabled)
            ++result.enabled;
        chain.push_back (std::move (effect));
    }
    finish();
    return result;
}
