#include "TestSupport.h"
#include "app/AppController.h"
#include "app/Strings.h"

#include <windows.h>

#include <shlobj.h>
#include <wrl/client.h>

namespace
{

using Choice = AppController::SafeStartChoice;
using Status = AppController::Status;

class AppTests final : public juce::UnitTest
{
public:
    AppTests() : UnitTest ("Application", "App") {}

    void runTest() override
    {
        beginTest ("The test effects are found");
        PluginHost host;

        for (const auto& [format, path] : { std::pair (PluginHost::vst2FormatName, juce::String (TEST_VST2_DIR) + "/TestGain.dll"),
                                            std::pair (PluginHost::vst3FormatName, juce::String (TEST_VST3_PATH)) })
        {
            juce::OwnedArray<juce::PluginDescription> found;
            host.describe (format, juce::File (path).getFullPathName(), found);
            expect (! found.isEmpty());

            if (found.isEmpty())
                return;

            plugins.push_back (*found.getFirst());
        }

        verifyChainAndRestart();
        verifyEditors();
        verifyProfiles();
        verifyMissingPlugin();
        verifyRejectedState();
        verifySafeStart();
        verifyUnattendedDecisions();
        verifyWaitingForDevices();
        verifyStartupEntry();
        verifyRestartCycles();
    }

private:
    struct App
    {
        explicit App (const juce::File& root, double waitSeconds = 60.0)
            : controller (std::make_unique<AppController> (AppController::Options {
                  { root.getChildFile ("data") }, root.getChildFile ("startup"), juce::File (TEST_APP_PATH), waitSeconds }))
        {
            controller->launch();
            test::pumpUntil ([this] { return controller->loadingEffect().isEmpty(); }, 10000);
            test::pumpMessages (50);
        }

        AppController* operator->() const { return controller.get(); }

        juce::AudioProcessorParameter& gain (int index) const
        {
            return *controller->chain()[index].processor()->getParameters()[0];
        }

        juce::String id (int index) const { return controller->chain()[index].record.id; }

        std::unique_ptr<AppController> controller;
    };

    void verifyChainAndRestart()
    {
        beginTest ("Two instances of one effect stay independent across a restart");
        const test::TemporaryFolder folder;
        juce::StringArray ids;
        {
            App app (folder.path);
            expect (app->activeProfileId().isEmpty());

            for (const auto index : { 0, 0, 1, 1 })
                app->addEffect (plugins[static_cast<size_t> (index)], app->chain().size());

            expectEquals (app->chain().size(), 4);

            for (int index = 0; index < 4; ++index)
                app.gain (index).setValueNotifyingHost (0.2f * static_cast<float> (index + 1));

            expect (app->hasUnsavedChanges());
            app->setBypassed (app.id (1), true);
            app->moveEffect (app.id (3), 0);
            app->moveEffect (app.id (1), 99);

            for (int index = 0; index < 4; ++index)
                ids.add (app.id (index));

            expect (test::pumpUntil ([&] { return ! app->hasUnsavedChanges(); }, 3000), "saved without being asked");
        }
        {
            App app (folder.path);
            expectEquals (app->chain().size(), 4);
            expect (! app->notice().has_value() && ! app->safeStartOffer().has_value());
            const float expected[] { 0.8f, 0.4f, 0.6f, 0.2f };

            for (int index = 0; index < 4; ++index)
            {
                expectEquals (app.id (index), ids[index]);
                expect (app->chain()[index].isLoaded(), app->chain()[index].problem);
                expectWithinAbsoluteError (app.gain (index).getValue(), expected[index], 0.001f);
                expect (app->chain()[index].record.bypassed == (index == 1));
            }

            expectEquals (app->chain().activeCount(), 3);
            app->setAllBypassed (true);
            expectEquals (app->chain().activeCount(), 0);
            app->setAllBypassed (false);
            expect (app->chain()[1].record.bypassed && app->chain().activeCount() == 3, "individual flags survive");
        }

        beginTest ("2400 samples of latency are 50 ms; bypass removes them");
        App app (folder.path);
        auto latencyParameter = -1;
        auto& first = *app->chain()[0].processor();

        for (int index = 0; index < first.getParameters().size(); ++index)
            if (first.getParameters()[index]->getName (64).containsIgnoreCase ("latency"))
                latencyParameter = index;

        expect (latencyParameter >= 0, "the test effect has a latency parameter");

        if (latencyParameter >= 0)
        {
            first.getParameters()[latencyParameter]->setValueNotifyingHost (0.5f);
            juce::AudioBuffer<float> buffer (2, 480);
            juce::MidiBuffer midi;
            buffer.clear();
            first.prepareToPlay (48000.0, 480);
            first.processBlock (buffer, midi);
            expect (test::pumpUntil ([&] { return app->chain().latencySamples() == 2400; }, 1000));
            expectWithinAbsoluteError (1000.0 * app->chain().latencySamples() / 48000.0, 50.0, 1e-9);
            app->setBypassed (app.id (0), true);
            expectEquals (app->chain().latencySamples(), 0);
        }
    }

