#include "TestSupport.h"
#include "apo/CaptureHost.h"
#include "plugins/EffectRack.h"
#include "plugins/PluginHost.h"
#include "state/LightHostImport.h"
#include "state/EqualizerImport.h"

namespace
{

using lighthost::MatchStatus;
using lighthost::StateStatus;

struct FakeEffect
{
    juce::String name;
    juce::String format = "VST3";
    juce::String version = "1.0";
    juce::String order = {};
    juce::String bypass = {};
    juce::String state = {};
    juce::String manufacturer = "Test Vendor";
    juce::String uid = "1a2b3c4d";
};

/** Builds a file the way Light Host does. */
juce::String settingsFile (const std::vector<FakeEffect>& effects)
{
    juce::XmlElement root ("PROPERTIES");
    auto* list = new juce::XmlElement ("VALUE");
    list->setAttribute ("name", "pluginListActive");
    root.addChildElement (list);
    auto* known = list->createNewChildElement ("KNOWNPLUGINS");

    const auto addValue = [&root] (const juce::String& name, const juce::String& value)
    {
        auto* element = root.createNewChildElement ("VALUE");
        element->setAttribute ("name", name);
        element->setAttribute ("val", value);
    };

    for (const auto& effect : effects)
    {
        auto* plugin = known->createNewChildElement ("PLUGIN");
        plugin->setAttribute ("name", effect.name);
        plugin->setAttribute ("format", effect.format);
        plugin->setAttribute ("manufacturer", effect.manufacturer);
        plugin->setAttribute ("version", effect.version);
        plugin->setAttribute ("file", "C:\\Old Folder\\" + effect.name + ".dll");
        plugin->setAttribute ("uid", effect.uid);

        const auto key = effect.name + effect.version + effect.format;

        if (effect.order.isNotEmpty())
            addValue ("plugin-order-" + key, effect.order);

        if (effect.bypass.isNotEmpty())
            addValue ("plugin-bypass-" + key, effect.bypass);

        if (effect.state.isNotEmpty())
            addValue ("plugin-state-" + key, effect.state);
    }

    return root.toString();
}

PluginCatalog catalogOf (const std::vector<juce::PluginDescription>& plugins)
{
    PluginCatalog catalog;

    for (const auto& plugin : plugins)
        catalog.put ({ { plugin.fileOrIdentifier, plugin.pluginFormatName, "1" }, ScanOutcome::ok, { plugin } });

    return catalog;
}

juce::PluginDescription installed (const juce::String& name, const juce::String& format, const juce::String& version,
                                   const juce::String& path, int legacyUid = 0x1a2b3c4d)
{
    juce::PluginDescription plugin;
    plugin.name = plugin.descriptiveName = name;
    plugin.pluginFormatName = format;
    plugin.version = version;
    plugin.manufacturerName = "Test Vendor";
    plugin.fileOrIdentifier = path;
    plugin.deprecatedUid = legacyUid;
    plugin.uniqueId = 0x55555555;
    return plugin;
}

class ImportTests final : public juce::UnitTest
{
public:
    ImportTests() : UnitTest ("Light Host import", "Import") {}

    void runTest() override
    {
        verifyEqualizer();
        verifyOrder();
        verifyMissingValues();
        verifyKeys();
        verifyHostileInput();
        verifyMatching();
        verifyFileIsOnlyRead();
        verifyStateReachesTheSound();
    }

