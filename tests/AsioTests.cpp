#include "FakeAsio.h"
#include "TestSupport.h"
#include "app/AsioRoute.h"
#include "audio/WasapiStream.h"

namespace
{
class AsioTests final : public juce::UnitTest
{
public:
    AsioTests() : UnitTest ("ASIO guitar", "Asio") {}

    void runTest() override
    {
        verifyMix();
        const test::TemporaryFolder folder;
        const AppController::Options options { { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"),
                                               juce::File (TEST_APP_PATH) };
        juce::String profile, suspect;
        {
            beginTest ("A beta.1 playback choice cannot enable a microphone. No implicit driver open or fallback");
            options.paths.root.createDirectory();
            expect (options.paths.root.getChildFile ("asio.json").replaceWithText (
                R"({"schema":1,"send":"old-headphones","effects":[]})"));
            AppController app (options);
            app.launch();
            auto& route = app.asioRoute();
            expect (route.sendId().isEmpty() && route.sendLevelDb() == 0 && ! app.notice (AppController::Page::asio));
            route.setSendLevelDb (-120);
            expectEquals (route.sendLevelDb(), -60);
            route.setSendLevelDb (50);
            expectEquals (route.sendLevelDb(), 12);
            route.setSendLevelDb (-8);
            auto driver = std::make_unique<test::FakeAsio>();
            auto& asio = *driver;
            route.refreshDrivers (std::move (driver));
            route.visit();
            expect (! route.ready() && asio.probes == 0);
            route.selectDriver (route.drivers()[0]);
            expect (route.ready() && ! route.audio().isOpen());
            const auto format = route.format();
            expect (format.input == 1 && format.output == 0 && format.rate == 48000 && format.frames == 128);
            asio.busy = true;
            route.start();
            expect (! route.audio().isOpen() && route.report().contains ("Failure stage: open"));
            asio.busy = false;
            route.configure (format, "unplugged");
            route.start();
            expect (! route.audio().isOpen() && route.report().contains ("Failure stage: send"));
            route.configure (format, {});
            expect (route.status() == AppController::Status::stopped);

            beginTest ("Input 2 passes through real VST2 and VST3 effects into the selected stereo pair");
            PluginHost host;
            juce::OwnedArray<juce::PluginDescription> found;
            host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
            host.describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH).getFullPathName(), found);
            expectEquals (found.size(), 2);
            if (found.size() != 2)
                return;
            for (const auto* plugin : found)
                route.addEffect (*plugin, route.chain().size());
            expect (test::pumpUntil ([&] { return route.chain().activeCount() == 2; }, 10000));
            if (route.chain().activeCount() != 2)
                return;
            for (int i = 0; i < 2; ++i)
                route.chain()[i].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
            route.saveProfile ("Guitar");
            profile = route.sourceProfile();
            expect (profile.isNotEmpty() && profile != app.activeProfileId() && app.chain().size() == 0);
            for (int frames : { 64, 128, 256 })
            {
                const int output = frames == 64 ? 2 : 0;
                route.configure ({ 1, output, frames == 256 ? 44100.0 : 48000.0, frames }, {});
                route.start();
                expect (asio.callback != nullptr && route.audio().isOpen());
                if (! asio.callback)
                    return;
                expect (asio.inputs.toInteger() == 2 && asio.outputs.toInteger() == (3 << output));
                const auto report = route.report();
                expectEquals (route.audio().estimatedLatency(), 160);
                expect (report.contains (frames == 256 ? "Estimated total (ms): 3.63" : "Estimated total (ms): 3.33"));
                expect (report.contains ("in 64, out 96") && report.contains ("Plugins: 2/2")
                        && ! report.contains ("Test") && ! report.contains ("Guitar") && ! report.contains ("\\"));
                send (asio, frames, 0.5625f);
                route.toggleMute();
                send (asio, frames, 0);
                route.toggleMute();
                route.stop();
                expect (! asio.callback);
            }
            beginTest ("Unplug stops ASIO. Reconnecting preserves settings and requires an explicit Start");
            route.start();
            if (! asio.callback)
                return expect (false, route.report());
            asio.callback->audioDeviceStopped();
            route.service();
            expect (! route.audio().isOpen() && ! asio.callback && route.report().contains ("Failure stage: stream"));
            asio.names.clear();
            route.refreshDrivers();
            route.selectDriver (route.driver());
            expect (! route.ready() && route.driver() == "Studio USB ASIO");
            asio.names.add ("Studio USB ASIO");
            route.refreshDrivers();
            route.selectDriver (route.driver());
            route.service();
            expect (route.ready() && ! asio.callback && route.format().rate == 44100 && route.format().frames == 256);
            route.start();
            if (! asio.callback)
                return expect (false, route.report());
            send (asio, 256, 0.5625f);
            asio.callback->audioDeviceError ("disconnected");
            send (asio, 256, 0);
            route.service();
            expect (! asio.callback && ! route.audio().isOpen());
            beginTest ("Unloading keeps the row and a format mismatch silences and stops the stream");
            const auto id = route.chain()[0].record.id;
            route.setBypassed (id, true);
            route.setUnloaded (id, true);
            expect (route.chain()[0].record.unloaded);
            route.start();
            expect (asio.callback != nullptr);
            if (! asio.callback)
                return;
            send (asio, 256, 0.375f);
            send (asio, 128, 0);
            route.service();
            expect (! asio.callback && route.status() == AppController::Status::error);
            asio.names.set (0, "C:\\Private\\Driver");
            route.refreshDrivers();
            route.selectDriver (route.drivers()[0]);
            expect (route.report().contains ("ASIO: custom") && ! route.report().contains ("Private")
                    && route.report().contains ("in -1, out -1"));
            asio.names.set (0, "Studio USB ASIO");
            route.refreshDrivers();
            route.selectDriver (route.drivers()[0]);
            route.configure ({ 1, 0, 44100, 256 }, {});
            suspect = route.chain()[1].record.id;
            route.toggleMute();
        }
        beginTest ("An interrupted ASIO-only chain can skip the suspect before loading any plugin");
        SessionGuard (options.paths.session()).enter ("loading", suspect, "Test Gain");
        {
            AppController recovering (options);
            recovering.launch();
            expect (recovering.safeStartOffer().has_value());
            recovering.resolveSafeStart (AppController::SafeStartChoice::withoutSuspect);
            expect (recovering.asioRoute().chain()[1].record.suspended);
        }
        beginTest ("Settings survive restart without starting the driver or loading guitar effects at login");
        AppController app (options);
        app.launch();
        auto& route = app.asioRoute();
        expect (route.audio().isMuted() && ! route.audio().isOpen() && ! route.ready());
        expectEquals (route.sendLevelDb(), -8);
        expect (route.sourceProfile() == profile && route.chain().size() == 2 && ! route.chain().activeCount());
        route.refreshDrivers (std::make_unique<test::FakeAsio>());
        route.selectDriver (route.driver());
        expect (test::pumpUntil ([&] { return route.ready(); }, 10000));
        expect (route.chain().activeCount() == 0 && route.chain()[1].record.suspended);
        expect (route.format().rate == 44100 && route.format().frames == 256);
        route.start();
        expect (! route.audio().isOpen() && route.report().contains ("Failure stage: plugins"));
        route.chooseProfile (profile);
        expect (test::pumpUntil ([&] { return route.chain().activeCount() == 2; }, 10000));
        expect (! route.audio().isOpen() && app.chain().size() == 0);
    }

private:
    void verifyMix()
    {
        beginTest ("Stereo guitar folds into mono, stays on one recording device and never replays after a pause");
        MicrophoneMix selected, other;
        selected.open();
        other.open();
        MicrophoneMix::Send sender;
        if (! sender.open (selected.token(), 48000, 128))
            return expect (false, "Could not connect to the test input");
        sender.setMuted (false);
        selected.prepare (48000, 480);
        other.prepare (48000, 480);
        juce::AudioBuffer<float> guitar (2, 128), voice (2, 480);
        guitar.clear();
        std::fill_n (guitar.getWritePointer (1), 128, 0.5f);
        const auto push = [&]
        {
            for (int i = 0; i < 8; ++i)
                sender.push (guitar, WasapiStream::nowSeconds());
        };
        push();
        voice.clear();
        other.mix (voice, true, true);
        expectEquals (voice.getMagnitude (0, 480), 0.0f);
        selected.mix (voice, true, true);
        expectWithinAbsoluteError (voice.getSample (0, 479), 0.25f, 0.0001f);
        push();
        voice.clear();
        selected.mix (voice, true, false);
        expectEquals (voice.getSample (0, 479), 0.0f);
        expectWithinAbsoluteError (voice.getSample (1, 479), 0.5f, 0.0001f);
        push();
        std::fill_n (voice.getWritePointer (1), 480, 0.75f);
        expectWithinAbsoluteError (selected.mix (voice, true, false), 1.25f, 0.0001f);
        expectEquals (voice.getMagnitude (0, 480), 1.0f);
        push();
        voice.clear();
        selected.mix (voice, false, false);
        selected.mix (voice, true, false);
        expectEquals (voice.getMagnitude (0, 480), 0.0f);
        push();
        sender.close();
        selected.mix (voice, true, false);
        expectEquals (voice.getMagnitude (0, 480), 0.0f);
    }

    void send (test::FakeAsio& asio, int frames, float expected)
    {
        float input[256], left[256], right[256];
        std::fill_n (input, frames, 0.25f);
        const float* in[] { input };
        float* out[] { left, right };
        for (int i = 0; i < 10; ++i)
            asio.callback->audioDeviceIOCallbackWithContext (in, 1, out, 2, frames, {});
        for (auto* channel : out)
            expectWithinAbsoluteError (channel[frames - 1], expected, 0.0001f);
    }
};

AsioTests asioTests;
}
