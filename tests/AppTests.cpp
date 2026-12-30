#include "TestSupport.h"
#include "app/AppController.h"
#include "app/DirectRoutes.h"
#include "app/Strings.h"
#include "audio/LiveProfile.h"
#include "plugins/BuiltinEffect.h"
#include "ui/EditorWindow.h"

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

        verifySlowFactory();
        verifyChainAndRestart();
        verifyUnload();
        verifyEditors();
        verifyApplicationEditors();
        verifyProfiles();
        verifyMissingPlugin();
        verifyRejectedState();
        verifySafeStart();
        verifyIndependentChains();
        verifySaveIsRepeated();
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

    void verifySlowFactory()
    {
        beginTest ("The message loop can switch profiles during a slow VST3 factory call");
        const test::TemporaryFolder folder;
        const AppPaths paths { folder.path.getChildFile ("data") };
        const ProfileStore store (paths.profiles());
        Profile slow, replacement;
        slow.name = "Slow";
        slow.effects.emplace_back().plugin = plugins[1];
        replacement.name = "Replacement";
        replacement.effects.emplace_back().plugin = plugins[0];
        expect (store.save (slow).wasOk() && store.save (replacement).wasOk());
        Settings settings;
        settings.activeProfileId = slow.id;
        expect (settings.save (paths.settings()).wasOk());

        const auto suffix = juce::String (static_cast<int> (GetCurrentProcessId()));
        auto started = CreateEventW (nullptr, TRUE, FALSE, ("Local\\VstcFactoryStarted-" + suffix).toWideCharPointer());
        auto resume = CreateEventW (nullptr, TRUE, FALSE, ("Local\\VstcFactoryContinue-" + suffix).toWideCharPointer());
        AppController app ({ paths, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH) });
        app.launch();
        expect (test::pumpUntil ([&] { return WaitForSingleObject (started, 0) == WAIT_OBJECT_0; }, 2500));
        expect (! app.chain()[0].isLoaded());
        expectEquals (app.preparingPlugin(), plugins[1].name);
        const auto interrupted = SessionGuard (paths.session()).previousInterruption();
        expect (interrupted && interrupted->effectId == slow.effects[0].id);
        app.switchProfile (replacement.id);
        SetEvent (resume);
        CloseHandle (resume);
        CloseHandle (started);
        expect (test::pumpUntil ([&] { return app.preparingPlugin().isEmpty() && app.chain()[0].isLoaded(); }, 5000));
        expectEquals (app.chain()[0].record.id, replacement.effects[0].id);
    }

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

    void verifyUnload()
    {
        beginTest ("Unload keeps settings across restart; Load preserves bypass and enabling loads the plugin");
        for (const auto& plugin : plugins)
        {
            const test::TemporaryFolder folder;
            juce::String id;
            {
                App app (folder.path);
                app->addEffect (plugin, 0);
                id = app.id (0);
                app->setUnloaded (id, true);
                expect (app->chain()[0].isLoaded(), "an active plugin cannot be unloaded");
                app->setBypassed (id, true);
                app->openEditor (id);
                app.gain (0).setValueNotifyingHost (0.73f);
                app->setUnloaded (id, true);
                const auto& effect = app->chain()[0];
                expect (! effect.isLoaded() && ! effect.editorWindow && effect.record.unloaded && ! effect.record.state.isEmpty());
            }
            App app (folder.path);
            const auto& effect = app->chain()[0];
            expect (app.id (0) == id && effect.record.bypassed && effect.record.unloaded && ! effect.isLoaded());
            expect (app->chain().nextToLoad() == nullptr && app->chain().namesNotLoaded().empty());
            app->setUnloaded (id, false);
            expect (test::pumpUntil ([&] { return effect.isLoaded(); }, 5000));
            expect (effect.record.bypassed && ! effect.record.unloaded && app->chain().activeCount() == 0);
            app->setUnloaded (id, true);
            app->setBypassed (id, false);
            expect (test::pumpUntil ([&] { return app->chain().activeCount() == 1; }, 5000));
            if (effect.isLoaded())
                expectWithinAbsoluteError (app.gain (0).getValue(), 0.73f, 0.001f);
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
        const auto checkHover = [this] (juce::DocumentWindow& editor)
        {
            for (auto* button : { editor.getMinimiseButton(), editor.getCloseButton() })
            {
                if (! button) return expect (false, "Missing title button");
                const auto now = juce::Time::getCurrentTime();
                juce::MouseEvent move (juce::Desktop::getInstance().getMainMouseSource(), { 5, 5 }, {}, 0, 0, 0, 0, 0,
                                       button, button, now, {}, now, 0, false);
                juce::Component& target = *button;
                target.mouseEnter (move);
                expect (button->getState() == juce::Button::buttonOver, "Title button hover survives focus changes");
                target.mouseExit (move);
                expect (button->getState() == juce::Button::buttonNormal);
            }
        };
        const auto* second = window (1);
        if (auto* editor = dynamic_cast<juce::DocumentWindow*> (window (1)))
        {
            expectEquals (editor->getName(), app->chain()[1].record.plugin.name);
            expect (! editor->isUsingNativeTitleBar() && editor->getTitleBarHeight() == 34);
            checkHover (*editor);
            editor->setMinimised (true);
        }
        window (0)->toFront (true);
        const auto ownedForeground = GetForegroundWindow() == window (0)->getWindowHandle();
        app->openEditor (app.id (1));
        expect (window (1) == second, "the same window again");
        if (auto* editor = dynamic_cast<juce::DocumentWindow*> (window (1)))
        {
            expect (editor->isVisible() && ! editor->isMinimised() && ! editor->isAlwaysOnTop());
            expect (GetActiveWindow() == editor->getWindowHandle(), "active editor on the UI thread");
            checkHover (*editor);
            if (ownedForeground)
                expect (GetForegroundWindow() == editor->getWindowHandle(), "foreground follows the open command");
            wchar_t caption[512] {};
            GetWindowTextW (static_cast<HWND> (editor->getWindowHandle()), caption, 512);
            expectEquals (juce::String (caption), app->chain()[1].record.plugin.name);
        }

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

    void verifyApplicationEditors()
    {
        beginTest ("Application windows edit the live processor and share changes with a separate chain only on close");
        const test::TemporaryFolder folder;
        const AppPaths paths { folder.path };
        PluginCatalog catalog;
        Profile profile;
        profile.name = "Two apps";
        const auto& plugin = plugins[1];
        profile.effects.emplace_back().plugin = plugin;
        catalog.put ({ { plugin.fileOrIdentifier, plugin.pluginFormatName, {} }, ScanOutcome::ok, { plugin } });
        expect (catalog.save (paths.catalog()).wasOk() && ProfileStore (paths.profiles()).save (profile).wasOk());
        struct Runner : ChainRunner
        {
            Runner() { signalPath.prepare (48000, 128); }
            bool isProcessing() const noexcept override { return false; }
            float run (float value)
            {
                juce::AudioBuffer<float> packet (2, 128);
                packet.clear();
                packet.setSample (0, 0, value);
                signalPath.processProfile (packet);
                return packet.getSample (0, 0);
            }
        } first, second, offline, separate;
        EffectRack preview (offline);
        expect (preview.setRecords (profile.effects));
        preview.prepare (48000, 128);
        preview.loadNext();
        expect (preview[0].isLoaded());
        const auto token = "Local\\VstcGroupTest-" + juce::Uuid().toString();
        liveProfile::Channel ui (token, true), a (token, false), b (token, false);
        liveProfile::Channel mirror (token + "-other", true), c (token + "-other", false);
        if (! ui || ! a || ! b || ! mirror || ! c) return expect (false, "Application controls");
        liveProfile::Host left (first, a), right (second, b), other (separate, c);
        if (! left.load (paths, profile.id, 128) || ! right.load (paths, profile.id, 128) || ! other.load (paths, profile.id, 128))
            return expect (false, "Loading saved test effect");
        const auto open = [&] (liveProfile::Channel& channel, liveProfile::Host& host) -> juce::DocumentWindow*
        {
            if (! channel.open (profile.effects[0].id, GetCurrentProcessId())) return nullptr;
            host.update();
            for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
                if (auto* found = dynamic_cast<EditorWindow*> (juce::TopLevelWindow::getTopLevelWindow (i)))
                    return found;
            return nullptr;
        };
        for (const auto change : { false, true })
        {
            auto* window = open (ui, left);
            if (! window) return expect (false, "Live editor not open");
            auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (window->getContentComponent());
            if (! editor) return expect (false, "Editor missing");
            if (change) editor->getAudioProcessor()->getParameters()[0]->setValueNotifyingHost (0.25f);
            expectWithinAbsoluteError (first.run (0.5f), change ? 0.25f : 0.5f, 0.0001f);
            expectWithinAbsoluteError (second.run (0.75f), 0.75f, 0.0001f);
            window->closeButtonPressed();
            expect (test::pumpUntil ([&] { return ui.editing() == 0; }, 1000));
            expect (ui.changed() == change && ! ui.failed());
            expect (ui.collect (profile.effects, false) && ! ui.changed());
            expect (profile.effects[0].state.isEmpty() != change);
            if (change)
            {
                auto* untouched = open (mirror, other);
                if (! untouched) return expect (false, "Second row's editor missing");
                expect (mirror.apply (profile.effects[0]));
                other.update();
                expectWithinAbsoluteError (separate.run (0.5f), 0.5f, 0.0001f);
                untouched->closeButtonPressed();
                expect (test::pumpUntil ([&] { return mirror.editing() == 0; }, 1000));
            }
            other.update();
            expect (! mirror.changed(), "Receiving a shared profile update does not publish a second edit");
            expectWithinAbsoluteError (separate.run (0.5f), change ? 0.25f : 0.5f, 0.0001f);
            preview.rememberApplicationState (profile.effects[0]);
            expect (preview[0].isLoaded() != change, "Replace the offline instance only after a live edit");
            right.update();
            expectWithinAbsoluteError (second.run (0.75f), change ? 0.375f : 0.75f, 0.0001f);
        }
        preview.loadNext();
        expect (preview[0].isLoaded());
        expectWithinAbsoluteError (offline.run (0.5f), 0.25f, 0.0001f);
        preview.release();
        expect (ui.bypass (profile.effects[0].id, true));
        left.update();
        right.update();
        expect (first.run (0.25f) == 0.25f && second.run (0.5f) == 0.5f);
        beginTest ("Unload closes a bypassed live editor, preserving the last edit across grouped apps");
        auto* bypassedWindow = open (ui, left);
        if (! bypassedWindow) return expect (false, "Bypassed editor missing");
        juce::Component::SafePointer<juce::Component> weakWindow (bypassedWindow);
        auto* bypassedEditor = dynamic_cast<juce::AudioProcessorEditor*> (bypassedWindow->getContentComponent());
        if (! bypassedEditor) return expect (false);
        bypassedEditor->getAudioProcessor()->getParameters()[0]->setValueNotifyingHost (0.125f);
        expect (ui.unload (profile.effects[0].id, true));
        left.update();
        right.update();
        expect (! weakWindow && ! ui.editing() && ui.changed() && ui.collect (profile.effects, false));
        expect (ui.unload (profile.effects[0].id, false));
        left.update();
        right.update();
        expect (first.run (0.25f) == 0.25f && second.run (0.5f) == 0.5f, "Load keeps bypass");
        expect (ui.bypass (profile.effects[0].id, false));
        left.update();
        right.update();
        expectWithinAbsoluteError (first.run (0.5f), 0.125f, 0.0001f);
        expectWithinAbsoluteError (second.run (0.75f), 0.1875f, 0.0001f);
        expect (! ui.failed());
        left.release();
        right.release();
        other.release();

        beginTest ("Built-in editors monitor their application even when another app uses the same profile");
        for (const auto& builtin : BuiltinEffect::list())
        {
            profile.effects.clear();
            profile.effects.emplace_back().plugin = builtin;
            expect (ProfileStore (paths.profiles()).save (profile).wasOk());
            Runner one, two;
            liveProfile::Host active (one, a), independent (two, c);
            if (! active.load (paths, profile.id, 128) || ! independent.load (paths, profile.id, 128))
                return expect (false, "Loading built-in from profile");
            auto* window = open (ui, active);
            if (! window) return expect (false, "Built-in editor missing");
            auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (window->getContentComponent());
            auto* processor = editor ? dynamic_cast<BuiltinEffect*> (editor->getAudioProcessor()) : nullptr;
            if (! processor) return expect (false, "Editor is not attached to the live instance");
            two.run (0.9f);
            one.run (0.25f);
            expectEquals (processor->takePeaks().input, 0.25f);
            auto settings = processor->settings();
            --settings.first;
            processor->change (settings);
            window->closeButtonPressed();
            expect (test::pumpUntil ([&] { return ui.editing() == 0; }, 1000));
            expect (ui.changed() && ui.collect (profile.effects, false));
            expect (BuiltinEffect::validState (builtin, profile.effects.front().state));
            active.release();
            independent.release();
        }
    }

    void verifyProfiles()
    {
        beginTest ("Profiles: switch, save as, rename, delete");
        const test::TemporaryFolder folder;
        App app (folder.path);
        app->addEffect (plugins[0], 0);
        app.gain (0).setValueNotifyingHost (0.3f);
        app->renameProfile (app->activeProfileId(), "One");
            expectEquals (app->activeProfileName(), juce::String ("One"));
            app->renameProfile (app->activeProfileId(), "ONE");
            expectEquals (app->activeProfileName(), juce::String ("ONE"), "its own name is free");
            app->renameProfile (app->activeProfileId(), "One");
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
        app->deleteProfile (app->activeProfileId());
        test::pumpMessages (100);
        switchTo (two);

        app.gain (0).setValueNotifyingHost (0.7f);
        app->saveProfile();
        expect (! app->hasUnsavedChanges() && app->notice().has_value() && ! app->notice()->isError);
        app.gain (0).setValueNotifyingHost (0.9f);
        app->saveProfile();
        app->deleteProfile (app->activeProfileId());
        test::pumpMessages (100);
        expectEquals (app->profiles().size(), size_t { 1 });
        expectEquals (app->activeProfileName(), juce::String ("One"));
        app->deleteProfile (app->activeProfileId());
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
        app->renameProfile (app->activeProfileId(), "Source");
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
        beginTest ("An old running marker does not pause the last profile");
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
        expect (marker.replaceWithText (R"({"stage":"running","effectId":"","effectName":""})"));
        {
            App app (folder.path);
            expect (! app->safeStartOffer() && app->chain()[0].isLoaded() && app->chain()[1].isLoaded());
        }
        beginTest ("A failed plugin load in this Windows logon still offers safe start");
        SessionGuard (marker).enter ("loading", suspect, "Suspect");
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
        SessionGuard (marker).enter ("loading", suspect, "Suspect");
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

    void verifyIndependentChains()
    {
        beginTest ("A chain copied for a device takes the current settings and is a chain of its own");
        const test::TemporaryFolder folder;
        juce::String cable, first, second;
        {
            App app (folder.path);
            app->addEffect (plugins[0], 0);
            app.gain (0).setValueNotifyingHost (0.3f);
            auto& routes = app->directRoutes();
            const auto& one = routes.add (EndpointDirection::capture, { "one", "One" });
            const auto& two = routes.add (EndpointDirection::capture, { "two", "Two" });
            juce::MemoryBlock current;
            app->chain()[0].processor()->getStateInformation (current);
            expect (one.chain()[0].record.state == current && two.chain()[0].record.state == current);
            cable = app.id (0);
            first = one.chain()[0].record.id;
            second = two.chain()[0].record.id;
            expect (cable != first && cable != second && first != second);
        }

        beginTest ("Leaving out an effect after a crash concerns one chain and is on the disk at once");
        SessionGuard (folder.path.getChildFile ("data").getChildFile ("session.json")).enter ("loading", first, "Suspect");
        App app (folder.path);
        expect (app->safeStartOffer().has_value());
        app->resolveSafeStart (Choice::withoutSuspect);
        std::vector<DirectDraft> saved;
        expect (DirectDrafts::load (app->paths().directDrafts(), saved) == DirectDrafts::Status::loaded && saved.size() == 2);
        expect (saved.size() == 2 && saved[0].effects[0].suspended && ! saved[1].effects[0].suspended);
        expect (! app->chain()[0].record.suspended && ! app->hasUnsavedChanges());
    }

    /** Another program, for example a virus scanner or a backup, holds a file. */
    struct Locked
    {
        explicit Locked (const juce::File& file)
            : handle (CreateFileW (file.getFullPathName().toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {}
        ~Locked() { CloseHandle (handle); }
        const HANDLE handle;
    };

    void verifySaveIsRepeated()
    {
        beginTest ("What could not be saved is reported once and saved as soon as that is possible");
        const test::TemporaryFolder folder;
        App app (folder.path);
        app->addEffect (plugins[0], 0);
        app->directRoutes().add (EndpointDirection::capture, { "one", "One" });
        app->saveProfile();
        app->directRoutes().save();
        app->setBufferFrames (480);
        app->dismissNotice();
        const auto profile = app->paths().profiles().getChildFile (app->activeProfileId() + ".vcprofile");
        const auto settings = app->paths().settings(), drafts = app->paths().directDrafts();
        const auto isSaved = [&]
        {
            std::vector<DirectDraft> groups;
            DirectDrafts::load (drafts, groups);
            return juce::JSON::parse (settings)["muted"] && groups.size() == 1 && groups[0].bypassed
                && static_cast<bool> (juce::JSON::parse (profile)["effects"][0]["bypassed"]);
        };
        expect (profile.existsAsFile() && settings.existsAsFile() && drafts.existsAsFile() && ! isSaved());
        {
            const Locked locks[] { Locked (profile), Locked (settings), Locked (drafts) };
            app->setMuted (true);
            app->setBypassed (app.id (0), true);
            app->directRoutes().all().front()->setAllBypassed (true);
            test::pumpMessages (2000);
            expect (app->notice().has_value() && app->notice()->isError, "also with the page of the chains closed");
            const auto serial = app->notice().has_value() ? app->notice()->serial : 0;
            test::pumpMessages (3000);
            expect (app->notice().has_value() && app->notice()->serial == serial, "one notice, not one for every attempt");
            expect (! isSaved());
        }
        expect (test::pumpUntil (isSaved, 4000));
        test::pumpMessages (300);
        expect (! app->notice().has_value(), "the notice is no longer true");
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

        StartupEntry engine (startupFolder, program, true);
        expect (engine.setEnabled (true).wasOk());
        expect (StartupEntry (startupFolder, moved, true).isEnabled() == juce::String (VSTC_RELEASE).contains ("-beta"),
                "a portable beta keeps the installed APO login target");
        expect (engine.setEnabled (false).wasOk());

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