    void verifyEqualizer()
    {
        beginTest ("Equalizer APO: match devices and scanned modules, preserve order, bypass and settings");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("config.txt");
        const juce::String one = "{11111111-2222-3333-4444-555555555555}", two = "{11111111-2222-3333-4444-555555555556}";
        const auto text = "# Device: old " + two + "\n# VSTPlugin: Library x.dll\nDevice: A " + one + "; B " + two
            + "\nVSTPlugin: Library \"Gain 1.dll\" ChunkData \"AQID\"\n# VSTPlugin: Library \"Gain 1.dll\" \"Input Gain\" 0.3"
              "\nVSTPlugin: Library missing.dll\nVSTPlugin: Library invalid.dll ChunkData $$$\nInclude: more.txt\nVSTPlugin: Library ignored.dll";
        expect (file.replaceWithText (text, false, false, "\n"));
        const auto catalog = catalogOf ({ installed ("Gain", "VST", "1", "C:\\Test\\Gain 1.dll") });
        const auto result = EqualizerImport::read (file, catalog, { { "render." + one, "Out A" }, { "render." + two, "Out B" } });
        expect (file.loadFileAsString() == text);
        expectEquals (result.groups, 1);
        expectEquals (result.enabled, 2);
        expectEquals (result.skipped, 3);
        expect (result.drafts.size() == 2 && result.drafts[0].effects.size() == 3);
        if (result.drafts.size() != 2 || result.drafts[0].effects.size() != 3)
            return;
        const auto& effects = result.drafts[0].effects;
        expect (result.drafts[0].groupId.isNotEmpty() && result.drafts[0].groupId == result.drafts[1].groupId);
        expect (effects[0].id != result.drafts[1].effects[0].id && effects[0].plugin.name == "Gain");
        expect (effects[0].state.getSize() == 63 && PluginHost::isKnownState (effects[0].plugin, effects[0].state));
        expect (effects[1].bypassed && ! effects[1].state.isEmpty());
        expect (effects[2].suspended && effects[2].plugin.fileOrIdentifier.isEmpty());

        beginTest ("Conditional device selections never become unconditional chains");
        expect (file.replaceWithText ("If: condition\nDevice: A " + one + "\nVSTPlugin: Library x.dll\nElse:\nDevice: B " + two
                                      + "\nVSTPlugin: Library y.dll\nEndIf:\nDevice: B " + two + "\nVSTPlugin: Library \"Gain 1.dll\""));
        const auto plain = EqualizerImport::read (file, catalog, { { "render." + one, "Out A" }, { "render." + two, "Out B" } });
        expect (plain.drafts.size() == 1 && plain.drafts.front().device.id == "render." + two && plain.missing.isEmpty());
    }

private:
    lighthost::Chain parsed (const juce::String& text)
    {
        lighthost::Chain chain;
        const auto result = lighthost::parse (text, chain);
        expect (result.wasOk(), result.getErrorMessage());
        return chain;
    }

    juce::String orderOf (const std::vector<juce::String>& orders)
    {
        std::vector<FakeEffect> effects;

        // Stored in reverse, so that the file order cannot be mistaken for the playing order.
        for (auto index = orders.size(); index-- > 0;)
            effects.push_back ({ .name = "E" + juce::String (static_cast<int> (index)), .order = orders[index] });

        juce::String names;

        for (const auto& effect : parsed (settingsFile (effects)).effects)
            names << effect.original.name << " ";

        return names.trim();
    }

    void verifyOrder()
    {
        beginTest ("Order: gaps and Unix times");
        expectEquals (orderOf ({ "1", "2", "3", "5", "6", "8", "9", "10" }), juce::String ("E0 E1 E2 E3 E4 E5 E6 E7"));
        expectEquals (orderOf ({ "1", "2", "3", "4", "5", "6", "7", "8", "9", "1797897834" }),
                      juce::String ("E0 E1 E2 E3 E4 E5 E6 E7 E8 E9"));

        beginTest ("Order: missing or invalid values go last, equal ones keep the file order");
        const auto chain = parsed (settingsFile ({ { .name = "none" }, { .name = "text", .order = "abc" }, { .name = "b", .order = "4" },
                                                   { .name = "c", .order = "4" }, { .name = "a", .order = "2" } }));
        juce::StringArray names;

        for (const auto& effect : chain.effects)
            names.add (effect.original.name);

        expectEquals (names.joinIntoString (" "), juce::String ("a b c none text"));
        expect (chain.effects[0].hasOrder && ! chain.effects[3].hasOrder && ! chain.effects[4].hasOrder);
    }

    void verifyMissingValues()
    {
        beginTest ("Missing bypass and state");
        const auto chain = parsed (settingsFile ({ { .name = "plain", .order = "1" }, { .name = "off", .order = "2", .bypass = "1" } }));
        expect (! chain.effects[0].bypassed && chain.effects[1].bypassed);
        expect (chain.effects[0].stateStatus == StateStatus::absent);

        beginTest ("Damaged state is reported and not decoded");
        const auto good = vst2State().toBase64Encoding();

        for (const auto& bad : { juce::String ("nonsense"), good.dropLastCharacters (3), "99999999999." + good,
                                 good.replaceSection (8, 1, "*"), juce::MemoryBlock ("unknown container", 17).toBase64Encoding() })
        {
            const auto broken = parsed (settingsFile ({ { .name = "x", .format = "VST", .state = bad } }));
            expect (broken.effects[0].stateStatus == StateStatus::damaged, bad.substring (0, 20));
        }

        expect (parsed (settingsFile ({ { .name = "x", .format = "VST", .state = good } })).effects[0].stateStatus == StateStatus::present);
        expect (parsed (settingsFile ({ { .name = "x", .format = "VST3", .state = good } })).effects[0].stateStatus == StateStatus::damaged,
                "a VST2 container for a VST3 effect");
    }

