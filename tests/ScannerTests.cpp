#include "TestSupport.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginScanner.h"

#include <windows.h>

#include <tlhelp32.h>

namespace
{

int runningChildren()
{
    const auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);
    auto count = 0;

    for (auto more = Process32FirstW (snapshot, &entry); more; more = Process32NextW (snapshot, &entry))
        count += entry.th32ParentProcessID == GetCurrentProcessId() ? 1 : 0;

    CloseHandle (snapshot);
    return count;
}

class ScannerTests final : public juce::UnitTest
{
public:
    ScannerTests() : UnitTest ("Scanner", "Scanner") {}

    void runTest() override
    {
        const auto vst2 = juce::File (TEST_VST2_DIR);
        const auto vst3 = juce::File (TEST_VST3_PATH);

        beginTest ("Finds plugins in several roots without duplicates");
        const test::TemporaryFolder folder;
        const auto root = folder.path;
        const auto common = root.getChildFile ("VST3");
        const auto steinberg = root.getChildFile ("Steinberg").getChildFile ("VstPlugins");
        const auto plugins = root.getChildFile ("VstPlugins");
        const auto custom = root.getChildFile ("Custom");
        expect (vst2.getChildFile ("TestGain.dll").copyFileTo (makeParent (plugins.getChildFile ("NorthWind/x64/TestGain.dll"))));
        expect (vst2.getChildFile ("CrashingPlugin.dll").copyFileTo (makeParent (steinberg.getChildFile ("Crash.DLL"))));
        expect (vst2.getChildFile ("HangingPlugin.dll").copyFileTo (makeParent (steinberg.getChildFile ("Hang.dll"))));
        expect (vst3.isDirectory() ? vst3.copyDirectoryTo (makeParent (common.getChildFile ("Maker/Test Gain.vst3")))
                                   : vst3.copyFileTo (makeParent (common.getChildFile ("Maker/Test Gain.vst3"))));
        expect (vst2.getChildFile ("TestGain.dll").copyFileTo (common.getChildFile ("Support.dll")));
        makeParent (custom.getChildFile ("not a plugin.dll")).replaceWithText ("text");
        copyWithMachine (vst2.getChildFile ("TestGain.dll"), custom.getChildFile ("Old32.dll"), IMAGE_FILE_MACHINE_I386);

        const std::vector<PluginFolder> folders { { common.getFullPathName() },
                                                  { steinberg.getFullPathName() },
                                                  { plugins.getFullPathName() },
                                                  { plugins.getChildFile ("NorthWind").getFullPathName().toUpperCase() },
                                                  { custom.getFullPathName() },
                                                  { root.getChildFile ("missing").getFullPathName() } };
        const auto never = [] { return false; };
        const auto candidates = findPluginCandidates (folders, never);
        expectEquals (candidates.size(), size_t { 6 });

        auto disabled = folders;
        disabled[1].enabled = false;
        expectEquals (findPluginCandidates (disabled, never).size(), size_t { 4 });

        beginTest ("A whole drive is not scanned");
        expect (isWholeDrive (juce::File ("C:\\")) && ! isWholeDrive (root));
        expect (findPluginCandidates ({ { "C:\\" } }, never).empty());

        beginTest ("Crashing, hanging and 32-bit files do not stop the scan");
        const auto executable = juce::File (TEST_APP_PATH);
        PluginScanner scanner (executable, 6000);
        PluginCatalog catalog;
        auto finished = 0;
        scanner.onFinished = [&] (PluginCatalog result) { catalog = std::move (result); ++finished; };
        size_t foundEarly = 0;
        scanner.onProgress = [&]
        {
            if (scanner.isScanning() && scanner.progress().current == "Hang")
                foundEarly = scanner.catalogSoFar().vendors().size();
        };
        scanner.start ({}, folders, PluginScanner::Mode::changedFiles);
        expect (scanner.isScanning());
        expect (test::pumpUntil ([&] { return finished == 1; }, 30000));
        expect (! scanner.isScanning());
        expectEquals (foundEarly, size_t { 2 }, "built-ins and other plugins can be used while one plugin hangs");

        const auto outcome = [&catalog] (const juce::File& file)
        {
            const auto* module = catalog.find (file.getFullPathName());
            return module == nullptr ? -1 : static_cast<int> (module->outcome);
        };
        expectEquals (outcome (steinberg.getChildFile ("Crash.DLL")), static_cast<int> (ScanOutcome::crashed));
        expectEquals (outcome (steinberg.getChildFile ("Hang.dll")), static_cast<int> (ScanOutcome::timedOut));
        expectEquals (outcome (custom.getChildFile ("Old32.dll")), static_cast<int> (ScanOutcome::wrongArchitecture));
        expectEquals (outcome (plugins.getChildFile ("NorthWind/x64/TestGain.dll")), static_cast<int> (ScanOutcome::ok));
        expectEquals (outcome (common.getChildFile ("Maker/Test Gain.vst3")), static_cast<int> (ScanOutcome::ok));
        expectEquals (catalog.problems().size(), size_t { 4 });
        expectEquals (runningChildren(), 0);

        beginTest ("Vendors are grouped and searchable");
        const auto vendors = catalog.vendors();
        expectEquals (vendors.size(), size_t { 2 });
        expectEquals (vendors.back().plugins.size(), size_t { 2 });
        expectEquals (catalog.vendors ("test vendor").size(), size_t { 1 });
        expectEquals (catalog.vendors ("GAIN").size(), size_t { 1 });
        expect (catalog.vendors ("nothing like this").empty());
        verifyVendorNames();

        beginTest ("Of the unchanged files only the crashed one is checked again");
        auto highestTotal = 0;
        scanner.onProgress = [&] { highestTotal = juce::jmax (highestTotal, scanner.progress().total); };
        scanner.start (catalog, folders, PluginScanner::Mode::changedFiles);
        expect (test::pumpUntil ([&] { return finished == 2; }, 10000));
        expectEquals (highestTotal, 1);
        expectEquals (catalog.modules().size(), size_t { 6 });

        beginTest ("Cancelling keeps the previous catalogue and ends the child");
        scanner.start (catalog, folders, PluginScanner::Mode::everything);
        expect (test::pumpUntil ([&] { return scanner.progress().current == "Hang"; }, 20000));
        scanner.cancel();
        expect (test::pumpUntil ([&] { return finished == 3; }, 2000));
        expectEquals (catalog.modules().size(), size_t { 6 });
        expectEquals (outcome (steinberg.getChildFile ("Hang.dll")), static_cast<int> (ScanOutcome::timedOut));
        expectEquals (runningChildren(), 0);

        beginTest ("A single file can be checked again; removed files disappear");
        scanner.startSingle (catalog, { steinberg.getChildFile ("Crash.DLL").getFullPathName(), PluginHost::vst2FormatName, {} });
        expect (test::pumpUntil ([&] { return finished == 4; }, 10000));
        expectEquals (catalog.modules().size(), size_t { 6 });
        steinberg.getChildFile ("Hang.dll").deleteFile();
        scanner.start (catalog, folders, PluginScanner::Mode::changedFiles);
        expect (test::pumpUntil ([&] { return finished == 5; }, 10000));
        expectEquals (catalog.modules().size(), size_t { 5 });

        beginTest ("The cache survives saving; a damaged one is empty");
        const auto cache = root.getChildFile ("cache").getChildFile ("plugins.xml");
        expect (catalog.save (cache).wasOk());
        const auto loaded = PluginCatalog::load (cache);
        expectEquals (loaded.modules().size(), catalog.modules().size());
        expectEquals (loaded.vendors().back().plugins.size(), size_t { 2 });
        cache.replaceWithText ("<CATALOG version=\"1\"><MODULE");
        expect (PluginCatalog::load (cache).isEmpty());

        beginTest ("Destroying the scanner during a scan leaves no child behind");
        expect (vst2.getChildFile ("HangingPlugin.dll").copyFileTo (steinberg.getChildFile ("Hang.dll")));
        {
            PluginScanner temporary (executable, 30000);
            temporary.start ({}, { { steinberg.getFullPathName() } }, PluginScanner::Mode::everything);
            expect (test::pumpUntil ([&] { return temporary.progress().current == "Hang"; }, 10000));
        }
        expect (test::pumpUntil ([] { return runningChildren() == 0; }, 2000));

        beginTest ("A fast scan delivers its catalogue exactly once");
        PluginScanner quick (executable);
        auto deliveries = 0;
        quick.onFinished = [&] (PluginCatalog result)
        {
            ++deliveries;
            expectEquals (result.modules().size(), size_t { 1 });
        };
        for (auto i = 1; i <= 20; ++i)
        {
            quick.startSingle ({}, { custom.getChildFile ("Old32.dll").getFullPathName(), PluginHost::vst2FormatName, {} });
            expect (test::pumpUntil ([&] { return ! quick.isScanning(); }, 2000));
            expectEquals (deliveries, i);
        }
    }

private:
    static juce::File makeParent (const juce::File& file)
    {
        file.getParentDirectory().createDirectory();
        return file;
    }