    void verifyEditors()
    {
        beginTest ("One editor per instance; it closes with its effect");
        const test::TemporaryFolder folder;
        App app (folder.path);

        for (const auto index : { 0, 1, 1 })
            app->addEffect (plugins[static_cast<size_t> (index)], app->chain().size());

        const auto window = [&app] (int index) { return app->chain()[index].editorWindow.get(); };

        for (int index = 0; index < 3; ++index)
            app->openEditor (app.id (index));

        test::pumpMessages (100);
        expect (window (0) != nullptr && window (1) != nullptr && window (2) != nullptr && window (1) != window (2));
        const auto* second = window (1);
        app->openEditor (app.id (1));
        expect (window (1) == second, "the same window again");

        const auto movedId = app.id (1);
        app->moveEffect (movedId, 0);
        expect (window (0) == second, "moving keeps the window");
        app->removeEffect (movedId);
        test::pumpMessages (50);
        expectEquals (app->chain().size(), 2);

        // Closing through the title bar.
        auto* remaining = dynamic_cast<juce::DocumentWindow*> (window (0));
        expect (remaining != nullptr);

        if (remaining != nullptr)
            remaining->closeButtonPressed();

        expect (test::pumpUntil ([&] { return window (0) == nullptr; }, 1000));

        app->createProfile ("Second");
        test::pumpMessages (100);
        expectEquals (app->chain().size(), 0);
    }

    void verifyProfiles()
    {
        beginTest ("Profiles: switch, save as, rename, delete");
        const test::TemporaryFolder folder;
        App app (folder.path);
        app->addEffect (plugins[0], 0);
        app.gain (0).setValueNotifyingHost (0.3f);
        app->renameProfile ("One");
            expectEquals (app->activeProfileName(), juce::String ("One"));
            app->renameProfile ("ONE");
            expectEquals (app->activeProfileName(), juce::String ("ONE"), "its own name is free");
            app->renameProfile ("One");
        const auto one = app->activeProfileId();
        app->saveProfileAs ("Two");
        const auto two = app->activeProfileId();
        expect (one != two);
        app.gain (0).setValueNotifyingHost (0.9f);
        app->openEditor (app.id (0));

        const auto switchTo = [&app] (const juce::String& id)
        {
            app->switchProfile (id);
            test::pumpUntil ([&app] { return app->loadingEffect().isEmpty(); }, 10000);
            test::pumpMessages (50);
        };
        const auto* plugin = app->chain()[0].processor();
        switchTo (one);
        expect (app->chain()[0].processor() == plugin, "the plugin is taken over, not created again");
        expect (app->chain()[0].editorWindow == nullptr, "its editor belonged to the other profile");
        expectWithinAbsoluteError (app.gain (0).getValue(), 0.3f, 0.001f);
        switchTo (two);
        expectWithinAbsoluteError (app.gain (0).getValue(), 0.9f, 0.001f);
        expectEquals (app->profiles().size(), size_t { 2 });

        app->createProfile ("Three");
        const auto three = app->activeProfileId();
        app->addEffect (plugins[1], 0);
        switchTo (two);
        expect (app->chain().size() == 1 && app->chain()[0].isLoaded(), "a different chain replaces the old one");
        expectWithinAbsoluteError (app.gain (0).getValue(), 0.9f, 0.001f);
        switchTo (three);
        expect (app->chain().size() == 1 && app->chain()[0].record.plugin.pluginFormatName == PluginHost::vst3FormatName);
        app->deleteActiveProfile();
        test::pumpMessages (100);
        switchTo (two);

        app.gain (0).setValueNotifyingHost (0.7f);
        app->saveProfile();
        expect (! app->hasUnsavedChanges() && app->notice().has_value() && ! app->notice()->isError);
        app.gain (0).setValueNotifyingHost (0.9f);
        app->saveProfile();
        app->deleteActiveProfile();
        test::pumpMessages (100);
        expectEquals (app->profiles().size(), size_t { 1 });
        expectEquals (app->activeProfileName(), juce::String ("One"));
        app->deleteActiveProfile();
        test::pumpMessages (100);
        expect (app->profiles().empty() && app->activeProfileId().isEmpty() && app->chain().size() == 0);
    }