    void verifyKeys()
    {
        beginTest ("Same name in both formats uses separate keys");
        const auto both = parsed (settingsFile ({ { .name = "Same", .format = "VST", .order = "2", .bypass = "1" },
                                                  { .name = "Same", .format = "VST3", .order = "1" } }));
        expectEquals (both.effects[0].original.pluginFormatName, juce::String ("VST3"));
        expect (! both.effects[0].bypassed && both.effects[1].bypassed);
        expect (! both.effects[0].keyConflict && ! both.effects[1].keyConflict);

        beginTest ("Two instances with one key are marked");
        const auto twins = parsed (settingsFile ({ { .name = "Twin", .order = "1" }, { .name = "Twin", .order = "1" }, { .name = "Other" } }));
        expect (twins.effects[0].keyConflict && twins.effects[1].keyConflict && ! twins.effects[2].keyConflict);
    }

    void verifyHostileInput()
    {
        beginTest ("Files that are not settings are refused");
        lighthost::Chain chain;
        expect (lighthost::parse ("", chain).failed());
        expect (lighthost::parse ("<html><body/></html>", chain).failed());
        expect (lighthost::parse (settingsFile ({}), chain).failed());
        expect (lighthost::parse (juce::String::repeatedString ("<PROPERTIES>", 100000), chain).failed(), "nesting");
        expect (lighthost::parse ("<!DOCTYPE x [<!ENTITY a SYSTEM \"file:///C:/Windows/win.ini\">]><PROPERTIES>&a;</PROPERTIES>", chain).failed(),
                "external entity");
    }

    void verifyMatching()
    {
        const auto matchFor = [this] (const FakeEffect& effect, const std::vector<juce::PluginDescription>& plugins)
        {
            return lighthost::match (parsed (settingsFile ({ effect })).effects.front(), catalogOf (plugins));
        };

        beginTest ("Matching: version, format and product must agree");
        const FakeEffect original { .name = "Comp 2", .version = "2.1" };
        expect (matchFor (original, { installed ("Comp 2", "VST3", "2.1", "D:\\a.vst3") }).status == MatchStatus::found);
        expect (matchFor (original, { installed ("Comp 2", "VST3", "2.5", "D:\\a.vst3") }).status == MatchStatus::otherVersion);
        expect (matchFor (original, { installed ("Comp 2", "VST", "2.1", "D:\\a.dll") }).status == MatchStatus::missing);
        expect (matchFor (original, { installed ("Comp 3", "VST3", "2.1", "D:\\a.vst3") }).status == MatchStatus::missing);

        beginTest ("Matching: two copies are ambiguous unless one is the original file");
        expect (matchFor (original, { installed ("Comp 2", "VST3", "2.1", "D:\\a.vst3"), installed ("Comp 2", "VST3", "2.1", "E:\\a.vst3") }).status
                == MatchStatus::ambiguous);
        const auto exact = matchFor (original, { installed ("Comp 2", "VST3", "2.1", "D:\\a.vst3"),
                                                 installed ("Comp 2", "VST3", "2.1", "C:\\old folder\\comp 2.dll") });
        expect (exact.status == MatchStatus::found);
        expectEquals (exact.candidates.front().fileOrIdentifier, juce::String ("C:\\old folder\\comp 2.dll"));

        beginTest ("A missing plugin keeps its position, flags and state");
        const auto effect = parsed (settingsFile ({ { .name = "Gone", .format = "VST", .bypass = "1", .state = vst2State().toBase64Encoding() } })).effects.front();
        const auto record = lighthost::makeRecord (effect, nullptr);
        expect (record.bypassed && record.state == vst2State() && record.plugin.name == "Gone");
    }