    static void copyWithMachine (const juce::File& source, const juce::File& target, WORD machine)
    {
        juce::MemoryBlock data;
        source.loadFileAsData (data);
        const auto headerOffset = reinterpret_cast<const IMAGE_DOS_HEADER*> (data.getData())->e_lfanew;
        data.copyFrom (&machine, headerOffset + 4, sizeof (machine));
        target.replaceWithData (data.getData(), data.getSize());
    }

    void verifyVendorNames()
    {
        PluginCatalog catalog;
        const auto add = [&catalog] (const juce::String& pluginName, const juce::String& vendor)
        {
            juce::PluginDescription plugin;
            plugin.name = pluginName;
            plugin.manufacturerName = vendor;
            plugin.pluginFormatName = "VST3";
            plugin.fileOrIdentifier = "C:\\" + pluginName;
            catalog.put ({ { plugin.fileOrIdentifier, "VST3", "" }, ScanOutcome::ok, { plugin } });
        };
        add ("Nameless", "");
        add ("Northwind B", "Northwind");
        add ("A", "NorthWind ");
        add ("Acme Pro 10", "Acme");
        add ("Pro 9", "Acme");

        const auto vendors = catalog.vendors();
        expectEquals (vendors.size(), size_t { 4 });
        expectEquals (vendors[1].name, juce::String ("Acme"));
        expectEquals (shortName (vendors[1].plugins[1]), juce::String ("Pro 10"));
        expectEquals (vendors[2].plugins.size(), size_t { 2 });
        expect (vendors[3].name.isEmpty());
    }
};

ScannerTests scannerTests;

} // namespace