    void verifyMissingPlugin()
    {
        beginTest ("A missing DLL keeps its place and its settings");
        const test::TemporaryFolder folder;
        const auto dll = folder.path.getChildFile ("plugins").getChildFile ("TestGain.dll");
        dll.getParentDirectory().createDirectory();
        juce::File (plugins[0].fileOrIdentifier).copyFileTo (dll);
        auto movable = plugins[0];
        movable.fileOrIdentifier = dll.getFullPathName();
        {
            App app (folder.path);
            app->addEffect (movable, 0);
            app->addEffect (plugins[1], 1);
            app.gain (0).setValueNotifyingHost (0.7f);
        }
        const auto hidden = dll.getSiblingFile ("hidden");
        expect (dll.moveFileTo (hidden));
        {
            App app (folder.path);
            expect (! app->chain()[0].isLoaded() && app->chain()[0].problem.isNotEmpty() && app->chain()[1].isLoaded());
            expect (app->notice().has_value());
            app->start();
            expect (app->status() == Status::stopped);
            expect (app->notice()->action == AppController::NoticeAction::startAnyway);
            app->moveEffect (app.id (0), 1);
            app->moveEffect (app.id (1), 0);
        }
        expect (hidden.moveFileTo (dll));
        App app (folder.path);
        expect (app->chain()[0].isLoaded());
        expectWithinAbsoluteError (app.gain (0).getValue(), 0.7f, 0.001f);
    }

    void verifyRejectedState()
    {
        beginTest ("Imported states: confirmed, and unreadable data is kept");
        const test::TemporaryFolder folder;
        App app (folder.path);
        app->addEffect (plugins[0], 0);
        app.gain (0).setValueNotifyingHost (0.6f);
        app->renameProfile ("Source");
        auto good = app->chain()[0].record;
        expect (! good.state.isEmpty());
        good.verifyState = true;
        auto bad = good;
        bad.id = "bad";
        bad.state = juce::MemoryBlock ("not a container", 15);
        app->createProfile ("Imported", { good, bad });
        test::pumpUntil ([&app] { return app->loadingEffect().isEmpty(); }, 10000);
        test::pumpMessages (50);
        expect (app->chain()[0].stateTransfer == EffectInstance::StateTransfer::confirmed);
        expect (app->chain()[1].stateTransfer == EffectInstance::StateTransfer::rejected);
        app->openEditor ("bad");
        test::pumpMessages (50);
        app->saveProfileAs ("Copy");
        expect (app->chain()[1].record.state == bad.state, "factory settings do not replace it");
        app.gain (1).setValueNotifyingHost (0.1f);
        app->saveProfileAs ("Copy 2");
        expect (app->chain()[1].record.state != bad.state, "the user's own settings do");
    }