    void verifyFileIsOnlyRead()
    {
        beginTest ("The settings file is not changed; a missing one is an error");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("Light Host.settings");
        file.replaceWithText (settingsFile ({ { .name = "A", .order = "1" } }));
        const auto before = file.loadFileAsString();
        const auto time = file.getLastModificationTime();

        juce::String text;
        expect (lighthost::readStableText (file, text).wasOk());
        expectEquals (parsed (text).effects.size(), size_t { 1 });
        expectEquals (file.loadFileAsString(), before);
        expect (file.getLastModificationTime() == time);
        expect (lighthost::readStableText (folder.path.getChildFile ("none"), text).failed());

        beginTest ("A file that keeps growing is refused");
        file.replaceWithText (before.dropLastCharacters (30));
        expect (lighthost::readStableText (file, text).failed());
    }

    /** From an instance through the Light Host file into a new instance. */
    void verifyStateReachesTheSound()
    {
        PluginHost host;

        for (const auto& [format, path] : { std::pair (PluginHost::vst2FormatName, juce::String (TEST_VST2_DIR) + "/TestGain.dll"),
                                            std::pair (PluginHost::vst3FormatName, juce::String (TEST_VST3_PATH)) })
        {
            beginTest (juce::String (format) + ": imported state restores the parameter");
            juce::OwnedArray<juce::PluginDescription> found;
            host.describe (format, juce::File (path).getFullPathName(), found);
            expect (! found.isEmpty());

            if (found.isEmpty())
                continue;

            const auto& description = *found.getFirst();
            if (description.pluginFormatName == PluginHost::vst2FormatName)
            {
                beginTest ("Equalizer APO: apply named controls only when all names match");
                const test::TemporaryFolder folder;
                const auto file = folder.path.getChildFile ("config.txt");
                const juce::String guid = "{11111111-2222-3333-4444-555555555555}";
                expect (file.replaceWithText ("Device: Output " + guid + "\nVSTPlugin: Library TestGain.dll Amount 0.8125"
                                              "\nVSTPlugin: Library TestGain.dll Amount 0.8125 Unknown 0.1"));
                auto result = EqualizerImport::read (file, catalogOf ({ description }), { { "render." + guid, "Output" } });
                CaptureHost engine ("Local\\ImportTest");
                EffectRack rack (engine);
                expect (result.drafts.size() == 1 && rack.setRecords (std::move (result.drafts.front().effects)) && rack.size() == 2);
                if (rack.size() == 2)
                {
                    rack.loadNext();
                    rack.loadNext();
                    expect (rack[0].isLoaded() && rack[1].isLoaded());
                    if (rack[0].isLoaded() && rack[1].isLoaded())
                    {
                        expectWithinAbsoluteError (rack[0].processor()->getParameters()[0]->getValue(), 0.8125f, 0.0001f);
                        expect (rack[1].record.bypassed && rack[1].processor()->getParameters()[0]->getValue() != 0.8125f);
                    }
                }
            }
            juce::String error;
            juce::MemoryBlock state;

            if (auto source = host.create (description, 48000.0, 480, error))
            {
                source->prepareToPlay (48000.0, 480);
                source->getParameters()[0]->setValueNotifyingHost (0.8125f);
                source->getStateInformation (state);
            }

            const auto chain = parsed (settingsFile ({ { .name = description.name, .format = format, .version = description.version,
                                                         .state = state.toBase64Encoding(), .manufacturer = description.manufacturerName,
                                                         .uid = juce::String::toHexString (description.deprecatedUid) } }));
            const auto match = lighthost::match (chain.effects[0], catalogOf ({ description }));
            expect (match.status == MatchStatus::found);

            if (match.candidates.empty())
                continue;

            const auto record = lighthost::makeRecord (chain.effects[0], &match.candidates.front());

            if (auto restored = host.create (record.plugin, 48000.0, 480, error))
            {
                restored->prepareToPlay (48000.0, 480);
                restored->setStateInformation (record.state.getData(), static_cast<int> (record.state.getSize()));
                expectWithinAbsoluteError (restored->getParameters()[0]->getValue(), 0.8125f, 0.0001f);
            }
            else
            {
                expect (false, error);
            }
        }
    }

    static juce::MemoryBlock vst2State()
    {
        return { "CcnK....FBCh....some opaque plugin data", 39 };
    }
};

ImportTests importTests;

} // namespace