    void verifySafeStart()
    {
        beginTest ("After an interrupted run nothing is loaded until the user decides");
        const test::TemporaryFolder folder;
        juce::String suspect;
        {
            App app (folder.path);
            app->addEffect (plugins[0], 0);
            app->addEffect (plugins[1], 1);
            app->setStartProcessing (true);
            suspect = app.id (1);
        }
        const auto marker = folder.path.getChildFile ("data").getChildFile ("session.json");
        const auto text = "{\"stage\": \"loading\", \"effectId\": \"" + suspect + "\", \"effectName\": \"Suspect\"}";

        marker.replaceWithText (text);
        {
            App app (folder.path);
            expect (app->safeStartOffer().has_value() && app->safeStartOffer()->effectName == "Suspect");
            expect (! app->chain()[0].isLoaded() && ! app->chain()[1].isLoaded());
            expect (app->status() == Status::stopped);
            app->resolveSafeStart (Choice::withoutPlugins);
            test::pumpMessages (200);
            expect (! app->chain()[0].isLoaded());
            app->runNoticeAction();
            test::pumpMessages (500);
            expect (app->chain()[0].isLoaded() && app->chain()[1].isLoaded());
        }
        marker.replaceWithText (text);
        {
            App app (folder.path);
            app->resolveSafeStart (Choice::withoutSuspect);
            test::pumpMessages (500);
            expect (app->chain()[0].isLoaded() && ! app->chain()[1].isLoaded());
        }
        {
            App app (folder.path);
            expect (! app->safeStartOffer().has_value());
            expect (app->chain()[0].isLoaded() && ! app->chain()[1].isLoaded(), "it stays off");
            app->reloadEffect (suspect);
            expect (! app->chain()[1].isLoaded() && app->notice().has_value(), "only scanned files are loaded");
        }
        PluginCatalog catalog;
        catalog.put ({ { plugins[1].fileOrIdentifier, plugins[1].pluginFormatName, {} }, ScanOutcome::ok, { plugins[1] } });
        expect (catalog.save (folder.path.getChildFile ("data").getChildFile ("cache").getChildFile ("plugins.xml")).wasOk());
        {
            App app (folder.path);
            app->reloadEffect (suspect);
            expect (app->chain()[1].isLoaded());
        }
    }

    void verifyUnattendedDecisions()
    {
        beginTest ("Unattended start: waits, starts once, gives up, can be cancelled");
        using Decision = UnattendedStart::Decision;
        UnattendedStart start (60.0);
        expect (start.check (0.0, { false, true, true }) == Decision::nothing, "never without being asked");

        start.begin (10.0);
        expect (start.check (10.5, { true, false, true }) == Decision::wait);
        expect (start.check (11.0, { false, true, false }) == Decision::wait);
        expect (start.check (40.0, { false, true, true }) == Decision::start, "the cable appeared late");
        expect (start.check (41.0, { false, true, true }) == Decision::nothing, "only once");

        start.begin (100.0);
        expect (start.check (159.9, { false, true, false }) == Decision::wait);
        expect (start.check (160.0, { false, true, false }) == Decision::giveUpDevices);
        expect (! start.isPending());

        start.begin (200.0);
        expect (start.check (201.0, { false, false, true }) == Decision::giveUpIncomplete);

        start.begin (300.0);
        start.cancel();
        expect (start.check (301.0, { false, true, true }) == Decision::nothing);
    }

    void verifyWaitingForDevices()
    {
        beginTest ("Missing devices: waiting, then Stop with a reason; a manual stop cancels");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("data").getChildFile ("settings.json");
        auto settings = Settings::defaults();
        settings.input = { "{0.0.1.00000000}.{missing-input}", "Test microphone" };
        settings.output = { "{0.0.0.00000000}.{missing-output}", "Test cable" };
        settings.muted = true;
        settings.startProcessing = true;
        expect (settings.save (file).wasOk());
        {
            App app (folder.path, 1.0);
            expect (app->status() == Status::stopped, "the route was never started by hand");
            expect (app->notice().has_value());
        }
        settings.confirmedStart = settings.startSignature();
        expect (settings.save (file).wasOk());
        {
            App app (folder.path, 1.0);
            expect (app->status() == Status::waiting);
            expect (test::pumpUntil ([&] { return app->status() == Status::stopped; }, 4000));
            expect (app->notice().has_value() && app->notice()->text.contains ("Test cable"));
            expect (app->appSettings().muted && ! app->audioState().isListening());
        }
        {
            App app (folder.path, 60.0);
            expect (app->status() == Status::waiting);
            app->stop();
            test::pumpMessages (1300);
            expect (app->status() == Status::stopped);
        }
    }

    void verifyStartupEntry()
    {
        beginTest ("The startup shortcut: one, verified, and only ours");
        const test::TemporaryFolder folder;
        const auto startupFolder = folder.path.getChildFile ("startup");
        startupFolder.createDirectory();
        const auto program = folder.path.getChildFile ("my folder").getChildFile ("VST Connector.exe");
        program.create();
        const auto foreign = startupFolder.getChildFile ("Other program.lnk");
        foreign.replaceWithText ("somebody else's");

        StartupEntry entry (startupFolder, program);
        expect (! entry.isEnabled());
        expect (entry.setEnabled (true).wasOk() && entry.setEnabled (true).wasOk());
        expect (entry.isEnabled());
        expectEquals (startupFolder.getNumberOfChildFiles (juce::File::findFiles), 2);
        expect (StartupEntry (startupFolder, program).isEnabled(), "survives a restart");

        // Some volumes do not generate 8.3 aliases.
        wchar_t shortPath[MAX_PATH] {};
        const auto length = GetShortPathNameW (program.getFullPathName().toWideCharPointer(), shortPath, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
            expect (StartupEntry (startupFolder, juce::File (juce::String (shortPath))).isEnabled(), "same program via its short path");

        const auto moved = folder.path.getChildFile ("new folder").getChildFile ("VST Connector.exe");
        moved.create();
        StartupEntry movedEntry (startupFolder, moved);
        expect (! movedEntry.isEnabled(), "points to the old folder");
        expect (movedEntry.setEnabled (true).wasOk() && movedEntry.isEnabled());
        expectEquals (startupFolder.getNumberOfChildFiles (juce::File::findFiles), 2);

        expect (movedEntry.setEnabled (false).wasOk() && ! movedEntry.isEnabled());
        expect (movedEntry.setEnabled (false).wasOk());
        expectEquals (foreign.loadFileAsString(), juce::String ("somebody else's"));

        const auto impostor = startupFolder.getChildFile ("VST Connector.lnk");
        impostor.replaceWithText ("not a shortcut");
        expect (entry.setEnabled (true).failed());
        expect (entry.setEnabled (false).wasOk());
        expectEquals (impostor.loadFileAsString(), juce::String ("not a shortcut"));

        StartupEntry nowhere (folder.path.getChildFile ("missing"), program);
        const auto result = nowhere.setEnabled (true);
        expect (result.failed() && result.getErrorMessage().isNotEmpty());
    }

    void verifyRestartCycles()
    {
        beginTest ("20 starts and exits, also during a scan");
        const test::TemporaryFolder folder;
        {
            App app (folder.path);
            app->addEffect (plugins[0], 0);
            app->addEffect (plugins[1], 1);
            app->setFolders ({ { juce::String (TEST_VST2_DIR) } });
        }
        for (int cycle = 0; cycle < 20; ++cycle)
        {
            App app (folder.path);
            expect (app->chain().size() == 2 && app->chain()[0].isLoaded() && app->chain()[1].isLoaded());
            expect (! app->safeStartOffer().has_value());

            if (cycle % 4 == 0)
            {
                app->scan (PluginScanner::Mode::everything);
                test::pumpMessages (100);
                expect (app->isScanning());
            }
        }
        expect (! folder.path.getChildFile ("data").getChildFile ("session.json").exists());
    }

    std::vector<juce::PluginDescription> plugins;
};

AppTests appTests;

} // namespace
