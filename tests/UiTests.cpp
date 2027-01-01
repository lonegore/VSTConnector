#include "Snapshot.h"
#include "FakeAsio.h"
#include "Studio.h"
#include "app/AppController.h"
#include "app/Strings.h"
#include "plugins/BuiltinEffect.h"
#include "ui/CablePage.h"
#include "ui/ApplicationSheet.h"
#include "ui/CableTools.h"
#include "ui/FoldersSheet.h"
#include "ui/ImportSheet.h"
#include "ui/MainWindow.h"
#include "ui/Menus.h"
#include "ui/SettingsSheet.h"
#include "ui/SmallSheets.h"

namespace
{

/** Builds the real window with invented data in both languages. Set VSTC_SNAPSHOTS to a folder
    to keep the pictures. */
class UiTests final : public juce::UnitTest
{
public:
    UiTests() : UnitTest ("User interface", "Ui") {}

    void runTest() override
    {
        const test::TemporaryFolder folder;
        theme::LookAndFeel lookAndFeel;
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        test::Studio::run (folder.path, [&] (const test::Studio& studio, const AppController::Options& options)
        {
            prepareData (folder.path, studio);
            verifyWindow (options, studio);
        });
        if (juce::SystemStats::getEnvironmentVariable ("VSTC_SNAPSHOTS", {}).isNotEmpty())
        {
            snapshotOverview (folder.path.getChildFile ("overview"), Scene::overview);
            snapshotOverview (folder.path.getChildFile ("microphone"), Scene::microphone);
        }
        verifyDropDown();
        verifyToggle (lookAndFeel);
        verifyMeter();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

private:
    void verifyToggle (theme::LookAndFeel& look)
    {
        beginTest ("Toggle indicators have no outer frame");
        juce::ToggleButton toggle ("VST");
        toggle.setSize (96, 31);
        for (bool on : { false, true })
            for (int state = 0; state < 3; ++state)
            {
                toggle.setToggleState (on, juce::dontSendNotification);
                juce::Image image (juce::Image::ARGB, 96, 31, true, juce::SoftwareImageType {});
                {
                    juce::Graphics graphics (image);
                    look.drawToggleButton (graphics, toggle, state != 0, state == 2);
                }
                int pixels = 0;
                for (int y = 0; y < image.getHeight(); ++y)
                    for (int x = 0; x < 20; ++x)
                        if (! image.getPixelAt (x, y).isTransparent())
                            ++pixels;
                expectEquals (pixels, 11 * 11);
            }
    }

    void verifyWindow (const AppController::Options& options, const test::Studio& studio)
    {
        AppController controller (options);
        controller.launch();
        test::pumpUntil ([&] { return controller.loadingEffect().isEmpty(); }, 10000);
        {
            MainWindow window (controller);
            auto& view = window.view();
            view.catalog().setExpanded ("Northwind", true);
            verifyLanguages (controller, view, studio);
            verifySheets (controller, view);
            verifySizes (controller, view);
            verifyHeader (window);
            verifyStatusBar (view);
            view.showDirectPage (true);
            verifyStatusBar (view);
            view.openVirtualDevices();
            view.createComponentSnapshot (view.getLocalBounds());
            verifyStatusBar (view, true);
            view.showPage (AppController::Page::asio);
            verifyStatusBar (view, false, true);
            view.showPage (AppController::Page::voice);
            verifyStatusBar (view, false, false, true);
            view.showDirectPage (false);
            verifyKeyboard (controller, view);
            verifyMovingRows (controller, view);
            verifyMovingPanels (controller, view);
            verifyDetails (controller);
        }
        verifyDraftRestore (controller);
        verifySharedApplications (controller);
    }

    static constexpr const char* effectNames[] = { "Air", "Echo Remover", "Clarity", "Voice Comp", "Noise Gate", "Tone EQ",
                                                   "De-Esser", "Studio Limiter", "Tape Colour", "Test Gain" };

    enum class Scene { tests, overview, microphone };
    void prepareData (const juce::File& root, const test::Studio& studio, Scene scene = Scene::tests)
    {
        beginTest ("The window works with a full chain and catalogue");
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
        host.describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH).getFullPathName(), found);
        expectEquals (found.size(), 2);

        const auto data = root.getChildFile ("data");
        Profile profile;
        profile.name = "Voice chat";

        juce::StringArray names;
        for (int index = 0; index < juce::numElementsInArray (effectNames); ++index)
        {
            EffectRecord effect;
            // A VST3 file is found by the name of its class, so only the VST2 effect can be renamed.
            effect.plugin = *found[index == 9 ? 1 : 0];

            if (index != 9)
                effect.plugin.name = effectNames[index];

            expect (names.addIfNotAlreadyThere (effect.plugin.name, true), effect.plugin.name);
            effect.bypassed = index == 8;
            profile.effects.push_back (std::move (effect));
        }

        if (scene != Scene::tests)
        {
            ApplicationAudio audio (AppPaths { data });
            const auto example = [&] (const juce::String& exe, const juce::String& presetName, const juce::String& effect = {})
            {
                Profile preset;
                preset.name = presetName;
                if (effect.isEmpty())
                    for (const auto& plugin : BuiltinEffect::list())
                        preset.effects.emplace_back().plugin = plugin;
                else
                {
                    preset.effects = { profile.effects[0] };
                    auto& plugin = preset.effects.front().plugin;
                    plugin.name = plugin.descriptiveName = effect;
                }
                expect (ProfileStore (data.getChildFile ("profiles")).save (preset).wasOk());
                expect (audio.save ({ "C:\\Apps\\" + exe, studio.phones.id, preset.id, false, false, true }));
            };
            example ("Discord.exe", "Discord");
            if (scene == Scene::overview)
            {
                example ("chrome.exe", "Browser EQ", "Dynamic EQ");
                example ("Spotify.exe", "Music", "Stereo Width");
            }
            profile.effects = { profile.effects[4], profile.effects[6], profile.effects[3] };
        }
        expect (ProfileStore (data.getChildFile ("profiles")).save (profile).wasOk());
        if (scene == Scene::tests)
        {
            Profile music;
            music.name = "Music";
            music.effects = { profile.effects[0], profile.effects[8], profile.effects[9] };
            expect (ProfileStore (data.getChildFile ("profiles")).save (music).wasOk());
            ApplicationAudio::Rule apps { "C:\\Voice Chat\\Discord.exe", studio.phones.id, profile.id, false };
            apps.others.add ("C:\\Tools\\Player.exe");
            expect (ApplicationAudio (AppPaths { data }).save (apps));
        }

        auto settings = Settings::defaults();
        settings.activeProfileId = profile.id;
        settings.input = { studio.mic.id, studio.mic.name };
        settings.output = { studio.cable.id, studio.cable.name };
        settings.monitor = { studio.phones.id, studio.phones.name };
        settings.directPanelArrangement = "devices|plugins"; // before cable-free monitoring
        settings.folders = { { "C:\\Program Files\\Common Files\\VST3" }, { "C:\\Program Files\\VstPlugins" }, { "D:\\Audio\\Effects", false } };
        expect (settings.save (data.getChildFile ("settings.json")).wasOk());

        PluginCatalog catalog;
        const auto add = [&catalog] (const juce::String& vendor, const juce::String& effect, const juce::String& format)
        {
            juce::PluginDescription plugin;
            plugin.name = plugin.descriptiveName = effect;
            plugin.manufacturerName = vendor;
            plugin.pluginFormatName = format;
            plugin.version = "1.0";
            plugin.fileOrIdentifier = "C:\\Plugins\\" + vendor + "\\" + effect + (format == "VST" ? ".dll" : ".vst3");
            catalog.put ({ { plugin.fileOrIdentifier, format, {} }, ScanOutcome::ok, { plugin } });
        };

        for (const juce::String vendor : { "Acme", "Blue Hill", "Contoso", "Fabrikam", "Tailspin", "Wingtip", "Zenith" })
            for (const auto* effect : { "Chorus", "Filter", "Delay", "Room" })
                add (vendor, vendor + " " + effect, "VST3");

        for (const auto* effect : { "Bus Comp", "Dynamic EQ", "Stereo Width" })
            add ("Northwind", effect, "VST");

        for (const auto* effect : { "Plate Reverb", "Transient Shaper" })
            add ("Northwind", effect, "VST3");

        catalog.put ({ { found[1]->fileOrIdentifier, found[1]->pluginFormatName, {} }, ScanOutcome::ok, { *found[1] } });
        expect (catalog.save (data.getChildFile ("cache").getChildFile ("plugins.xml")).wasOk());
    }

    void snapshotOverview (const juce::File& root, Scene scene)
    {
        test::Studio::run (root, [&] (const test::Studio& studio, const AppController::Options& options)
        {
            prepareData (root, studio, scene);
            AppController controller (options);
            controller.launch();
            auto& routes = controller.directRoutes();
            auto& mic = routes.add (EndpointDirection::capture, controller.appSettings().input);
            routes.changeDevice (mic, CaptureSetup::Action::install);
            expect (test::pumpUntil ([&] { return ! routes.isChangingSetup() && mic.link() == CaptureHost::Link::connected
                                                 && mic.loadingEffect().isEmpty() && mic.chain().namesNotLoaded().empty(); }, 5000));
            for (const auto& [language, code] : { std::pair (Language::english, "en"), std::pair (Language::russian, "ru") })
            {
                controller.setLanguage (language);
                MainView view (controller);
                view.setSize (1247, 860);
                view.showDirectPage (true);
                controller.dispatchPendingMessages();
                // Simulate playback only in the preview widgets. Never launch workers for the example EXEs.
                float peak = 0.6f;
                int apps = 0;
                IconButton* unfold = nullptr;
                const auto preview = [&] (auto& self, juce::Component& parent) -> void
                {
                    for (auto* child : parent.getChildren())
                    {
                        if (auto* label = dynamic_cast<TextLabel*> (child))
                        {
                            const auto off = ApplicationSheet::describe ({ ApplicationAudio::State::off });
                            if (label->getText().endsWith (off))
                                label->setText (label->getText().dropLastCharacters (off.length())
                                    + ApplicationSheet::describe ({ ApplicationAudio::State::playing }), juce::dontSendNotification);
                        }
                        if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::appSource))
                            for (auto* sibling : parent.getChildren())
                                if (auto* icon = dynamic_cast<IconButton*> (sibling))
                                {
                                    if (icon->getTitle() == tr (Text::unfoldGroup)) unfold = icon;
                                    if (icon->getTitle() == tr (Text::appEnable, { box->getText() }))
                                    {
                                        icon->setToggleState (true, juce::dontSendNotification);
                                        ++apps;
                                    }
                                }
                        if (auto* meter = dynamic_cast<LevelMeter*> (child); meter && meter->isVisible())
                        {
                            meter->setPeak (peak, 1.0);
                            peak *= 0.65f;
                        }
                        self (self, *child);
                    }
                };
                auto* add = findButton (view, tr (Text::addOutput));
                auto* direct = add ? add->findParentComponentOfClass<DirectPage>() : nullptr;
                expect (direct != nullptr);
                if (! direct) return;
                preview (preview, *direct);
                expectEquals (apps, scene == Scene::overview ? 3 : 1);
                // A controller refresh would replace the simulated states with the disabled rules.
                expect (test::snapshotNow (view, juce::String (scene == Scene::overview ? "overview-" : "direct-") + code));
                if (scene == Scene::microphone)
                {
                    if (! unfold) return expect (false, "Missing application fold button");
                    view.setSize (1247, 1000);
                    unfold->onClick();
                    controller.dispatchPendingMessages();
                    peak = 0.6f;
                    apps = 0;
                    preview (preview, *direct);
                    expect (direct->selectedApplication().endsWith ("Discord.exe"));
                    expect (test::snapshotNow (view, "application-profile-" + juce::String (code)));
                }
            }
        });
    }

    void snapshot (juce::Component& component, const juce::String& title, float scale = 1.0f)
    {
        expect (test::snapshot (component, title, scale), title);
    }

    /** Every visible button has to show its whole text. */
    void expectTextsFit (juce::Component& parent, const juce::String& where)
    {
        for (auto* child : parent.getChildren())
        {
            if (! child->isVisible())
                continue;

            if (auto* button = dynamic_cast<PushButton*> (child))
            {
                const auto width = juce::GlyphArrangement::getStringWidthInt (theme::font(), button->getButtonText());
                expect (width <= button->getWidth() - 8, where + ": " + button->getButtonText());
            }

            expectTextsFit (*child, where);
        }
    }

    void verifyLanguages (AppController& controller, MainView& view, const test::Studio& studio)
    {
        beginTest ("Russian and English, switched without a restart");
        view.setSize (MainView::preferredWidth, MainView::preferredHeight);

        for (const auto& [language, code] : { std::pair (Language::russian, "ru"), std::pair (Language::english, "en") })
        {
            controller.setLanguage (language);
            view.refresh();
            const auto& settings = controller.appSettings();
            expect (controller.endpoints().find (settings.input.id, EndpointDirection::capture) != nullptr);
            expect (controller.endpoints().find (settings.output.id, EndpointDirection::render) != nullptr);
            expect (controller.endpoints().find (settings.monitor.id, EndpointDirection::render) != nullptr);
            DeviceBox missing;
            missing.show (controller.endpoints(), EndpointDirection::render, { "missing", "Music (Synchronous Audio Router)" });
            expect (missing.getText().contains ("Music (SAR)") && ! missing.getText().contains ("Synchronous"));
            expect (! controller.notice().has_value());
            // Keep the VST3 test fixture for editor and drag tests, outside the example voice chain.
            const auto testPlugin = controller.chain()[9].record;
            controller.removeEffect (testPlugin.id);
            view.refresh();
            snapshot (view, juce::String ("main-") + code);
            controller.addEffect (testPlugin.plugin, 9);
            view.refresh();
            expectTextsFit (view, code);
            verifyDirectPage (controller, view, code, studio);
        }
    }

    void verifyVoice (AppController& controller, MainView& view, const juce::String& code, const test::Studio& studio)
    {
        view.showPage (AppController::Page::voice);
        expect (view.profileCommands().getNumItems() == 0);
        auto* enable = findButton (view, tr (Text::voiceOn));
        auto* panel = enable ? enable->findParentComponentOfClass<VoicePanel>() : nullptr;
        expect (panel && panel->usesApo() && panel->selected() && enable->isEnabled());
        if (panel && panel->selected())
        {
            const auto id = panel->selected()->device().id;
            enable->onClick();
            expect (controller.appSettings().voice (id).enabled && ! controller.appSettings().voice ("").enabled);
            const auto speedText = formatNumber (controller.appSettings().voice (id).percent * 0.01, 2) + "×";
            bool accentValue = false;
            auto* controls = enable->getParentComponent();
            const auto initial = controls->getBounds();
            DropDown* source = nullptr;
            DeviceBox* output = nullptr;
            for (auto* child : controls->getChildren())
            {
                if (auto* label = dynamic_cast<TextLabel*> (child); label && label->getText() == speedText)
                    accentValue = label->getFont() == theme::font (24, true) && label->findColour (juce::Label::textColourId) == theme::accent;
                if (child->getTitle() == tr (Text::voiceSource))
                    source = dynamic_cast<DropDown*> (child);
                if (child->getTitle() == tr (Text::voiceCable))
                    output = dynamic_cast<DeviceBox*> (child);
            }
            expect (accentValue, "Voice speed is highlighted");
            expect (source && output && ! output->isVisible());
            juce::ProgressBar* bar = nullptr;
            for (auto* group : controls->getParentComponent()->getChildren())
                for (auto* child : group->getChildren())
                    if (auto* progress = dynamic_cast<juce::ProgressBar*> (child))
                        bar = progress;
            expect (bar && bar->getHeight() == 8);
            if (bar)
            {
                const auto image = bar->createComponentSnapshot (bar->getLocalBounds());
                expect (image.getPixelAt (0, 0) == image.getPixelAt (10, 0)
                        && image.getPixelAt (0, 0).isOpaque(), "Square delay bar");
            }
            const auto checkColumns = [&]
            {
                if (! bar || ! source)
                    return;
                const auto* signal = bar->getParentComponent();
                expectEquals (controls->getHeight(), initial.getHeight());
                expectEquals (controls->getWidth(), initial.getWidth() + view.getWidth() - MainView::preferredWidth);
                expectEquals (signal->getX() - controls->getRight(), theme::gap);
                expectEquals (panel->getWidth() - signal->getRight(), Workspace::scrollBarSpace);
                expectEquals (source->getRight(), controls->getWidth() - theme::gap);
                int labelledSliders = 0;
                for (auto* child : controls->getChildren())
                    if (auto* slider = dynamic_cast<juce::Slider*> (child))
                    {
                        expect (slider->getX() == source->getX() && slider->getBottom() < enable->getY()
                                 && slider->getRight() == source->getRight(), "Voice sliders span the full width");
                        for (auto* label : controls->getChildren())
                            if (auto* text = dynamic_cast<TextLabel*> (label); text && text->getText() == slider->getTitle())
                            {
                                expect (text->getBottom() == slider->getY() && text->getX() == slider->getX(),
                                        "Voice slider caption stays above the track");
                                ++labelledSliders;
                            }
                    }
                expectEquals (labelledSliders, 3);
                for (auto* group : controls->getParentComponent()->getChildren())
                    if (dynamic_cast<MonitorPanel*> (group))
                        expect (group->getRight() == signal->getRight() && group->getX() == signal->getX()
                                && group->getBottom() == controls->getBottom() && group->getHeight() == MonitorPanel::height);
            };
            checkColumns();
            controller.setVoice (id, { 100, 2, 0, true });
            view.refresh();
            expect (! findButton (*controls, tr (Text::cableApply)));
            for (auto* child : controls->getChildren())
                if (auto* slider = dynamic_cast<juce::Slider*> (child))
                    slider->setValue (slider->getTitle() == tr (Text::voiceSpeed) ? 85 :
                                      slider->getTitle() == tr (Text::voiceLimit) ? 10 : -6, juce::sendNotificationSync);
            expect (controller.appSettings().voice (id) == VoiceSpeed::Options { 85, 10, -6, true });
            view.refresh();
            expect (panel->speedText() == formatNumber (0.85, 2) + "×");
            expect (studio.speak (200));
            const auto state = panel->selected()->voiceStatus();
            expect (state.speech && state.delayMs > 250 && state.delayMs < 330, "Applying 0.85x slows a two-second APO phrase");
            view.refresh();
            panel->updateMeter (0.4);
            auto* clear = findButton (*panel, tr (Text::voiceClear));
            expect (clear && clear->isEnabled());
            test::pumpMessages (100);
            snapshot (view, "voice-" + code);
            view.setSize (MainView::preferredWidth, 944);
            expect (controls->getBounds() == initial, "Only the width follows the window");
            checkColumns();
            view.setSize (1098, 944);
            checkColumns();
            view.setSize (MainView::minimumWidth, MainView::minimumHeight);
            checkColumns();
            for (auto* child : enable->getParentComponent()->getChildren())
                if (auto* slider = dynamic_cast<juce::Slider*> (child); slider && slider->getTitle() == tr (Text::voiceSpeed))
                    slider->setValue (125, juce::sendNotificationSync);
            expectEquals (controller.appSettings().voice (id).percent, 125);
            expectTextsFit (view, code);
            snapshot (view, "voice-small-" + code);
            if (source && output)
            {
                const auto original = controller.appSettings().startSignature();
                source->setSelectedItemIndex (0, juce::sendNotificationSync);
                view.refresh();
                if (bar)
                    for (auto* child : bar->getParentComponent()->getChildren())
                        if (auto* meter = dynamic_cast<LevelMeter*> (child))
                            expect (meter->heldPeakDb() < -80.0f, "Changing voice source clears the previous microphone level");
                expect (controller.appSettings().voiceSource == "cable");
                VoicePanel restored (controller);
                restored.refresh();
                expect (! restored.usesApo(), "Explicit cable choice survives reopening without an output");
                expect (! panel->usesApo() && output->isVisible() && controller.appSettings().voiceInput.id == id);
                output->setSelectedItemIndex (1, juce::sendNotificationSync);
                expect (controller.appSettings().voiceOutput.id != controller.appSettings().output.id
                        && controller.appSettings().startSignature() == original, "Selecting a voice output leaves the cable profile alone");
                output->setSelectedItemIndex (0, juce::sendNotificationSync);
                view.refresh();
                checkColumns();
                expectTextsFit (view, code);
                snapshot (view, "voice-cable-" + code);
                view.setSize (MainView::preferredWidth, MainView::preferredHeight);
                checkColumns();
                expectEquals (output->getRight(), controls->getWidth() - theme::gap);
                snapshot (view, "voice-cable-wide-" + code);
                if (auto* panels = controls->findParentComponentOfClass<Workspace>(); panels && bar)
                {
                    panels->setArrangement ("speed,signal|monitoring");
                    panels->onArranged();
                    expect (controller.appSettings().voicePanelArrangement == "speed,signal|monitoring");
                    expectEquals (bar->getParentWidth(), controls->getWidth());
                    expectEquals (bar->getWidth(), controls->getWidth() - 2 * theme::gap);
                    panels->restoreStandard();
                    checkColumns();
                }
                enable->onClick();
                const auto& problem = controller.notice (AppController::Page::voice);
                expect (problem && problem->text == tr (Text::voiceTwice) && ! controller.voiceCable().isOpen(),
                        "A second speed change on the same input is blocked");
                controller.dismissNotice (AppController::Page::voice);
                source->setSelectedItemIndex (1, juce::sendNotificationSync);
                expect (controller.appSettings().voiceSource == id);
            }
            const auto tray = menus::tray (controller, view, [] {}, [] {});
            bool cleared = false;
            for (juce::PopupMenu::MenuItemIterator item (tray); item.next();)
                if (item.getItem().text == tr (Text::voiceSpeed) && item.getItem().subMenu)
                    for (juce::PopupMenu::MenuItemIterator choice (*item.getItem().subMenu); choice.next();)
                    {
                        if (choice.getItem().text == tr (Text::voiceClear))
                        {
                            choice.getItem().action();
                            cleared = true;
                        }
                        if (choice.getItem().text == tr (Text::voiceOff))
                            choice.getItem().action();
                    }
            expect (cleared && ! controller.appSettings().voice (id).enabled, "Clear and disable from the tray");
            controller.setVoice (id, {}, true);
            view.setSize (MainView::preferredWidth, MainView::preferredHeight);
        }
        view.showDirectPage (true);
    }

    void verifyAsio (AppController& controller, MainView& view, const juce::String& code)
    {
        auto& guitar = controller.asioRoute();
        auto driver = std::make_unique<test::FakeAsio>();
        auto& asio = *driver;
        guitar.refreshDrivers (std::move (driver));
        view.showPage (AppController::Page::asio);
        const auto profiles = view.profileCommands();
        for (juce::PopupMenu::MenuItemIterator item (profiles); item.next();)
            expect (! item.getItem().isSeparator && item.getItem().text != tr (Text::importLightHost)
                    && item.getItem().text != tr (Text::importApo), "ASIO only offers profile commands");
        guitar.selectDriver (guitar.drivers()[0]);
        if (guitar.chain().size() == 0)
        {
            auto plugin = controller.chain()[0].record.plugin;
            for (const auto* effect : { "Noise Gate", "Overdrive", "Guitar Amp", "Cabinet", "Stereo Delay", "Room Reverb" })
            {
                plugin.name = effect;
                guitar.addEffect (plugin, guitar.chain().size());
            }
        }
        expect (test::pumpUntil ([&] { return guitar.chain().activeCount() == 6; }, 5000));
        view.refresh();
        auto* report = findButton (view, tr (Text::asioReport));
        auto* panel = report ? report->findParentComponentOfClass<AsioPanel>() : nullptr;
        DropDown* microphones = nullptr;
        juce::Slider* slider = nullptr;
        if (panel)
            for (auto* child : panel->getChildren())
            {
                if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::asioRouting))
                    microphones = box;
                if (auto* bar = dynamic_cast<juce::Slider*> (child); bar && bar->getTitle() == tr (Text::asioGuitarLevel))
                    slider = bar;
            }
        expect (microphones && microphones->getNumItems() == 2 && microphones->getSelectedItemIndex() == 0
                && microphones->getItemText (1) == "Studio USB Microphone", "Only Off and recording devices, never headphones");
        expect (slider && ! slider->isEnabled());
        if (microphones && slider)
        {
            microphones->setSelectedItemIndex (1, juce::sendNotificationSync);
            view.refresh();
            expect (slider->isEnabled() && slider->getTooltip() == tr (Text::asioGuitarLevelHint));
            expect (! findButton (*panel, tr (Text::cableApply)) && slider->getWidth() == microphones->getWidth());
            slider->setValue (-7, juce::sendNotificationSync);
            expectEquals (guitar.sendLevelDb(), -7);
            const auto point = slider->getLocalBounds().getCentre().toFloat();
            slider->mouseWheelMove ({ juce::Desktop::getInstance().getMainMouseSource(), point, {}, juce::MouseInputSource::defaultPressure,
                0, 0, 0, 0, slider, slider, juce::Time::getCurrentTime(), point, {}, 0, false }, { 0, 0.1f, false, false, false });
            expectEquals (guitar.sendLevelDb(), -6);
            expect (! controller.notice (AppController::Page::asio));
            view.refresh();
            expectEquals (slider->getValue(), -6.0);
            snapshot (view, "asio-mix-" + code);
            slider->setValue (slider->getDoubleClickReturnValue(), juce::sendNotificationSync);
            expectEquals (guitar.sendLevelDb(), 0);
            microphones->setSelectedItemIndex (0, juce::sendNotificationSync);
            view.refresh();
        }
        auto* start = panel ? findButton (*panel, tr (Text::start)) : nullptr;
        expect (start && start->isEnabled());
        if (start)
            start->onClick();
        view.refresh();
        expect (guitar.audio().isOpen());
        expectTextsFit (view, code);
        if (panel && asio.callback && guitar.format().frames == 128)
        {
            float input[128], left[128], right[128];
            std::fill_n (input, 128, 0.25f);
            const float* in[] { input };
            float* out[] { left, right };
            for (int i = 0; i < 10; ++i)
            {
                asio.callback->audioDeviceIOCallbackWithContext (in, 1, out, 2, 128, {});
                panel->updateMeters (0.016);
            }
        }
        snapshot (view, "asio-" + code);
        AsioDetails details (guitar);
        details.placeIn (view.getLocalBounds());
        snapshot (details, "asio-report-" + code);
        const auto tray = menus::tray (controller, view, [] {}, [] {});
        for (juce::PopupMenu::MenuItemIterator item (tray); item.next();)
            if (item.getItem().text == "ASIO" && item.getItem().subMenu)
                for (juce::PopupMenu::MenuItemIterator choice (*item.getItem().subMenu); choice.next();)
                    if (choice.getItem().text == tr (Text::stop))
                        choice.getItem().action();
        expect (! guitar.audio().isOpen(), "stop only the guitar from the tray");
        view.showDirectPage (true);
    }

    void verifyDirectPage (AppController& controller, MainView& view, const juce::String& code, const test::Studio& studio)
    {
        const auto input = controller.appSettings().input;
        const auto output = controller.appSettings().output;
        const auto profile = controller.activeProfileId();
        auto* direct = findButton (view, tr (Text::directTab));
        auto* cable = findButton (view, tr (Text::cableTab));
        expect (direct && cable);
        if (! direct || ! cable)
            return;

        expect (direct->getParentComponent() == &view && direct->getY() >= view.header().getBottom());
        direct->onClick();
        expect (direct->getToggleState() && ! cable->getToggleState() && ! view.panels().isVisible());
        expect (! direct->getButtonText().containsChar (0xb7));
        auto* apps = dynamic_cast<DropDown::ActionButton*> (findButton (view, tr (Text::addApplication)));
        expect (apps && apps->isEnabled());
        if (apps)
        {
            const auto original = view.getBounds();
            view.setSize (MainView::minimumWidth, MainView::minimumHeight);
            auto* addOutput = findButton (view, tr (Text::addOutput));
            expect (addOutput && apps->getY() == addOutput->getY() && apps->getX() > addOutput->getRight()
                    && apps->getHeight() == addOutput->getHeight());
            expect (juce::GlyphArrangement::getStringWidthInt (theme::font(), apps->getButtonText()) + 35 <= apps->getWidth());
            auto* page = apps->findParentComponentOfClass<DirectPage>();
            DropDown* exe = nullptr;
            const auto locate = [&] (auto& self, juce::Component& parent) -> void
            {
                for (auto* child : parent.getChildren())
                {
                    if (auto* field = dynamic_cast<DropDown*> (child); field && field->getText() == "Discord +1") exe = field;
                    self (self, *child);
                }
            };
            locate (locate, *page);
            expect (exe && exe->getTitle() == tr (Text::appSource) && exe->extraActions);
            if (exe)
            {
                auto* row = exe->getParentComponent();
                const auto findProfile = [] (juce::Component& parent) -> ProfileBox*
                {
                    for (auto* child : parent.getChildren())
                        if (auto* field = dynamic_cast<ProfileBox*> (child)) return field;
                    return nullptr;
                };
                auto* profileBox = findProfile (*row);
                expect (profileBox && profileBox->getTitle() == tr (Text::profile));
                bool aligned = false;
                for (auto* sibling : row->getParentComponent()->getChildren())
                    if (auto* field = findProfile (*sibling); sibling != row && field && profileBox)
                        aligned |= field->getBounds() == profileBox->getBounds();
                expect (aligned, "Application and device profile columns line up");
                for (auto* child : row->getChildren())
                    if (auto* label = dynamic_cast<TextLabel*> (child))
                        expect (! label->isVisible() || label->getText() != tr (Text::asioOff));
            }
            snapshot (view, "application-rows-" + code);
            const auto actions = apps->actions;
            bool signal = true;
            apps->actions = [&]
            {
                auto result = actions();
                if (! result.empty()) result.front().hasSignal = [&] { return signal; };
                return result;
            };
            apps->onClick();
            apps->actions = actions;
            auto* popup = juce::Component::getCurrentlyModalComponent();
            auto* list = popup ? dynamic_cast<juce::ListBox*> (popup->getChildComponent (0)) : nullptr;
            if (! list) return expect (false, "Application picker did not open");
            auto* model = list->getListBoxModel();
            expect (model->getNumRows() == 3 && model->getNameForRow (0) == juce::String::fromUTF8 ("Discord.exe · ") + tr (Text::appPlaying)
                    && model->getNameForRow (2) == tr (Text::browseApplication), "Picker with signal: " + model->getNameForRow (0));
            snapshot (view, "application-picker-" + code);
            signal = false;
            expect (test::pumpUntil ([&] { return model->getNameForRow (0).endsWith (tr (Text::appClosed)); }, 1500), "Signal hold did not expire");
            list->selectRow (0);
            list->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
            expect (test::pumpUntil ([&] { return page->selectedApplication().isNotEmpty(); }, 1000), "Selecting the app with Enter");
            expect (page->selectedApplication() == "C:\\Voice Chat\\Discord.exe" && ! findButton (view, tr (Text::close)));
            expect (! ApplicationAudio (controller.paths()).rules().front().enabled, "Selecting an existing app keeps its settings");
            if (exe)
            {
                const auto originalChoices = exe->extraActions;
                exe->extraActions = [&]
                {
                    auto items = originalChoices();
                    items[0].hasSignal = [] { return true; };
                    items[1].status = tr (Text::appPlayable);
                    return items;
                };
                view.setSize (1247, 620);
                exe->showPopup();
                exe->extraActions = originalChoices;
                auto* menu = juce::Component::getCurrentlyModalComponent();
                auto* rows = menu ? dynamic_cast<juce::ListBox*> (menu->getChildComponent (0)) : nullptr;
                if (! rows) return expect (false, "Group picker did not open");
                auto* choices = rows->getListBoxModel();
                expect (choices->getNumRows() == 3 && choices->getNameForRow (0).endsWith (tr (Text::appPlaying))
                        && choices->getNameForRow (1).endsWith (tr (Text::appPlayable)));
                rows->selectRow (1);
                rows->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                expect (exe->getText() == "Discord.exe" && ApplicationAudio (controller.paths()).rules().front().others.isEmpty());
                snapshot (view, "application-group-" + code);
                rows->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                expect (exe->getText() == "Discord +1" && ApplicationAudio (controller.paths()).rules().front().others.size() == 1);
                menu->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                test::pumpMessages (100);
                view.setSize (MainView::minimumWidth, MainView::minimumHeight);
            }
            auto discord = ApplicationAudio::Rule::forNewApplication ("C:\\Voice Chat\\Discord.exe");
            discord.sfx = false;
            discord.automatic = true;
            const auto hint = ApplicationSheet::describe ({ ApplicationAudio::State::ready }, discord);
            expect (hint.contains ("VST Connector - Discord"), "Show the exact output when the Discord voice route is idle");
            expect (! ApplicationSheet::describe ({ ApplicationAudio::State::ready }, ApplicationAudio::Rule::forNewApplication ("C:\\Music.exe")).contains ("Discord"));
            const ApplicationAudio::Reading playing { ApplicationAudio::State::playing };
            const auto dry = ApplicationSheet::describe (playing, discord);
            expect (ApplicationSheet::isWarning (playing, discord));
            discord.profile = "voice";
            const auto wet = ApplicationSheet::describe (playing, discord);
            expect (! ApplicationSheet::isWarning (playing, discord));
            auto call = playing;
            call.voiceOutput = ApplicationAudio::VoiceOutput::fallback;
            const auto ordinary = ApplicationSheet::describe (call, discord);
            expect (ordinary != wet && ApplicationSheet::isWarning (call, discord), "Warn on fallback to ordinary playback");
            call.voiceOutput = ApplicationAudio::VoiceOutput::communications;
            const auto voice = ApplicationSheet::describe (call, discord);
            expect (voice != ordinary && voice != wet && voice.contains ("0") && ! ApplicationSheet::isWarning (call, discord),
                    "Show communications playback and keep the dropout count");
            discord.bypassed = true;
            const auto bypass = ApplicationSheet::describe (playing, discord);
            expect (ApplicationSheet::isWarning (playing, discord));
            expect (dry.contains ("VST") && wet != dry && bypass != wet && bypass != dry, "Distinguish no profile and chain bypass from processing");
            if (exe)
                for (auto* child : exe->getParentComponent()->getChildren())
                    if (auto* button = dynamic_cast<juce::Button*> (child); button && button->getTitle() == tr (Text::appSettings, { "Discord +1" }))
                    {
                        expect (dynamic_cast<IconButton*> (button) && button->getWidth() == 30
                                && button->getTooltip() == button->getTitle(), "Compact settings icon with a localized hint");
                        button->onClick();
                    }
            auto* close = findButton (view, tr (Text::close));
            auto* sheet = close ? close->findParentComponentOfClass<ApplicationSheet>() : nullptr;
            expect (sheet != nullptr);
            if (sheet)
            {
                for (auto* child : sheet->getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getItemText (0).startsWith ("Discord.exe"))
                    {
                        expect (box->getSelectedItemIndex() == 0);
                    }
                expectTextsFit (*sheet, "applications " + code);
                int meters = 0;
                bool selected = false;
                for (auto* child : sheet->getChildren())
                {
                    expect (! dynamic_cast<juce::ToggleButton*> (child), "Power belongs to the application row");
                    if (dynamic_cast<LevelMeter*> (child)) ++meters;
                    if (auto* box = dynamic_cast<ProfileBox*> (child)) selected = box->getText() == "Voice chat";
                    if (auto* field = dynamic_cast<juce::ComboBox*> (child))
                        for (const int x : { 8, field->getWidth() / 2, field->getWidth() - 10 })
                            expect (field->getComponentAt (x, field->getHeight() / 2) == field);
                    expect (sheet->getLocalBounds().contains (child->getBounds()));
                }
                expect (meters == 2 && selected);
                snapshot (view, "applications-" + code);
                bool selectedSfx = false;
                for (auto* child : sheet->getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getItemText (1).contains ("SFX"))
                    {
                        expectEquals (box->getSelectedId(), 3, "Preserve saved manual mode");
                        box->setSelectedId (2, juce::sendNotificationSync);
                        selectedSfx = box->getSelectedId() == 2;
                    }
                expect (selectedSfx);
                bool follows = false;
                for (auto* child : sheet->getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getItemText (0).startsWith (tr (Text::cableFollow)))
                    {
                        expect (box->getSelectedItemIndex() > 0, "Opening settings keeps the saved device pinned");
                        box->setSelectedItemIndex (0, juce::sendNotificationSync);
                        follows = box->getSelectedItemIndex() == 0;
                    }
                expect (follows);
                expectTextsFit (*sheet, "SFX " + code);
                snapshot (view, "applications-sfx-" + code);
                // The simulated studio has physical outputs, but no Windows default.
                for (auto* child : sheet->getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getItemText (0).startsWith (tr (Text::cableFollow)))
                        box->setSelectedItemIndex (1, juce::sendNotificationSync);
                using State = ApplicationAudio::State;
                std::optional<State> issue = State::sarMissing;
                for (auto state : { CaptureSetup::StreamState::empty, CaptureSetup::StreamState::emptyEffectsOff })
                {
                    sheet->checkSfx = [state] (const auto&) { return state; };
                    sheet->refresh();
                    auto* connect = findButton (*sheet, juce::String::fromUTF8 (code == "ru" ? "Подключить SFX" : "Connect SFX"));
                    expect (connect && connect->isVisible(), "A first effect uses the regular connect button");
                    expectTextsFit (*sheet, "First SFX " + code);
                    snapshot (view, "app-first-sfx-" + code);
                }
                sheet->checkSfx = [] (const auto&) { return CaptureSetup::StreamState::installed; };
                juce::String clipboard;
                sheet->copyReport = [&] (const auto& value) { clipboard = value; };
                std::function<void (streamAudio::OutputCheck)> result;
                sheet->probeSfx = [&] (const auto& id, auto finish)
                {
                    expect (id.isNotEmpty());
                    result = std::move (finish);
                };
                sheet->refresh();
                auto* probe = findButton (*sheet, juce::String::fromUTF8 (code == "ru" ? "Проверить выход" : "Check output"));
                expect (probe && probe->isVisible() && probe->isEnabled(), "Check actual SFX operation after registration");
                using P = streamAudio::Probe;
                const auto hasResult = [&]
                {
                    for (auto* child : sheet->getChildren())
                        if (auto* label = dynamic_cast<juce::Label*> (child); label && label->getText().contains (
                            juce::String::fromUTF8 (code == "ru" ? "Связь: " : "Communications: "))) return true;
                    return false;
                };
                if (probe)
                {
                    for (auto type : { P::access, P::format, P::unavailable, P::noEvents, P::initialized, P::ready, P::unmatched })
                    {
                        probe->onClick();
                        expect (! probe->isEnabled() && result);
                        if (result) result ({ type, type, "FX13.ours=1" });
                        expect (probe->isEnabled() && hasResult());
                        expectTextsFit (*sheet, "SFX check " + code);
                    }
                    controller.sendSynchronousChangeMessage();
                    snapshot (view, "app-check-sfx-" + code);
                    auto* copy = findButton (*sheet, juce::String::fromUTF8 (code == "ru" ? "Скопировать отчёт" : "Copy report"));
                    expect (copy && copy->isVisible() && hasResult(), "A controller refresh keeps the failed check and its report");
                    if (copy)
                    {
                        copy->onClick();
                        expect (! clipboard.contains ("Test") && clipboard.contains ("FX13.ours=1")
                                && clipboard.contains ("EXE:") && ! clipboard.contains (":\\"));
                    }
                    sheet->refresh();
                    auto* disconnect = findButton (*sheet, juce::String::fromUTF8 (code == "ru" ? "Отключить SFX" : "Disconnect SFX"));
                    expect (disconnect && disconnect->isVisible() && ! disconnect->getBounds().intersects (probe->getBounds()));
                    for (auto* child : sheet->getChildren())
                        if (auto* button = dynamic_cast<juce::TextButton*> (child); button && button->isVisible())
                            expect (! button->getButtonText().contains ("LFX")
                                    && (! button->getButtonText().contains ("SFX") || button == disconnect));
                    snapshot (view, "app-connected-" + code);
                    probe->onClick();
                    controller.sendSynchronousChangeMessage();
                    expect (! probe->isEnabled() && copy && ! copy->isVisible(), "A refresh must not cancel an in-flight check");
                    if (result) result ({ P::ready, P::ready, "FX1=ours" });
                    expect (probe->isEnabled() && hasResult() && copy && ! copy->isVisible(), "Do not offer a diagnostic report for a healthy output");
                    expectTextsFit (*sheet, "Legacy LFX " + code);
                    snapshot (view, "app-legacy-" + code);
                    probe->onClick();
                }
                sheet->checkSfx = [] (const auto&) { return CaptureSetup::StreamState::unsupported; };
                sheet->checkDriver = [&] { return issue; };
                std::function<void (bool)> complete;
                sheet->onInstallDriver = [&] (auto finished) { complete = std::move (finished); };
                sheet->refresh();
                if (result) result ({ P::ready, P::ready });
                expect (! hasResult(), "Ignore stale results after an output change");
                sheet->probeSfx = {};
                auto* fallback = findButton (*sheet, juce::String::fromUTF8 (code == "ru" ? "Выбрать SAR" : "Use SAR"));
                expect (fallback && fallback->isVisible(), "Offer SAR on a present, incompatible SFX output");
                snapshot (view, "app-unsupported-" + code);
                if (fallback) fallback->onClick();
                auto* install = findButton (*sheet, tr (Text::installDriver));
                expect (install && install->isVisible() && install->isEnabled(), "Offer installation inside the application settings");
                if (install)
                {
                    install->onClick();
                    expect (complete && ! install->isEnabled());
                    if (complete) complete (false);
                    expect (install->isEnabled());
                    install->onClick();
                    if (complete) complete (true);
                    expect (install->getButtonText() != tr (Text::installDriver), "Launching MSI does not mean installation succeeded");
                    issue = State::sarInactive;
                    sheet->refresh();
                    expect (! install->isVisible(), "Do not reinstall a present but inactive driver");
                    issue = State::sarVersion;
                    sheet->refresh();
                    expect (! install->isVisible());
                    issue.reset();
                    sheet->refresh();
                    expect (! install->isVisible());
                    expectTextsFit (*sheet, "SAR " + code);
                }
                sheet->checkDriver = [] { return std::optional<State>(); };
                sheet->onInstallDriver = {};
                if (auto* remove = findButton (*sheet, tr (Text::remove)))
                {
                    remove->onClick();
                    expect (remove->getButtonText() != tr (Text::remove));
                }
            }
            closeSheet (view);
            {
                ApplicationAudio audio (controller.paths());
                expect (audio.rules().size() == 1 && ! audio.rules().front().sfx && ! audio.rules().front().enabled);
                ApplicationSheet fresh (controller, audio, "C:\\Tools\\Discord.exe");
                fresh.placeIn (view.getLocalBounds());
                bool defaultsToSfx = false;
                for (auto* child : fresh.getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getItemText (1).contains ("SFX"))
                        defaultsToSfx = box->getSelectedId() == 2
                            && box->getText() == juce::String::fromUTF8 (code == "ru" ? "SFX без кабеля" : "Cable-free SFX");
                expect (defaultsToSfx, "New apps default to SFX");
                using State = ApplicationAudio::State;
                std::optional<State> issue = State::sarMissing;
                fresh.checkDriver = [&] { return issue; };
                fresh.onInstallDriver = [] (auto done) { done (false); };
                for (auto* child : fresh.getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child))
                    {
                        if (box->getItemText (1).contains ("SFX"))
                            box->setSelectedItemIndex (0, juce::sendNotificationSync);
                        else if (dynamic_cast<ProfileBox*> (box) || box->getItemText (0).startsWith (tr (Text::cableFollow)))
                            box->setSelectedItemIndex (1, juce::sendNotificationSync);
                    }
                auto* apply = findButton (fresh, tr (Text::cableApply));
                expect (apply && ! apply->isEnabled(), "A new enabled SAR rule needs a working driver");
                expect (test::snapshotNow (fresh, "app-install-" + code));
                issue.reset();
                fresh.refresh();
                expect (apply && apply->isEnabled(), "Apply becomes available when the driver is ready");
                expect (test::snapshotNow (fresh, "app-discord-" + code));
                issue = State::sarMissing;
                if (apply) apply->onClick();
                expect (audio.rules().size() == 1 && apply && ! apply->isEnabled(), "Apply rechecks driver availability before saving");
            }
            if (exe)
            {
                auto& row = *exe->getParentComponent();
                auto button = [&] (const juce::String& title)
                {
                    for (auto* child : row.getChildren())
                        if (auto* icon = dynamic_cast<juce::Button*> (child); icon && icon->getTitle() == title)
                        {
                            icon->onClick();
                            return true;
                        }
                    return false;
                };
                expect (button (tr (Text::appSettings, { "Discord +1" })));
                expect (page->selectedApplication() == "C:\\Voice Chat\\Discord.exe" && ! page->selectedRoute());
                closeSheet (view);
                expect (button (tr (Text::unfoldGroup)));
                expectTextsFit (row, "app row " + code);
                expect (button (tr (Text::newProfile)));
                const auto accept = [&] (Text text)
                {
                    for (auto* child : view.getChildren())
                        if (auto* dialog = dynamic_cast<Sheet*> (child))
                            if (auto* ok = findButton (*dialog, tr (text))) { ok->onClick(); break; }
                    test::pumpMessages (50);
                };
                accept (Text::create);
                const auto created = page->selectedProfile();
                expect (created.isNotEmpty() && created != profile && controller.activeProfileId() == profile);
                auto& chain = dynamic_cast<ChainController&> (row);
                // Keep the real VST3 class name for the editor test below.
                auto compressor = controller.chain()[9].record.plugin;
                compressor.name = compressor.descriptiveName = "Compressor";
                page->catalog().onAdd (compressor);
                chain.removeEffect (chain.chain()[0].record.id);
                page->catalog().onAdd (controller.chain()[9].record.plugin);
                expect (page->canEditApplication (page->selectedApplication()));
                const auto checkHeader = [&] (bool enabled)
                {
                    for (auto* child : view.header().getChildren())
                        if (auto* box = dynamic_cast<ProfileBox*> (child)) return box->isEnabled() == enabled;
                    return false;
                };
                expect (checkHeader (true));
                Profile saved;
                juce::String warning;
                const ProfileStore store (controller.paths().profiles());
                expect (store.load (created, saved, warning).wasOk() && saved.effects.size() == 1);
                const auto count = controller.profiles().size();
                expect (checkHeader (true) && page->selectedProfile() == created);
                const auto id = chain.chain()[0].record.id;
                chain.setBypassed (id, true);
                test::pumpMessages (40);
                auto* unload = findButton (row, tr (Text::unloadEffect));
                expect (unload && unload->isVisible(), "Application drafts expose Unload without a local instance");
                if (unload && unload->isVisible())
                {
                    unload->onClick();
                    expect (store.load (created, saved, warning).wasOk() && saved.effects[0].unloaded);
                    chain.setUnloaded (id, false);
                    expect (store.load (created, saved, warning).wasOk() && ! saved.effects[0].unloaded && saved.effects[0].bypassed);
                }
                chain.setBypassed (id, false);
                expect (store.load (created, saved, warning).wasOk());
                const auto before = ProfileStore::serialise (saved);
                const auto edit = [&] (bool change)
                {
                    chain.openEditor (id);
                    auto* editor = dynamic_cast<juce::DocumentWindow*> (chain.chain()[0].editorWindow.get());
                    if (! editor) return expect (false, "Missing application editor");
                    if (change) chain.chain()[0].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
                    editor->closeButtonPressed();
                    test::pumpMessages (80);
                    expect (store.load (created, saved, warning).wasOk() && checkHeader (true));
                };
                edit (false);
                expect (ProfileStore::serialise (saved) == before, "Opening an editor does not edit the profile");
                edit (true);
                expect (! saved.effects.front().state.isEmpty(), "Editor changes persist on close");
                chain.setBypassed (id, true);
                chain.setAllBypassed (true);
                expect (store.load (created, saved, warning).wasOk() && saved.effects.front().bypassed
                        && ApplicationAudio (controller.paths()).rules().front().bypassed);
                chain.setAllBypassed (false);
                page->catalog().onAdd (controller.chain()[1].record.plugin);
                saved.effects.clear();
                expect (store.save (saved).wasOk());
                chain.setBypassed (id, false);
                expect (page->selectedProfile() == created && controller.profiles().size() == count, "No automatic copies");
                page->saveApplicationProfile ("Manual copy");
                const auto copy = page->selectedProfile();
                expect (copy != created && checkHeader (true) && controller.profiles().size() == count + 1);
                expect (store.load (created, saved, warning).wasOk() && saved.effects.empty(), "Original stays untouched");
                page->chooseProfile (profile);
                expect (page->selectedProfile() == profile);
                expect (button (tr (Text::foldGroup)));
                if (created.isNotEmpty() && created != profile) controller.deleteProfile (created);
                if (copy != created && copy != profile) controller.deleteProfile (copy);
                view.refresh();
                expect (ApplicationAudio (controller.paths()).rules().front().profile == profile);
            }
            view.setBounds (original);
        }
        auto* menuButton = findButton (view.header(), tr (Text::profilesButton));
        expect (menuButton && menuButton->isVisible());
        expect (findButton (view, tr (Text::importApo)) == nullptr);
        DropDown* headerProfile = nullptr;
        for (auto* child : view.header().getChildren())
            if (auto* box = dynamic_cast<DropDown*> (child))
                headerProfile = box;
        expect (headerProfile && headerProfile->isVisible() && headerProfile->getText() == "Voice chat");
        auto* add = findButton (view, tr (Text::addOutput));
        expect (add != nullptr);
        if (add)
        {
            const auto menu = view.profileCommands();
            juce::StringArray commands;
            for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
                if (item.getItem().isEnabled)
                    commands.add (item.getItem().text);
            for (const auto command : { Text::newProfile, Text::save, Text::saveProfileAs, Text::renameProfile, Text::deleteProfile,
                                        Text::importLightHost, Text::importApo })
                expect (commands.contains (tr (command)), tr (command));
            add->onClick();
            if (const auto* phones = controller.endpoints().find (controller.appSettings().monitor.id, EndpointDirection::render))
                controller.directRoutes().all().back()->chooseDevice (*phones);
            view.refresh();
            juce::Array<DropDown*> profiles;
            juce::Array<LevelMeter*> meters;
            juce::Array<IconButton*> folds, remove, retry, power;
            const auto collect = [&] (auto& self, juce::Component& parent) -> void
            {
                for (auto* child : parent.getChildren())
                {
                    if (auto* source = dynamic_cast<DropDown*> (child); source && source->getTitle() == tr (Text::appSource))
                        return;
                }
                for (auto* child : parent.getChildren())
                {
                    if (auto* device = dynamic_cast<DeviceBox*> (child); device && device->getTitle() == tr (Text::output))
                    {
                        expect (! device->extraActions, "Output selectors list playback devices only");
                    }
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::profile))
                        profiles.add (box);
                    if (auto* meter = dynamic_cast<LevelMeter*> (child))
                        meters.add (meter);
                    if (auto* button = dynamic_cast<IconButton*> (child))
                    {
                        if (button->getTitle() == tr (Text::foldGroup))
                            folds.add (button);
                        if (button->getTitle() == tr (Text::directRefresh))
                            retry.add (button);
                        if (button->getTitle() == tr (Text::deviceEffectsOn))
                            power.add (button);
                        if (button->getTitle().startsWith (tr (Text::remove)))
                            remove.add (button);
                    }
                    self (self, *child);
                }
            };
            collect (collect, *add->getParentComponent());
            expect (retry.size() == 2 && retry[0]->isEnabled() && retry[1]->isEnabled(), "Both devices are connected");
            expect (power.size() == 2 && ! power[0]->isEnabled() && ! power[1]->isEnabled());
            expect (profiles.size() == 2 && folds.size() == 2 && remove.size() == 2);
            expect (meters.size() == 2 && ! meters[0]->isVisible() && ! meters[1]->isVisible());
            if (profiles.size() == 2 && folds.size() == 2 && remove.size() == 2 && meters.size() == 2)
            {
                if (headerProfile)
                {
                    expect (headerProfile->getSelectedItemIndex() == 0 && headerProfile->getText() == tr (Text::noProfile));
                    headerProfile->setText ("Voice chat", juce::sendNotificationSync);
                    expect (profiles[1]->getText() == "Voice chat");
                    auto& device = *controller.directRoutes().all().back();
                    const auto firstId = device.chain()[0].record.id;
                    profiles[1]->setSelectedItemIndex (0, juce::sendNotificationSync);
                    expect (headerProfile->getText() == tr (Text::noProfile) && device.sourceProfile().isEmpty());
                    expect (device.chain().size() == 10 && device.chain()[0].record.id == firstId);
                    expect (profiles[0]->getText() == "Voice chat" && controller.activeProfileId() == profile);
                    expect (controller.directRoutes().save());
                    std::vector<DirectDraft> drafts;
                    expect (DirectDrafts::load (controller.paths().directDrafts(), drafts) == DirectDrafts::Status::loaded);
                    expect (drafts.size() == 2 && drafts.back().sourceProfile.isEmpty() && drafts.back().effects.size() == 10);
                    profiles[1]->setText ("Voice chat", juce::sendNotificationSync);
                    headerProfile->setSelectedItemIndex (0, juce::sendNotificationSync);
                    expect (profiles[1]->getText() == tr (Text::noProfile) && device.chain().size() == 10);
                    headerProfile->setText ("Voice chat", juce::sendNotificationSync);
                    verifyDeviceProfiles (controller, view, *add->findParentComponentOfClass<DirectPage>());
                }
                profiles[1]->setText ("Music", juce::sendNotificationSync);
                // Leave room for the drop between rows 2 and 3 without scrolling the chain.
                view.setSize (view.getWidth(), MainView::preferredHeight + MonitorPanel::height + theme::gap);
                expect (headerProfile && headerProfile->getText() == "Music" && controller.activeProfileId() == profile);
                expect (profiles[0]->getText() == "Voice chat" && profiles[1]->getText() == "Music");
                expect (profiles[0]->getParentComponent()->getHeight() > profiles[1]->getParentComponent()->getHeight());
                verifyDraftChain (controller, view, *profiles[0]->getParentComponent(), *profiles[1]->getParentComponent());
                view.setSize (view.getWidth(), MainView::preferredHeight);
                expect (headerProfile && headerProfile->getText() == "Voice chat");
                folds[1]->onClick();
                expect (folds[1]->getTitle() == tr (Text::unfoldGroup));
                profiles[0]->findParentComponentOfClass<juce::Viewport>()->setViewPosition (0, 0);
                auto& routes = controller.directRoutes();
                for (const auto& route : routes.all())
                    expect (route->setupProblem().isEmpty(), route->device().label);
                const auto& mic = *routes.all().front();
                auto* install = findButton (*profiles[0]->getParentComponent(), tr (Text::installApo));
                expect (install && install->getTooltip() == tr (Text::installApoHint));
                auto* listen = findButton (*add->getParentComponent(), tr (Text::listen));
                expect (listen && ! listen->isEnabled(), "A draft cannot open a microphone");
                routes.changeDevice (mic, CaptureSetup::Action::install);
                expect (test::pumpUntil ([&] { return ! routes.isChangingSetup() && mic.link() == CaptureHost::Link::connected
                                                      && mic.loadingEffect().isEmpty() && mic.chain().namesNotLoaded().empty(); }, 5000));
                expect (! controller.notice (AppController::Page::direct));
                view.refresh();
                auto* uninstall = findButton (*profiles[0]->getParentComponent(), tr (Text::uninstallApo));
                expect (uninstall && uninstall->getTooltip() == tr (Text::uninstallApoHint));
                expect (listen && listen->isEnabled() && listen->getTooltip().contains (mic.device().label),
                        "Listen is available on an installed microphone without starting the cable");
                expect (! controller.audioState().isListening() && ! controller.audioState().isRunning());
                if (listen)
                {
                    auto* panel = listen->findParentComponentOfClass<MonitorPanel>();
                    auto* devices = profiles[0]->findParentComponentOfClass<GroupPanel>();
                    expect (panel && devices && panel->getY() > devices->getBottom() && panel->getX() == devices->getX(),
                            "Monitoring follows Audio devices");
                    if (panel)
                        for (auto* child : panel->getChildren())
                            if (auto* slider = dynamic_cast<TrackSlider*> (child))
                            {
                                const auto saved = controller.appSettings().monitorLevelDb;
                                for (const auto db : { -9.0f, saved })
                                {
                                    const auto before = controller.appSettings().monitorLevelDb;
                                    slider->setValue (db, juce::sendNotificationSync);
                                    panel->refresh();
                                    expect (controller.appSettings().monitorLevelDb == before && slider->getValue() == db);
                                    findButton (*panel, tr (Text::cableApply))->onClick();
                                    expect (controller.appSettings().monitorLevelDb == db);
                                }
                            }
                    listen->onClick(); // the synthetic endpoints cannot be opened through WASAPI
                    expect (! controller.audioState().isListening() && controller.notice (AppController::Page::direct)
                            && ! controller.notice(), "Monitor failure stays on the direct tab");
                    controller.dismissNotice (AppController::Page::direct);
                }
                juce::String details;
                for (auto* child : profiles[0]->getParentComponent()->getChildren())
                    if (auto* label = dynamic_cast<juce::Label*> (child))
                        details = label->getText();
                expect (details.startsWith (formatRate (48000)), "Device details start with the format, without repeating the header: " + details);
                view.setSize (MainView::preferredWidth, MainView::preferredHeight + MonitorPanel::height + theme::gap);
                expect (meters[0]->isVisible() && ! meters[1]->isVisible() && meters[0]->getTooltip().contains (tr (Text::devicePeak))
                        && meters[0]->getTooltip().contains (tr (Text::meterInputHint)));
                for (int i = 0; i < 50; ++i)
                    meters[0]->setPeak (0.25f, 0.02);
                expect (meters[0]->valueText().endsWith ("12.0 dB"));
                for (auto* child : profiles[0]->getParentComponent()->getChildren())
                    if (auto* box = dynamic_cast<DeviceBox*> (child))
                        expect (meters[0]->getBottom() - LevelMeter::deviceBarHeight == box->getBottom() + 2
                                && meters[0]->getX() + LevelMeter::deviceLabelWidth == box->getX()
                                && meters[0]->getRight() == box->getRight(), "The bar sits below the selector and matches its width");
                snapshot (view, "direct-group-" + code);
                view.setSize (MainView::preferredWidth, MainView::preferredHeight);
                verifyVoice (controller, view, code, studio);
                verifyAsio (controller, view, code);
                const auto metrics = tr (Text::directMetrics, { "48000", "480", "100.3", "110.3", "29.1", "267" });
                TextLabel label (theme::accent);
                for (const int width : { 568, 450, 420, 378 })
                {
                    const auto wrapped = theme::wrapMetrics (metrics, label.getFont(), width);
                    expect (wrapped.replace ("\n", juce::String::fromUTF8 (" · ")) == metrics, "Keep values and units together");
                    const auto lines = juce::StringArray::fromLines (wrapped);
                    expectEquals (lines.size(), juce::GlyphArrangement::getStringWidthInt (label.getFont(), metrics) <= width ? 1 : 2);
                    for (const auto& line : lines)
                        expect (juce::GlyphArrangement::getStringWidthInt (label.getFont(), line) <= width, line);
                    label.setSize (width, 39);
                    label.setText (wrapped, juce::dontSendNotification);
                    snapshot (label, "metrics-" + code + "-" + juce::String (width));
                }
                expectTextsFit (view, "direct");
                if (power.size() == 2)
                {
                    expect (power[0]->isEnabled() && power[0]->getToggleState() && ! power[1]->isEnabled());
                    const auto face = power[0]->createComponentSnapshot (power[0]->getLocalBounds());
                    expect (face.getPixelAt (0, 0) == theme::border
                            && face.getPixelAt (2, 2).getBrightness() > face.getPixelAt (2, face.getHeight() - 3).getBrightness(),
                            "Device power uses a bordered, shaded button even without hover");
                    const auto corner = power[0]->getBounds().removeFromRight (4).expanded (3, 0).removeFromTop (10);
                    const auto header = power[0]->getParentComponent()->createComponentSnapshot (corner);
                    bool dot = false;
                    for (int y = 0; y < header.getHeight(); ++y)
                        for (int x = 0; x < header.getWidth(); ++x)
                            dot |= header.getPixelAt (x, y) == theme::accent;
                    expect (! dot, "The status dot must not overlap the power button");
                    expectEquals (power[0]->getX() - folds[0]->getRight(), 8);
                    folds[0]->onClick();
                    expect (power[0]->isVisible() && ! mic.isExpanded());
                    view.setSize (MainView::minimumWidth, MainView::minimumHeight);
                    expectEquals (power[0]->getX() - folds[0]->getRight(), 8);
                    expect (meters[0]->isVisible() && meters[0]->getBottom() < meters[0]->getParentHeight()
                            && meters[0]->getRight() < profiles[0]->getX());
                    snapshot (view, "direct-meter-folded-" + code);
                    view.setSize (MainView::preferredWidth, MainView::preferredHeight);
                    power[0]->onClick();
                    view.refresh();
                    expect (! mic.areEffectsOn() && ! power[0]->getToggleState() && mic.isEnabled() && ! routes.isChangingSetup());
                    power[0]->onClick();
                    folds[0]->onClick();
                    view.refresh();
                    expect (mic.areEffectsOn() && power[0]->getToggleState());
                }
                verifyNotices (controller, view);
                routes.changeDevice (mic, CaptureSetup::Action::uninstall);
                expect (test::pumpUntil ([&] { return ! routes.isChangingSetup() && ! mic.isEnabled(); }, 5000));
                folds[0]->onClick();
                folds[1]->onClick();
                view.setSize (MainView::minimumWidth, MainView::minimumHeight);
                snapshot (view, "direct-small-" + code);
                expectTextsFit (view, "direct-small");
                view.setSize (MainView::preferredWidth, MainView::preferredHeight + MonitorPanel::height + theme::gap);
                verifyDeviceOrder (controller, view, *profiles[0]->getParentComponent(), *profiles[1]->getParentComponent());
                view.setSize (MainView::preferredWidth, MainView::preferredHeight);
                folds[0]->onClick();
                juce::Component::SafePointer<IconButton> removed (remove[1]);
                remove[1]->triggerClick();
                test::pumpMessages (100);
                expect (removed == nullptr);
            }
        }
        cable->onClick();
        expect (headerProfile && headerProfile->getText() == "Voice chat");
        expect (headerProfile && headerProfile->getNumItems() == static_cast<int> (controller.profiles().size()));
        expect (! direct->getToggleState() && cable->getToggleState() && view.panels().isVisible());
        expect (input == controller.appSettings().input && output == controller.appSettings().output);
        expect (profile == controller.activeProfileId() && controller.chain().size() == 10);
    }

    void verifySliderMotion (juce::Component& window)
    {
        beginTest ("Click and reset animate only the thumb and fill; dragging follows the pointer");
        TrackSlider slider;
        slider.setBounds (0, 0, 310, 24);
        slider.setRange (0, 100, 1);
        slider.setDoubleClickReturnValue (true, 50);
        window.addAndMakeVisible (slider);
        int changes = 0;
        slider.onValueChange = [&] { ++changes; };
        const auto thumb = [&]
        {
            const auto image = slider.createComponentSnapshot (slider.getLocalBounds());
            for (int x = 0; x < image.getWidth(); ++x)
                if (image.getPixelAt (x, 6).getAlpha() >= 128)
                    return x + 2;
            return -1;
        };
        const auto event = [&] (float x, int keys = juce::ModifierKeys::leftButtonModifier)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent { juce::Desktop::getInstance().getMainMouseSource(), { x, 12.0f },
                                      keys, juce::MouseInputSource::defaultPressure,
                                      0, 0, 0, 0, &slider, &slider, now, { 275.0f, 12.0f }, now, 1, x != 275.0f };
        };
        expectEquals (thumb(), 5);
        slider.mouseDown (event (275));
        slider.mouseUp (event (275));
        expectEquals (juce::roundToInt (slider.getValue()), 90);
        const auto halfway = [&] (int low, int high)
        {
            const auto x = thumb();
            return x > low && x < high;
        };
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil ([&] { return halfway (5, 275); }, 1000), "click");
        expect (test::pumpUntil ([&] { return thumb() == 275; }, 1000));
        expectEquals (changes, 1);
        slider.mouseDoubleClick (event (275));
        expectEquals (juce::roundToInt (slider.getValue()), 50);
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil ([&] { return halfway (155, 275); }, 1000), "reset");
        expect (test::pumpUntil ([&] { return thumb() == 155; }, 1000));
        expectEquals (changes, 2);
        slider.mouseDown (event (275));
        slider.mouseDrag (event (65));
        expectEquals (thumb(), 65);
        slider.mouseUp (event (65));
        slider.setValue (75, juce::dontSendNotification);
        expectEquals (thumb(), 230);
        juce::MouseWheelDetails wheel {};
        wheel.deltaY = 0.1f;
        const auto hover = event (125, 0);
        slider.mouseWheelMove (hover, wheel);
        expectEquals (juce::roundToInt (slider.getValue()), 76);
        wheel.deltaY = -0.1f;
        slider.mouseWheelMove (hover, wheel);
        expectEquals (juce::roundToInt (slider.getValue()), 75);
        wheel.isInertial = true;
        slider.mouseWheelMove (hover, wheel);
        expectEquals (juce::roundToInt (slider.getValue()), 75);
    }

    void verifyAnimations (AppController& controller)
    {
        beginTest ("The notice fades in and out on a live window and follows Windows animation settings");
        juce::Component window;
        NoticeBox box (controller, AppController::Page::cable);
        window.addChildComponent (box);
        // JUCE's Windows VBlank listener needs a window intersecting a monitor.
        window.setBounds (0, 0, 380, 100);
        window.setAlpha (0.0f);
        window.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses
                             | juce::ComponentPeer::windowIgnoresMouseClicks);
        window.setVisible (true);
        const auto intermediate = [&] { return box.getAlpha() > 0.0f && box.getAlpha() < 1.0f; };
        controller.report (tr (Text::captureTwice));
        box.refresh();
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil (intermediate, 1500), "opening");
        expect (test::pumpUntil ([&] { return box.isVisible() && box.getAlpha() == 1.0f; }, 1500));
        controller.dismissNotice();
        box.refresh();
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil (intermediate, 1500), "closing");
        expect (test::pumpUntil ([&] { return ! box.isVisible(); }, 1500));
        verifySliderMotion (window);

        beginTest ("Virtual cable slides in and back under the same tab, including a mid-turn reversal");
        {
            MainView view (controller);
            view.setSize (MainView::minimumWidth, MainView::minimumHeight);
            window.setSize (view.getWidth(), view.getHeight());
            window.addAndMakeVisible (view);
            auto& effects = view.panels();
            auto& cables = view.virtualCablePage();
            const auto sliding = [&]
            {
                return effects.isShowing() && cables.isShowing() && effects.getX() < 0 && cables.getX() > 0
                    && effects.getRight() == cables.getX();
            };
            const auto atEffects = [&] { return effects.isShowing() && effects.getX() == 0 && ! cables.isVisible(); };
            const auto atCables = [&] { return cables.isShowing() && cables.getX() == 0 && ! effects.isVisible(); };
            view.openVirtualDevices();
            if (theme::animationsAreEnabled())
                expect (test::pumpUntil (sliding, 1500), "opening cable manager");
            else
                expect (atCables());
            expect (test::pumpUntil (atCables, 1500));
            expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
            if (theme::animationsAreEnabled())
                expect (test::pumpUntil (sliding, 1500), "returning to effects");
            else
                expect (atEffects());
            const auto x = cables.getX();
            view.openVirtualDevices();
            if (theme::animationsAreEnabled())
                expectEquals (cables.getX(), x);
            expect (test::pumpUntil (atCables, 1500));
            view.showDirectPage (false);
            expect (test::pumpUntil (atEffects, 1500));
        }

        beginTest ("Tools fade in and the tab indicator follows rapid changes at minimum window size");
        {
            window.setSize (960, 524);
            CableTools tools (controller, 0);
            tools.placeIn (window.getLocalBounds());
            window.addAndMakeVisible (tools);
            tools.fadeIn();
            if (theme::animationsAreEnabled())
                expect (test::pumpUntil ([&] { return tools.getAlpha() > 0 && tools.getAlpha() < 1; }, 1500));
            expect (test::pumpUntil ([&] { return tools.getAlpha() == 1; }, 1500));
            const auto ru = currentLanguage() == Language::russian;
            auto* batch = findButton (tools, juce::String::fromUTF8 (ru ? "Группа" : "Batch"));
            auto* copies = findButton (tools, juce::String::fromUTF8 (ru ? "Копии" : "Backups"));
            auto* diagnostics = findButton (tools, juce::String::fromUTF8 (ru ? "Диагностика" : "Diagnostics"));
            if (! batch || ! copies || ! diagnostics) return expect (false, "Missing tools tabs");
            auto indicatorX = [&]
            {
                juce::Image strip (juce::Image::ARGB, tools.getWidth(), 2, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (strip);
                    g.setOrigin (0, 2 - batch->getBottom());
                    tools.paintOverChildren (g);
                }
                for (int x = 0; x < strip.getWidth(); ++x)
                    if (strip.getPixelAt (x, 0).getAlpha() > 127) return x;
                return -1;
            };
            expectEquals (indicatorX(), diagnostics->getX());
            batch->onClick();
            if (theme::animationsAreEnabled())
            {
                expect (test::pumpUntil ([&]
                {
                    const int x = indicatorX();
                    return x > diagnostics->getX() && x < batch->getX();
                }, 1500), "intermediate position");
            }
            copies->onClick();
            batch->onClick();
            expect (test::pumpUntil ([&] { return indicatorX() == batch->getX(); }, 1500), "last tab selected");
        }

        beginTest ("Opening one input above five outputs leaves the headers aligned throughout the animation");
        DirectRoutes routes (controller, {}, {});
        routes.open (false);
        routes.all().front()->setExpanded (false);
        for (int i = 0; i < 5; ++i)
            routes.add (EndpointDirection::render).setExpanded (false);
        DirectPage page (controller, routes);
        window.setSize (1080, 570 + RowMotion::height);
        page.setBounds (window.getLocalBounds());
        page.refresh (true);
        window.addAndMakeVisible (page);
        juce::ListBox* list = nullptr;
        findChainList (page, list);
        if (! list)
            return expect (false, "missing chain");
        auto* row = list->getParentComponent()->getParentComponent();
        auto* viewport = row->findParentComponentOfClass<juce::Viewport>();
        auto* first = viewport->getViewedComponent()->getChildComponent (0);
        for (auto* child : first->getChildren())
            if (auto* fold = dynamic_cast<IconButton*> (child); fold && fold->getTitle() == tr (Text::unfoldGroup))
            {
                expect (! viewport->getVerticalScrollBar().isVisible());
                const auto width = first->getWidth();
                expect (row->getWidth() == width);
                snapshot (page, "devices-closed");
                fold->onClick();
                expect (viewport->getVerticalScrollBar().isVisible());
                expect (first->getWidth() == width && row->getWidth() == width, "input and output widths during expansion");
                snapshot (page, "devices-opening");
                test::pumpMessages (220);
                snapshot (page, "devices-open");
                expectEquals (viewport->getViewPositionY(), RowMotion::height, "Input revealed below the application");
                viewport->setViewPosition (0, 0);
                verifyDeviceWheel (page, *first, *viewport);
                verifyNoticeOverlay (controller, page, *first, *viewport);
                fold->onClick();
                expect (! viewport->getVerticalScrollBar().isVisible() && first->getWidth() == width && row->getWidth() == width);
                snapshot (page, "devices-closing");
                return;
            }
        expect (false, "missing device header");
    }

    void verifyDeviceWheel (DirectPage& page, juce::Component& group, juce::Viewport& devices)
    {
        beginTest ("One wheel event scrolls either the plugin chain or the devices");
        juce::ListBox* list = nullptr;
        findChainList (group, list);
        if (! list)
            return expect (false, "missing input chain");
        auto& chain = *list->getViewport();
        const auto wheel = [&] (juce::Component& area, float amount = -0.2f)
        {
            auto* target = area.getComponentAt (60, 16);
            if (! target)
                return expect (false, "missing wheel target");
            const auto now = juce::Time::getCurrentTime();
            const juce::MouseEvent event { juce::Desktop::getInstance().getMainMouseSource(), {}, {}, juce::MouseInputSource::defaultPressure,
                                           0.0f, 0.0f, 0.0f, 0.0f, target, target, now, {}, now, 0, false };
            const juce::MouseWheelDetails delta { 0.0f, amount, false, false, false };
            const juce::Component::SafePointer<juce::Component> alive (target);
            target->mouseWheelMove (event, delta);
            // Immediate scrolling can discard the row before JUCE notifies recursive listeners.
            if (alive && target != &group && group.isParentOf (target))
                group.mouseWheelMove (event, delta);
        };
        const auto scroll = [&] (juce::Component& area, juce::Viewport& view, const juce::String& label, int steps = 1)
        {
            const juce::Component::SafePointer<juce::Viewport> viewport (&view);
            const auto bottom = view.getViewedComponent()->getHeight() - view.getViewHeight();
            const auto distance = juce::roundToInt (2.8 * view.getVerticalScrollBar().getSingleStepSize());
            const auto end = juce::jmin (bottom, distance * steps);
            expect (end > 0 && view.getViewPositionY() == 0, label + ": scrollable");
            for (int step = 0; step < steps; ++step)
                wheel (area);
            if (theme::animationsAreEnabled())
                expect (test::pumpUntil ([&] { return viewport && viewport->getViewPositionY() > 0 && viewport->getViewPositionY() < end; }, 1200),
                        label + ": intermediate frame");
            expect (test::pumpUntil ([&] { return viewport && viewport->getViewPositionY() == end; }, 1500), label + ": final position");
        };
        scroll (*list, chain, "inside a long chain", 2);
        expectEquals (devices.getViewPositionY(), 0);
        chain.setViewPosition (0, chain.getViewedComponent()->getHeight());
        wheel (*list);
        test::pumpMessages (100);
        expectEquals (devices.getViewPositionY(), 0, "at the end of the chain");
        chain.setViewPosition (0, 0);
        if (theme::animationsAreEnabled())
        {
            wheel (*list, -0.5f);
            expect (test::pumpUntil ([&] { return chain.getViewPositionY() > 0; }, 1200));
            const auto before = chain.getViewPositionY();
            wheel (*list, 0.05f);
            expect (test::pumpUntil ([&] { return chain.getViewPositionY() < before; }, 1200), "reverse immediately");
            chain.setViewPosition (0, 0);
        }
        scroll (group, devices, "on the device header");
        expectEquals (chain.getViewPositionY(), 0);
        devices.setViewPosition (0, 0);
        auto& catalog = page.catalog();
        catalog.setExpanded ("Northwind", true);
        catalog.setExpanded ("Fabrikam", true);
        for (auto* child : catalog.getChildren())
            if (auto* plugins = dynamic_cast<juce::ListBox*> (child))
            {
                auto& view = *plugins->getViewport();
                scroll (*plugins, view, "plugin catalogue");
                wheel (*plugins);
                view.setViewPosition (0, 5);
                test::pumpMessages (120);
                expectEquals (view.getViewPositionY(), 5, "a manual position overrides wheel motion");
                expectEquals (devices.getViewPositionY(), 0);
                view.setViewPosition (0, 0);
                const auto expanded = plugins->getListBoxModel()->getNumRows();
                catalog.setExpanded (tr (Text::builtins), false);
                const auto before = plugins->getListBoxModel()->getNumRows();
                expectEquals (expanded - before, 3, "the three built-ins start expanded");
                if (auto* vendor = plugins->getComponentAt (60, 16))
                {
                    sendMouse (*vendor, &juce::Component::mouseDown, 16, 16);
                    sendMouse (*vendor, &juce::Component::mouseUp, 16, 16);
                }
                expectEquals (plugins->getListBoxModel()->getNumRows(), expanded, "the vendor still opens on click");
                expectEquals (plugins->getSelectedRow(), 0);
            }
        {
            DropDown field;
            page.addAndMakeVisible (field);
            field.setBounds (20, 40, 260, 30);
            for (int i = 1; i <= 32; ++i) field.addItem ("Output " + juce::String (i), i);
            field.showPopup();
            const juce::Component::SafePointer<juce::Component> popup (juce::Component::getCurrentlyModalComponent());
            const juce::Component::SafePointer<juce::ListBox> rows (popup ? dynamic_cast<juce::ListBox*> (popup->getChildComponent (0)) : nullptr);
            if (! rows) return expect (false, "Missing output list");
            if (! test::pumpUntil ([&] { return popup && rows && popup->getHeight() == rows->getHeight() + 2; }, 1200))
                return expect (false, "Output list did not finish opening");
            scroll (*rows, *rows->getViewport(), "output list", 2);
            if (! rows) return expect (false, "Output list lost focus while scrolling");
            expectEquals (devices.getViewPositionY(), 0, "The page stays still under the popup");
            const auto selected = rows->getRowContainingPosition (60, 16) + 1;
            expect (selected > 1);
            if (auto* target = rows->getComponentAt (60, 16))
            {
                sendMouse (*target, &juce::Component::mouseDown, 16, 16);
                sendMouse (*target, &juce::Component::mouseUp, 16, 16);
            }
            expect (test::pumpUntil ([&] { return field.getSelectedId() == selected; }, 1000),
                    "Click selects the visible output after scrolling");
        }
        const auto height = page.getHeight();
        page.setSize (page.getWidth(), 740 + MonitorPanel::height + theme::gap);
        expect (! list->getVerticalScrollBar().isVisible() && devices.getVerticalScrollBar().isVisible());
        scroll (*list, devices, "all plugins fit");
        devices.setViewPosition (0, 0);
        page.setSize (page.getWidth(), height);
    }

    void verifyNoticeOverlay (AppController& controller, DirectPage& page, juce::Component& group, juce::Viewport& devices)
    {
        beginTest ("A notice overlays scrolled devices without resizing either viewport");
        auto& panel = *devices.getParentComponent();
        NoticeBox* notice = nullptr;
        for (auto* child : panel.getChildren())
            if (auto* box = dynamic_cast<NoticeBox*> (child))
                notice = box;
        juce::ListBox* list = nullptr;
        findChainList (group, list);
        if (! notice || ! list)
            return expect (false, "missing notice or plugin list");

        auto& plugins = *list->getViewport();
        devices.setViewPosition (0, 20);
        plugins.setViewPosition (0, 30);
        const auto outer = devices.getViewArea(), inner = plugins.getViewArea();
        const auto height = devices.getViewedComponent()->getHeight();
        expect (outer.getY() > 0 && inner.getY() > 0);
        const auto unchanged = [&]
        {
            return devices.getViewArea() == outer && plugins.getViewArea() == inner
                && devices.getViewedComponent()->getHeight() == height;
        };
        controller.report (AppController::Page::direct, tr (Text::loadingEffect, { "Test Gain" }));
        page.refresh();
        expect (test::pumpUntil ([&] { return notice->getAlpha() == 1.0f || ! unchanged(); }, 1500));
        expect (unchanged() && notice->isVisible() && devices.getBounds().contains (notice->getBounds()));
        expect (panel.getComponentAt (notice->getBounds().getCentre()) == notice, "above the rows");
        expect (notice->getRight() <= devices.getX() + devices.getViewWidth(), "scrollbar remains accessible");
        snapshot (page, "devices-notice");
        controller.dismissNotice (AppController::Page::direct);
        page.refresh();
        expect (test::pumpUntil ([&] { return ! notice->isVisible() || ! unchanged(); }, 1500));
        expect (unchanged() && ! notice->isVisible());
        plugins.setViewPosition (0, 0);
        devices.setViewPosition (0, 0);
    }

    void verifyNotices (AppController& controller, MainView& view)
    {
        beginTest ("A cable start conflict stays on the cable page, even when APO reports its own warning");
        NoticeBox* cable = nullptr;
        NoticeBox* direct = nullptr;
        NoticeBox* asio = nullptr;
        const auto find = [&] (auto& self, juce::Component& parent) -> void
        {
            for (auto* child : parent.getChildren())
                if (auto* box = dynamic_cast<NoticeBox*> (child))
                {
                    if (! box->findParentComponentOfClass<VoicePanel>() && ! box->findParentComponentOfClass<CablePage>())
                        (box->findParentComponentOfClass<DirectPage>() ? direct : view.panels().isParentOf (box) ? cable : asio) = box;
                }
                else
                    self (self, *child);
        };
        find (find, view);
        expect (cable && direct && asio);
        if (! cable || ! direct || ! asio)
            return;

        const auto chainBounds = [] (const NoticeBox& notice)
        {
            juce::ListBox* list = nullptr;
            findChainList (*notice.getParentComponent(), list);
            return list ? list->getBounds() : juce::Rectangle<int>();
        };
        view.showDirectPage (false);
        const auto beforeCable = chainBounds (*cable);
        controller.start();
        view.refresh();
        expect (cable->isVisible() && cable->getTooltip() == tr (Text::captureTwice));
        expect (! beforeCable.isEmpty() && chainBounds (*cable) == beforeCable);
        expectEquals (cable->getParentHeight() - cable->getBottom(), theme::gap);
        snapshot (view, "cable-notice");
        view.showDirectPage (true);
        expect (! direct->isVisible());
        controller.report (AppController::Page::direct, tr (Text::captureDuplicate));
        view.refresh();
        expect (direct->isVisible() && direct->getTooltip() == tr (Text::captureDuplicate));
        controller.dismissNotice (AppController::Page::direct);
        view.refresh();
        expect (! direct->isVisible() && cable->isVisible() && cable->getTooltip() == tr (Text::captureTwice));
        view.showPage (AppController::Page::asio);
        expect (! asio->isVisible());
        const auto beforeAsio = chainBounds (*asio);
        controller.report (AppController::Page::asio, tr (Text::asioChanged));
        view.refresh();
        expect (asio->getTooltip() == tr (Text::asioChanged) && cable->getTooltip() == tr (Text::captureTwice));
        expect (! beforeAsio.isEmpty() && chainBounds (*asio) == beforeAsio);
        expectEquals (asio->getParentHeight() - asio->getBottom(), theme::gap);
        snapshot (view, "asio-notice");
        controller.dismissNotice (AppController::Page::asio);
        view.showDirectPage (true);
        controller.dismissNotice();
        view.refresh();
        expect (! cable->isVisible());
    }

    void verifyDeviceProfiles (AppController& controller, MainView& view, DirectPage& page)
    {
        beginTest ("Profile commands use the selected device and preserve the cable chain");
        auto* route = page.selectedRoute();
        if (! route || route->chain().size() == 0)
            return expect (false, "missing device chain");
        const auto cable = controller.activeProfileId();
        const auto effect = route->chain()[0].record.id;
        const auto choose = [&] (Text command)
        {
            const auto menu = view.profileCommands();
            for (juce::PopupMenu::MenuItemIterator entry (menu); entry.next();)
                if (const auto& item = entry.getItem(); item.text == tr (command) && item.isEnabled && item.action)
                {
                    item.action();
                    return;
                }
            expect (false, tr (command));
        };
        const auto accept = [&] (Text button)
        {
            if (auto* found = findButton (view, tr (button)))
                found->onClick();
            else
                expect (false, tr (button));
            test::pumpMessages (40);
        };
        expect (route->sourceProfile() == cable);
        route->setBypassed (effect, true);
        expect (view.keyPressed (juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 0)));
        for (auto* child : view.getChildren())
            if (auto* sheet = dynamic_cast<NameSheet*> (child))
            {
                expectTextsFit (*sheet, "copy cable profile");
                snapshot (*sheet, currentLanguage() == Language::russian ? "profile-copy-ru" : "profile-copy-en");
            }
        accept (Text::cancel);
        expect (route->sourceProfile() == cable && route->chain()[0].record.bypassed && ! controller.chain()[0].record.bypassed);
        choose (Text::save);
        accept (Text::save);
        const auto copy = route->sourceProfile();
        expect (copy.isNotEmpty() && copy != cable && route->chain()[0].record.id == effect);
        if (copy == cable || copy.isEmpty())
            return;
        const ProfileStore store (controller.paths().profiles());
        Profile saved;
        juce::String warning;
        expect (store.load (copy, saved, warning).wasOk() && saved.effects.size() == 10
                && saved.effects[0].bypassed && saved.effects[0].id != effect);
        choose (Text::renameProfile);
        for (auto* child : view.getChildren())
            if (auto* sheet = dynamic_cast<NameSheet*> (child))
                for (auto* field : sheet->getChildren())
                    if (auto* editor = dynamic_cast<juce::TextEditor*> (field))
                        editor->setText ("Output chain", false);
        accept (Text::rename);
        route->setBypassed (effect, false);
        choose (Text::save);
        expect (store.load (copy, saved, warning).wasOk() && saved.name == "Output chain"
                && saved.effects.size() == 10 && ! saved.effects[0].bypassed);
        choose (Text::deleteProfile);
        accept (Text::remove);
        expect (route->sourceProfile().isEmpty() && route->chain().size() == 10 && route->chain()[0].record.id == effect);
        choose (Text::importLightHost);
        const auto file = makeImportFile();
        for (auto* child : view.getChildren())
            if (auto* sheet = dynamic_cast<ImportSheet*> (child))
                sheet->open (file);
        accept (Text::importCreate);
        file.deleteFile();
        expect (route->sourceProfile().isEmpty() && route->chain().size() == 10);
        expect (controller.profiles().size() == 3 && controller.activeProfileId() == cable);
        for (const auto& entry : controller.profiles())
            if (entry.name != "Music" && entry.id != cable)
            {
                controller.deleteProfile (entry.id);
                break;
            }
        choose (Text::newProfile);
        accept (Text::create);
        expect (route->sourceProfile().isNotEmpty() && route->chain().size() == 0);
        if (route->sourceProfile().isNotEmpty() && route->sourceProfile() != cable)
            controller.deleteProfile (route->sourceProfile());
        expect (controller.activeProfileId() == cable && ! controller.chain()[0].record.bypassed);
        view.refresh();
    }

    void verifyLiftedRow (juce::Component& row)
    {
        auto* panel = row.findParentComponentOfClass<GroupPanel>();
        if (panel)
            for (auto* child : panel->getChildren())
                if (auto* lifted = dynamic_cast<LiftedRow*> (child))
                {
                    const auto area = lifted->getLocalBounds().withSizeKeepingCentre (row.getWidth(), row.getHeight());
                    const auto image = lifted->createComponentSnapshot (lifted->getLocalBounds());
                    for (int x = 0; x < 2; ++x)
                        expect (image.getPixelAt (area.getX() + x, area.getY() + 16) == theme::accent, "keep both pixels of the stripe");
                    if (area.getHeight() > RowMotion::height + 1)
                        expect (image.getPixelAt (area.getX(), area.getY() + RowMotion::height) == theme::panel,
                                "the selection stripe ends at the header while dragging");
                    expect (image.getPixelAt (area.getRight() - 1, area.getY() + 16) == theme::selectedRow, "no border");
                    expect (image.getPixelAt (area.getX() - 2, area.getY() + 16).getAlpha() > 0, "shadow outside the row");
                    return;
                }
        expect (false, "missing lifted row");
    }

    void verifyDeviceOrder (AppController& controller, MainView& view, juce::Component& first, juce::Component& second)
    {
        beginTest ("Device rows move as a unit and keep the selected chain");
        auto& page = *first.findParentComponentOfClass<DirectPage>();
        auto& routes = controller.directRoutes();
        const auto* input = routes.all().front().get();
        const auto* output = routes.all().back().get();
        expectEquals (first.getHeight(), ChainPanel::rowHeight);
        expectEquals (second.getY(), first.getBottom());
        const auto row = first.createComponentSnapshot (first.getLocalBounds());
        expect (row.getPixelAt (1, 16) == theme::panel, "unselected device has the same background as an effect");
        expect (row.getPixelAt (1, first.getHeight() - 1) == theme::separator);
        juce::Component* appRow = nullptr;
        for (auto* sibling : first.getParentComponent()->getChildren())
            for (auto* child : sibling->getChildren())
                if (auto* field = dynamic_cast<DropDown*> (child); field && field->getTitle() == tr (Text::appSource))
                    appRow = sibling;
        expect (appRow && appRow->getY() == 0);
        if (appRow)
        {
            const auto moveApp = [&] (int delta)
            {
                sendMouse (*appRow, &juce::Component::mouseDown, 20, 20);
                sendMouse (*appRow, &juce::Component::mouseDrag, 20 + delta, 20);
                sendMouse (*appRow, &juce::Component::mouseUp, 20, 20);
            };
            moveApp (RowMotion::height);
            expect (appRow->getY() == first.getBottom() && second.getY() == appRow->getBottom());
            expect (! page.selectedRoute() && page.selectedApplication().endsWith ("Discord.exe"));
            juce::String warning;
            const auto order = Settings::load (controller.paths().settings(), warning).directRowOrder;
            expect (order == juce::StringArray { "", page.selectedApplication() } && routes.all().front().get() == input);
            snapshot (view, "application-between-devices");
            moveApp (-RowMotion::height);
            expect (appRow->getY() == 0 && controller.appSettings().directRowOrder.size() == 1);
        }
        const auto pullUp = [&]
        {
            sendMouse (second, &juce::Component::mouseDown, 20, 20);
            sendMouse (second, &juce::Component::mouseDrag, 20 - RowMotion::height, 20);
            expect (first.getY() > second.getY() && routes.all().front().get() == input);
        };
        pullUp();
        verifyLiftedRow (second);
        snapshot (view, "device-dragging");
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        expect (second.getAlpha() == 1.0f);
        sendMouse (second, &juce::Component::mouseUp, 20, 20);
        expect (first.getY() == RowMotion::height && routes.all().front().get() == input, "Keep the application above the restored input");
        pullUp();
        sendMouse (second, &juce::Component::mouseUp, 20, 20);
        expect (routes.all().front().get() == output && page.selectedRoute() == output);
        expect (routes.save());
        std::vector<DirectDraft> saved;
        expect (DirectDrafts::load (controller.paths().directDrafts(), saved) == DirectDrafts::Status::loaded);
        expect (saved.size() == 2 && saved[0].device == controller.appSettings().monitor && saved[1].device == controller.appSettings().input);
        sendMouse (second, &juce::Component::mouseDown, 20, 20);
        sendMouse (second, &juce::Component::mouseDrag, 200, 20);
        sendMouse (second, &juce::Component::mouseUp, 20, 20);
        expect (routes.all().front().get() == input && second.getY() > first.getY());

        beginTest ("Clicking below the device rows clears the selection");
        auto* viewport = first.findParentComponentOfClass<juce::Viewport>();
        auto* panel = viewport->getParentComponent();
        const auto y = viewport->getBottom() - 10;
        expect (page.selectedRoute() == output);
        expect (panel->getComponentAt (viewport->getX() + 40, y) == panel);
        sendMouse (*panel, &juce::Component::mouseDown, y, y);
        expect (page.selectedRoute() == nullptr);
        page.refresh();
        expect (page.selectedRoute() == nullptr);
        sendMouse (first, &juce::Component::mouseDown, 20, 20);
        sendMouse (first, &juce::Component::mouseUp, 20, 20);
        expect (page.selectedRoute() == input);
    }

    void verifyDraftChain (AppController& controller, MainView& view, juce::Component& first, juce::Component& second)
    {
        beginTest ("Device drafts use the same chain controls without editing each other or the live profile");
        juce::ListBox *input = nullptr, *output = nullptr;
        findChainList (first, input);
        findChainList (second, output);
        expect (input && output);
        if (! input || ! output)
            return;

        auto& draft = dynamic_cast<ChainController&> (second);
        const auto& chain = draft.chain();
        const auto& other = dynamic_cast<ChainController&> (first).chain();
        const auto original = chain[0].record.id, live = controller.chain()[0].record.id, neighbour = other[0].record.id;
        expect (original != live && original != neighbour && live != neighbour, "three chains with the same effect");
        expectEquals (chain.size(), 3);
        expect (! chain[0].isLoaded());
        auto* row = output->getComponentForRowNumber (0);
        expect (row != nullptr);
        if (! row)
            return;
        sendMouse (*row, &juce::Component::mouseDown, 20, 20);
        sendMouse (*row, &juce::Component::mouseDrag, 20 + ChainPanel::rowHeight, 20);
        expectEquals (chain.indexOf (original), 0);
        sendMouse (*row, &juce::Component::mouseUp, 20 + ChainPanel::rowHeight, 20);
        expectEquals (chain.indexOf (original), 1);
        expectEquals (output->getSelectedRow(), 1);
        output->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
        draft.setAllBypassed (true);
        findButton (view, tr (Text::cableTab))->onClick();
        findButton (view, tr (Text::directTab))->onClick();
        view.refresh();
        expect (chain.isAllBypassed() && chain[1].record.bypassed && chain[1].record.id == original);
        expect (! controller.chain().isAllBypassed() && ! controller.chain()[0].record.bypassed && controller.chain()[0].record.id == live);
        expect (other[0].record.id == neighbour && ! other[0].record.bypassed && ! other.isAllBypassed());
        draft.setAllBypassed (false);
        auto& target = dynamic_cast<ChainPanel&> (*output->getParentComponent());
        auto plugin = chain[0].record.plugin;
        plugin.name = "Dropped";
        target.itemDropped ({ ChainPanel::describePlugin (plugin), &view, { 100, output->getY() + 2 * ChainPanel::rowHeight } });
        expect (chain.size() == 4 && chain[2].record.plugin.name == plugin.name && ! chain[2].isLoaded(), "drop before the third plugin");
        output->selectRow (2);
        output->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
        expectEquals (chain.size(), 3);
        expectEquals (other.size(), 10);

        auto& catalog = first.findParentComponentOfClass<DirectPage>()->catalog();
        catalog.setExpanded ("Northwind", true);
        catalog.onAdd (plugin);
        expect (chain.size() == 4 && output->getSelectedRow() == 3 && other.size() == 10);
        output->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));

        output->selectRow (2);
        output->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        expect (chain[2].isLoaded() && chain[2].editorWindow != nullptr, "open the draft plugin editor");
        if (auto* editor = dynamic_cast<juce::DocumentWindow*> (chain[2].editorWindow.get()))
        {
            expectEquals (editor->getName(), chain[2].record.plugin.name);
            auto* close = editor->getCloseButton();
            auto* minimise = editor->getMinimiseButton();
            expect (close && minimise && close->isVisible() && minimise->isVisible()
                    && close->getX() >= minimise->getRight() && close->getBottom() <= editor->getContentComponent()->getY());
            expect (test::snapshot (*editor, "plugin-title"));
        }
        expect (chain[2].processor() != controller.chain()[9].processor() && ! controller.chain()[9].editorWindow);
        draft.setBypassed (chain[2].record.id, true);
        if (auto* unload = findButton (second, tr (Text::unloadEffect)))
        {
            const auto pluginName = chain[2].record.plugin.name;
            expect (unload->getTooltip() == tr (Text::unloadHint, { pluginName }));
            const auto bypassEnd = 47 + juce::GlyphArrangement::getStringWidthInt (theme::font(), pluginName)
                                 + 11 + juce::GlyphArrangement::getStringWidthInt (theme::font(), tr (Text::bypass));
            expect (unload->getX() >= bypassEnd && unload->getX() <= bypassEnd + 5, "Unload follows Bypass");
            expect (unload->getMouseCursor() == juce::MouseCursor::PointingHandCursor);
            expectTextsFit (second, "unload");
            const auto suffix = currentLanguage() == Language::russian ? "-ru" : "-en";
            snapshot (second, juce::String ("unload") + suffix);
            auto* pluginRow = unload->getParentComponent();
            const auto normalWidth = pluginRow->getWidth();
            pluginRow->setSize (240, pluginRow->getHeight());
            expect (unload->getY() > 0 && unload->getRight() < pluginRow->getWidth() - 28);
            snapshot (*pluginRow, juce::String ("unload-small") + suffix);
            pluginRow->setSize (normalWidth, pluginRow->getHeight());
            unload->onClick();
            expect (! chain[2].isLoaded() && ! chain[2].editorWindow && chain[2].record.unloaded, "unload closes the editor");
            auto* load = findButton (second, tr (Text::loadEffect));
            expect (load && load->getTooltip() == tr (Text::loadHint, { pluginName }), "Load replaces Edit with a tooltip");
            expectTextsFit (second, "load");
            snapshot (second, juce::String ("load") + suffix);
            if (load)
                load->onClick();
            expect (chain[2].isLoaded() && chain[2].record.bypassed, "Load preserves bypass");
        }
        else
            expect (false, "missing Unload link");
        draft.setBypassed (chain[2].record.id, false);
        if (chain[2].processor())
        {
            const auto& route = *controller.directRoutes().all().back();
            const ProfileStore store (controller.paths().profiles());
            Profile music, updated;
            juce::String warning;
            expect (store.load (route.sourceProfile(), music, warning).wasOk());
            chain[2].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
            expect (view.keyPressed (juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 0)));
            std::vector<DirectDraft> saved;
            expect (DirectDrafts::load (controller.paths().directDrafts(), saved) == DirectDrafts::Status::loaded);
            expect (saved.size() == 2 && saved[1].effects.size() == 3 && saved[1].effects[1].id == original
                    && saved[1].effects[1].bypassed && ! saved[1].effects[2].state.isEmpty());
            expect (store.load (route.sourceProfile(), updated, warning).wasOk() && updated.effects.size() == 3
                    && updated.effects[1].bypassed && updated.effects[2].state == chain[2].record.state);
            expect (store.save (music).wasOk(), "restore the fixture for the second language");
            expect (controller.notice (AppController::Page::direct) && controller.notice (AppController::Page::direct)->isConfirmation);
            controller.dismissNotice (AppController::Page::direct);
        }
        draft.removeEffect (juce::String (chain[2].record.id));
        const auto twoRows = second.getHeight();
        draft.removeEffect (juce::String (chain[1].record.id));
        expectEquals (second.getHeight(), twoRows - ChainPanel::rowHeight, "no spare row under a single plugin");
        expectEquals (output->getHeight(), ChainPanel::rowHeight);
        snapshot (second, "single-plugin");
        sendMouse (first, &juce::Component::mouseDown, 20, 20);
        input->selectRow (1);
    }

    void verifyDraftRestore (AppController& controller)
    {
        beginTest ("Device edits autosave and reopen independently without loading any plugin");
        const auto file = controller.paths().directDrafts();
        std::vector<DirectDraft> saved;
        expect (DirectDrafts::load (file, saved) == DirectDrafts::Status::loaded && saved.size() == 1);
        expect (saved.size() == 1 && saved[0].effects.size() == 10);
        if (saved.size() != 1 || saved[0].effects.size() != 10)
            return;
        expect (saved[0].device == controller.appSettings().input);
        const auto id = saved[0].effects[0].id;
        for (const bool reopen : { false, true })
        {
            DirectRoutes routes (controller, {}, {});
            routes.open (false);
            DirectPage page (controller, routes);
            page.setSize (1000, reopen ? 1000 : 500);
            page.refresh (true);
            juce::ListBox* list = nullptr;
            findChainList (page, list);
            expect (list != nullptr);
            if (! list)
                return;
            auto& panel = *list->getParentComponent();
            const auto line = panel.createComponentSnapshot ({ list->getX(), list->getY() - 1, list->getWidth(), 1 });
            expect (list->getVerticalScrollBar().isVisible() == ! reopen);
            expect (line.getPixelAt (list->getRowPosition (0, true).getWidth() - 1, 0) == theme::border);
            expect ((line.getPixelAt (line.getWidth() - 1, 0) == theme::border) == reopen, "separator stops before the scrollbar");
            auto& group = dynamic_cast<ChainController&> (*list->getParentComponent()->getParentComponent());
            const auto& chain = group.chain();
            expect (chain.size() == 10 && ! chain[0].isLoaded() && chain.indexOf (id) == (reopen ? 1 : 0));
            if (reopen)
            {
                expect (chain.isAllBypassed() && chain[1].record.bypassed);
                expect (! chain[9].isLoaded());
                group.openEditor (chain[9].record.id);
                expect (chain[9].isLoaded());
                if (auto* plugin = chain[9].processor())
                    expectWithinAbsoluteError (plugin->getParameters()[0]->getValue(), 0.75f, 1.0e-4f);
                continue;
            }
            group.moveEffect (id, 1);
            group.setBypassed (id, true);
            expect (test::pumpUntil ([&]
            {
                return DirectDrafts::load (file, saved) == DirectDrafts::Status::loaded && saved.size() == 1
                    && saved[0].effects.size() == 10 && saved[0].effects[1].id == id && saved[0].effects[1].bypassed;
            }, 2500));
            group.openEditor (chain[9].record.id);
            expect (chain[9].isLoaded());
            if (auto* plugin = chain[9].processor())
                plugin->getParameters()[0]->setValueNotifyingHost (0.75f);
            group.setAllBypassed (true); // destruction must flush before the debounce expires
        }
        verifyAnimations (controller);
        expect (file.replaceWithText ("{\"format\":\"vst-connector-apo-drafts\",\"version\":42}"));
        const auto newer = file.loadFileAsString();
        {
            DirectRoutes routes (controller, {}, {});
            routes.open (false);
            DirectPage page (controller, routes);
            page.setSize (960, 400);
            page.refresh (true);
            expect (! findButton (page, tr (Text::addInput))->isEnabled(), "Unsupported device drafts are read-only");
            expect (page.catalog().isEnabled(), "App editing is independent of device drafts");
            expectEquals (page.selectedApplication(), juce::String ("C:\\Voice Chat\\Discord.exe"));
        }
        expectEquals (file.loadFileAsString(), newer);
    }

    void verifySharedApplications (AppController& controller)
    {
        beginTest ("Two app rows share one named profile until an explicit Save As");
        ApplicationAudio saved (controller.paths());
        if (saved.rules().size() != 1) return expect (false, "Missing application fixture");
        auto discord = saved.rules().front();
        const auto music = std::ranges::find_if (controller.profiles(), [] (const auto& entry) { return entry.name == "Music"; });
        if (music == controller.profiles().end()) return expect (false, "Missing Music profile");
        discord.profile = music->id;
        ApplicationAudio::Rule player { "C:\\Tools\\LiveChanger.exe", ApplicationAudio::Rule::windowsDefault, discord.profile, false };
        expect (saved.save (discord) && saved.save (player));
        const auto count = controller.profiles().size();
        DirectRoutes routes (controller, {}, {});
        routes.open (false);
        DirectPage page (controller, routes);
        page.setSize (1180, 800);
        page.refresh (true);
        ChainController* first = nullptr;
        ChainController* second = nullptr;
        const auto locate = [&] (auto& self, juce::Component& parent) -> void
        {
            for (auto* child : parent.getChildren())
            {
                if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::appSource))
                {
                    auto*& row = box->getText().startsWith ("Discord") ? first : second;
                    row = dynamic_cast<ChainController*> (&parent);
                    for (auto* item : parent.getChildren())
                        if (auto* fold = dynamic_cast<IconButton*> (item); fold && fold->getTitle() == tr (Text::unfoldGroup))
                            fold->onClick();
                }
                self (self, *child);
            }
        };
        locate (locate, page);
        if (! first || ! second || first->chain().size() != 3 || second->chain().size() != 3)
            return expect (false, "Expected two Music rows");
        const auto id = first->chain()[2].record.id;
        first->setBypassed (id, true);
        expect (second->chain()[2].record.bypassed);
        second->setBypassed (id, false);
        expect (! first->chain()[2].record.bypassed);
        first->setAllBypassed (true);
        expect (first->chain().isAllBypassed() && ! second->chain().isAllBypassed());
        first->setAllBypassed (false);
        second->openEditor (id);
        auto* unchanged = dynamic_cast<juce::DocumentWindow*> (second->chain()[2].editorWindow.get());
        if (! unchanged) return expect (false, "Missing second Music editor");
        first->openEditor (id);
        auto* editor = dynamic_cast<juce::DocumentWindow*> (first->chain()[2].editorWindow.get());
        if (! editor) return expect (false, "Missing Music editor");
        first->chain()[2].processor()->getParameters()[0]->setValueNotifyingHost (0.625f);
        editor->closeButtonPressed();
        test::pumpMessages (80);
        const auto edited = first->chain()[2].record.state;
        expect (! edited.isEmpty() && edited == second->chain()[2].record.state);
        if (second->chain()[2].editorWindow.get() != unchanged)
            return expect (false, "A shared change closed the other editor");
        unchanged->closeButtonPressed();
        test::pumpMessages (80);
        expect (first->chain()[2].record.state == edited && second->chain()[2].record.state == edited,
                "Closing an unchanged editor cannot undo the other app's changes");
        second->openEditor (id);
        auto* reopened = dynamic_cast<juce::DocumentWindow*> (second->chain()[2].editorWindow.get());
        if (! reopened) return expect (false, "Could not reopen the shared effect");
        expectWithinAbsoluteError (second->chain()[2].processor()->getParameters()[0]->getValue(), 0.625f, 0.0001f);
        reopened->closeButtonPressed();
        test::pumpMessages (80);
        second->moveEffect (id, 0);
        expect (first->chain().indexOf (id) == 0);
        first->removeEffect (id);
        expect (second->chain().size() == 2 && controller.profiles().size() == count);
        const auto rules = ApplicationAudio (controller.paths()).rules();
        expect (rules.size() == 2 && rules[0].profile == discord.profile && rules[1].profile == discord.profile);
        page.saveApplicationProfile ("My own Music");
        expect (controller.profiles().size() == count + 1 && page.selectedProfile() != discord.profile);
        second->removeEffect (second->chain()[0].record.id);
        expect (first->chain().size() == 2);
    }

    void verifyCableAnimation (AppController& controller)
    {
        CablePage page (controller);
        page.setBounds (0, 0, 960, 400);
        page.setAlpha (0.0f);
        page.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresKeyPresses
                           | juce::ComponentPeer::windowIgnoresMouseClicks);
        page.setVisible (true);
        page.visit();
        page.refresh();
        auto* viewport = page.listPanel().findParentComponentOfClass<juce::Viewport>();
        if (! viewport)
            return expect (false, "Missing cable viewport");
        const auto wheel = [] (juce::Component& target, float delta)
        {
            const auto now = juce::Time::getCurrentTime();
            const auto point = target.getLocalBounds().getCentre().toFloat();
            target.mouseWheelMove ({ juce::Desktop::getInstance().getMainMouseSource(), point, {}, juce::MouseInputSource::defaultPressure,
                                     0, 0, 0, 0, &target, &target, now, point, now, 0, false },
                                   { 0, delta, false, false, false });
        };
        auto& settings = page.settingsPanel();
        const int startY = settings.getY();
        for (auto* child : settings.getChildren())
            if (auto* slider = dynamic_cast<TrackSlider*> (child))
            {
                const auto before = slider->getValue();
                wheel (*slider, -0.2f);
                expect (slider->getValue() == before - 1 && controller.virtualCables().front().mix.db == -1);
                wheel (*slider, 0.2f);
                test::pumpMessages (100);
                expect (slider->getValue() == before && settings.getY() == startY, "Wheel over the slider leaves its panel in place");
                break;
            }
        wheel (settings, -0.2f);
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil ([&] { return settings.getY() < startY && settings.getY() > startY - 45; }, 1200),
                    "Intermediate frame in the settings column");
        expect (test::pumpUntil ([&] { return settings.getY() == startY - 45; }, 1500));
        expectEquals (viewport->getViewPositionY(), 0, "The list stays still while the right column scrolls");
        juce::Component* columnBar = nullptr;
        for (auto* child : settings.getParentComponent()->getChildren())
            if (dynamic_cast<juce::ScrollBar*> (child) && child->isVisible() && child->getX() >= settings.getRight())
                columnBar = child;
        if (! columnBar)
            return expect (false, "Missing settings scrollbar");
        wheel (*columnBar, 0.2f);
        if (theme::animationsAreEnabled())
            expect (test::pumpUntil ([&] { return settings.getY() > startY - 45 && settings.getY() < startY; }, 1200),
                    "Wheel over the scrollbar also moves smoothly");
        expect (test::pumpUntil ([&] { return settings.getY() == startY; }, 1500));
        const auto animating = [&]
        {
            return std::ranges::any_of (viewport->getParentComponent()->getChildren(), [] (auto* item)
            {
                return dynamic_cast<GroupAnimation*> (item) && item->isVisible();
            });
        };
        for (auto* item : page.listPanel().getChildComponent (0)->getChildren())
            if (auto* button = dynamic_cast<IconButton*> (item); button && button->getTitle() == tr (Text::cableUnfold, { "Discord" }))
            {
                const int width = page.listPanel().getWidth();
                for (bool opening : { true, false })
                {
                    button->onClick();
                    expect (page.formatPanel().isVisible() == opening && page.listPanel().getWidth() == width);
                    expect (animating() == theme::animationsAreEnabled(), "Cable fold follows Windows animation settings");
                    expect (test::pumpUntil ([&] { return ! animating(); }, 1500), "Cable animation completes");
                    if (opening)
                    {
                        page.setSize (960, 200);
                        viewport->setViewPosition (0, 0);
                        const auto end = page.listPanel().getHeight() - viewport->getViewHeight();
                        expect (end > 0);
                        wheel (*viewport, -10.0f);
                        if (theme::animationsAreEnabled())
                            expect (test::pumpUntil ([&] { return viewport->getViewPositionY() > 0 && viewport->getViewPositionY() < end; }, 1200),
                                    "Intermediate frame in the cable list");
                        expect (test::pumpUntil ([&] { return viewport->getViewPositionY() == end; }, 1500));
                        wheel (viewport->getVerticalScrollBar(), 10.0f);
                        expect (test::pumpUntil ([&] { return viewport->getViewPositionY() == 0; }, 1500));
                        page.setSize (960, 400);
                    }
                }
                return;
            }
        expect (false, "Missing fold button");
    }

    void verifyCableDrag (AppController& controller, MainView& view, CablePage& page, const juce::String& code)
    {
        beginTest ("Drag an expanded cable with its format controls; save only on drop");
        auto* row = dynamic_cast<juce::Button*> (page.listPanel().getChildComponent (1));
        if (! row || row->getButtonText() != "Discord")
            return expect (false, "Missing second cable");
        for (auto* child : row->getChildren())
            if (auto* fold = dynamic_cast<IconButton*> (child); fold && fold->getTitle() == tr (Text::cableUnfold, { "Discord" }))
            {
                fold->onClick();
                break;
            }
        auto& format = page.formatPanel();
        expect (format.getParentComponent() == row && format.isVisible() && row->getHeight() > RowMotion::height);
        const auto initial = controller.virtualCables();
        const auto lift = [&]
        {
            sendMouse (*row, &juce::Component::mouseDown, 20, 20);
            sendMouse (*row, &juce::Component::mouseDrag, 20 - row->getY(), 20);
            verifyLiftedRow (*row);
            expect (row->getY() == 0 && controller.virtualCables() == initial);
        };
        lift();
        snapshot (view, "virtual-dragging-" + code);
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        sendMouse (*row, &juce::Component::mouseUp, 20, 20);
        expect (row->getAlpha() == 1.0f && row->getY() == RowMotion::height && controller.virtualCables() == initial);
        lift();
        sendMouse (*row, &juce::Component::mouseUp, 20, 20);
        auto expected = initial;
        std::swap (expected[0], expected[1]);
        CableStore::List saved;
        expect (controller.virtualCables() == expected && CableStore::load (controller.paths().cables(), saved) == CableStore::Status::loaded
                && saved == expected);
        expect (format.getParentComponent() == row && format.isVisible() && row->getToggleState() && row->getY() == 0);
        const auto image = row->createComponentSnapshot (row->getLocalBounds());
        for (int x = 0; x < 2; ++x)
        {
            expect (image.getPixelAt (x, RowMotion::height - 1) == theme::accent);
            expect (image.getPixelAt (x, RowMotion::height) == theme::panel);
            expect (image.getPixelAt (x, row->getHeight() - 2) == theme::panel);
        }
    }

    void verifyCablePage (AppController& controller, MainView& view, const juce::String& code)
    {
        view.showDirectPage (false);
        view.refresh();
        auto* open = findButton (view, tr (Text::virtualDevices));
        expect (open != nullptr && controller.simulatesCables());
        if (! open || ! controller.simulatesCables())
            return;
        open->onClick();
        auto* add = findButton (view, tr (Text::cableAdd));
        auto* sheet = add ? add->findParentComponentOfClass<CablePage>() : nullptr;
        expect (sheet != nullptr, "Open virtual devices: " + code);
        if (! sheet)
            return;
        const auto size = view.getBounds();
        view.setSize (MainView::minimumWidth, MainView::minimumHeight);
        auto* cable = findButton (view, tr (Text::cableTab));
        expect (cable && cable->getToggleState() && view.canOpenSheet() && sheet->isVisible() && ! view.panels().isVisible());
        auto* back = findButton (*sheet, tr (Text::cableBack));
        expect (back && back->getRight() < add->getX() && ! open->getParentComponent()->isVisible());
        if (back)
        {
            const auto backBounds = view.getLocalArea (back, back->getLocalBounds());
            back->onClick();
            expect (backBounds == view.getLocalArea (open, open->getLocalBounds()));
        }
        expect (view.panels().isVisible() && ! sheet->isVisible() && open->getParentComponent()->isVisible() && open->getBottom() < view.panels().getY());
        auto* toolbarSound = findButton (*open->getParentComponent(), tr (Text::openSoundSettings));
        auto* toolbarMute = findButton (*open->getParentComponent(), tr (controller.appSettings().muted ? Text::unmute : Text::mute));
        expect (toolbarSound && toolbarSound->onClick && toolbarMute && toolbarMute->onClick
                && open->getRight() < toolbarMute->getX() && toolbarMute->getRight() < toolbarSound->getX());
        open->onClick();
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)) && view.panels().isVisible());
        open->onClick();
        int right = 0;
        for (const auto& tab : { tr (Text::cableTab), tr (Text::directTab), juce::String ("ASIO"), tr (Text::voiceSpeed) })
        {
            const auto* button = findButton (view, tab);
            expect (button && button->getX() >= right, tab);
            if (button)
                right = button->getRight();
        }
        expect (! findButton (*sheet, tr (Text::openSoundSettings)));
        for (auto* child : sheet->getChildren())
            expect (! dynamic_cast<juce::TextEditor*> (child), "Dragging panels cannot focus a name field");
        const auto press = [&] (Text text)
        {
            if (text == Text::cancel)
                for (auto* child : sheet->getChildren())
                    if (auto* button = dynamic_cast<juce::TextButton*> (child); button && button->getButtonText() == tr (text)
                        && button->isVisible() && button->isEnabled())
                        return button->onClick();
            juce::Component& scope = text == Text::cableApply ? sheet->formatPanel() : static_cast<juce::Component&> (*sheet);
            if (auto* button = findButton (scope, tr (text)); button && button->isEnabled() && button->onClick)
                return button->onClick();
            expect (false, tr (text));
        };
        const auto startEdit = [&] (Text command) -> juce::TextEditor*
        {
            press (command);
            for (auto* child : view.getChildren())
                if (auto* dialog = dynamic_cast<Sheet*> (child))
                    for (auto* field : dialog->getChildren())
                        if (auto* input = dynamic_cast<juce::TextEditor*> (field))
                            return input;
            expect (false, "Missing cable editor");
            return nullptr;
        };
        const auto enterName = [] (juce::TextEditor& input, const juce::String& text)
        {
            input.setText (text, false);
            input.onTextChange();
        };
        const auto saveName = [&] (Text command, const juce::String& text)
        {
            if (auto* input = startEdit (command))
            {
                enterName (*input, text);
                input->onReturnKey();
                test::pumpMessages (30);
                expect (view.canOpenSheet(), "Save with Enter");
            }
        };
        auto* editor = startEdit (Text::cableAdd);
        if (! editor) return;
        auto* dialog = editor->getParentComponent();
        auto* create = findButton (*dialog, tr (Text::cableCreate));
        expect (create && ! create->isEnabled());
        if (! create) return;
        enterName (*editor, "   ");
        editor->onReturnKey();
        expect (! create->isEnabled());
        enterName (*editor, "Discord");
        expect (create->isEnabled());
        snapshot (view, "virtual-create-" + code);
        expect (controller.virtualCables().empty());
        const auto tray = menus::tray (controller, view, [] {}, [] {});
        int disabled = 0;
        juce::StringArray trayItems;
        for (juce::PopupMenu::MenuItemIterator item (tray); item.next();)
        {
            trayItems.add (item.getItem().text);
            if (item.getItem().text == tr (Text::settings) || item.getItem().text == tr (Text::virtualDevices))
                disabled += ! item.getItem().isEnabled;
        }
        const auto count = trayItems.size();
        expect (count >= 3 && trayItems[count - 3] == tr (Text::exitAll) && trayItems[count - 2] == tr (Text::exitApo)
                && trayItems[count - 1] == tr (Text::exitProgram));
        expectEquals (disabled, 2, "Tray shortcuts must preserve a pending confirmation");
        closeSheet (view);
        expect (controller.virtualCables().empty());
        saveName (Text::cableAdd, "  Discord  ");
        if (controller.virtualCables().size() != 1)
            return expect (false);
        const auto first = controller.virtualCables().front();
        auto* sound = findButton (*sheet, tr (Text::openSoundSettings));
        expect (sound && sound->onClick && sound->getTooltip() == tr (Text::cableSoundHint));
        expectEquals (first.name, juce::String ("Discord"));
        expect (first.listen == true && first.enabled && first.range.selected() == sar::Format()
                && first.destination == "*" && sheet->getTitle() == tr (Text::virtualDevices));
        auto* cableList = sheet->listPanel().findParentComponentOfClass<juce::Viewport>();
        if (! cableList)
            return expect (false, "Missing cable list");
        NoticeBox* createdBox = nullptr;
        for (auto* child : cableList->getParentComponent()->getChildren())
            if (auto* box = dynamic_cast<NoticeBox*> (child))
                createdBox = box;
        if (! createdBox || ! createdBox->isVisible())
            return expect (false, "Missing creation notice");
        const auto listBounds = cableList->getBounds();
        const auto settingsBounds = sheet->settingsPanel().getBounds();
        expect (listBounds.contains (createdBox->getBounds()) &&
                createdBox->getTooltip() == tr (Text::cableCreated, { first.name }));
        snapshot (view, "virtual-created-" + code);
        auto* dismiss = dynamic_cast<IconButton*> (createdBox->getComponentAt (createdBox->getWidth() - 20, createdBox->getHeight() / 2));
        expect (dismiss && dismiss->getTitle() == tr (Text::dismiss));
        if (code == "ru" && dismiss)
            dismiss->onClick();
        expect (test::pumpUntil ([&] { return ! createdBox->isVisible(); }, code == "ru" ? 800 : 4000),
                "The close button and timeout both dismiss the creation notice");
        expect (listBounds == cableList->getBounds() && settingsBounds == sheet->settingsPanel().getBounds());
        expect (! controller.notice (AppController::Page::virtualCable) && controller.virtualCables().front() == first);
        auto* heading = sheet->settingsPanel().getComponentAt (32, 40);
        auto* selectedName = dynamic_cast<TextLabel*> (heading);
        expect (selectedName && selectedName->getText() == first.name
                && selectedName->findColour (juce::Label::textColourId) == theme::accent
                && selectedName->getFont() == theme::font (24, true), "Selected cable uses the voice speed style");
        for (const int height : { 825, 784, 900, MainView::minimumHeight })
        {
            view.setSize (1247, height);
            expectEquals (sheet->enginePanel().getHeight(), 298, "Engine keeps its full height while the column scrolls");
            if (height == 825 || height == 784)
                snapshot (view, "virtual-fixed-" + juce::String (height) + "-" + code);
            if (height == 825 && juce::SystemStats::getEnvironmentVariable ("VSTC_SNAPSHOTS", {}).isNotEmpty())
            {
                VirtualCable browser { "Browser" }, music { "Music" };
                browser.listen = music.listen = true;
                browser.destination = music.destination = "*";
                browser.mix.db = -6;
                music.mix.db = -12;
                expect (controller.saveCables ({ first, browser, music }).wasOk());
                sheet->refresh();
                expectEquals (sheet->listPanel().getNumChildComponents(), 3);
                snapshot (view, "virtual-aligned-" + code);
                expect (controller.saveCables ({ first }).wasOk());
                sheet->refresh();
            }
        }
        view.setSize (MainView::minimumWidth, MainView::minimumHeight);
        const auto cablePage = AppController::Page::virtualCable;
        controller.reportTemporary (cablePage, "first", 20);
        controller.reportTemporary (cablePage, "second", 2000);
        test::pumpMessages (100);
        expect (controller.notice (cablePage) && controller.notice (cablePage)->text == "second",
                "The first timeout must not dismiss a newer notice");
        controller.dismissNotice (cablePage);
        expect (test::pumpUntil ([&] { return ! createdBox->isVisible(); }, 800));
        if (auto* log = findButton (*sheet, tr (Text::engineLog)))
        {
            auto& enginePanel = *log->getParentComponent();
            snapshot (enginePanel, "virtual-engine-" + code);
            int explained = 0;
            for (auto* child : enginePanel.getChildren())
                if (child->isVisible() && (dynamic_cast<DropDown*> (child) || dynamic_cast<TextLabel*> (child)))
                {
                    auto* hovered = enginePanel.getComponentAt (child->getBounds().getCentre());
                    auto* client = dynamic_cast<juce::TooltipClient*> (hovered);
                    expect (client && client->getTooltip().length() > 60, "Hovering the caption or value explains the setting");
                    ++explained;
                }
            expectEquals (explained, 10);
            for (auto* child : enginePanel.getChildren())
                if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::enginePreset))
                {
                    box->setSelectedId (3, juce::sendNotificationSync);
                    expect (controller.cableOptions().interval == 1 && box->getSelectedId() == 3);
                    findButton (enginePanel, tr (Text::cancel))->onClick();
                    expectEquals (box->getSelectedId(), 1);
                }
            for (auto* child : enginePanel.getChildren())
                if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::engineWorkers))
                {
                    box->setSelectedId (4, juce::sendNotificationSync);
                    sheet->refresh();
                    expect (controller.cableOptions().workers == 1 && box->getSelectedId() == 4);
                    findButton (enginePanel, tr (Text::cancel))->onClick();
                    expectEquals (box->getSelectedId(), 1);
                    for (int workers : { 2, 1 })
                    {
                        box->setSelectedId (workers, juce::sendNotificationSync);
                        findButton (enginePanel, tr (Text::cableApply))->onClick();
                        expectEquals (controller.cableOptions().workers, workers);
                    }
                }
        }
        else
            expect (false, "Missing engine panel");
        DropDown* vstBuffer = nullptr;
        for (auto* child : sheet->settingsPanel().getChildren())
            if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::cableBuffer))
                vstBuffer = box;
        expect (vstBuffer != nullptr, "Missing VST buffer");
        if (! vstBuffer)
            return;
        const auto checkAutoBuffer = [&] (int ms)
        {
            expectEquals (vstBuffer->getSelectedId(), 1);
            expectEquals (vstBuffer->getText(), tr (Text::cableBufferAuto, { juce::String (ms) }));
        };
        checkAutoBuffer (10);
        vstBuffer->setSelectedId (6, juce::sendNotificationSync);
        sheet->refresh();
        expectEquals (vstBuffer->getText(), tr (Text::milliseconds, { "5" }));
        expectEquals (controller.virtualCables().front().bufferMs, 5);
        expect (! findButton (sheet->settingsPanel(), tr (Text::cancel)) && ! findButton (sheet->settingsPanel(), tr (Text::cableApply)));
        vstBuffer->setSelectedId (1, juce::sendNotificationSync);
        expectEquals (controller.virtualCables().front().bufferMs, 0);
        checkAutoBuffer (10);
        {
            int controls = 0, channelMeters = 0;
            for (auto* child : sheet->settingsPanel().getChildren())
            {
                if (auto* meter = dynamic_cast<LevelMeter*> (child))
                {
                    meter->setPeak (0.5f, 0.2);
                    expect (meter->heldPeakDb() > -7.0f && meter->valueText().isEmpty(), "Channel meters have no duplicate dB readout");
                    meter->setPeak (1.0f, 0.2);
                    expect (meter->getTooltip() != tr (Text::clipping));
                    meter->setPeak (1.0f, 0.2, true);
                    expect (meter->getTooltip() == tr (Text::clipping));
                    meter->setPeak (1.0f, 2.0);
                    expect (meter->getTooltip() != tr (Text::clipping));
                    meter->reset();
                    ++channelMeters;
                }
                if (auto* slider = dynamic_cast<TrackSlider*> (child))
                {
                    expect (slider->getTitle() != tr (Text::cableCorrection));
                    expect (slider->getTooltip().isEmpty());
                    slider->setValue (-12, juce::sendNotificationSync);
                    ++controls;
                }
                if (auto* box = dynamic_cast<DropDown*> (child))
                    expect (box->getTitle() != tr (Text::cableChannels));
                if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child))
                    expect (toggle->getButtonText() != tr (Text::mute) && toggle->getButtonText() != tr (Text::requireVst));
            }
            expectEquals (channelMeters, 2);
            auto* cableMute = findButton (*sheet, tr (Text::mute));
            if (! cableMute || ! cableMute->onClick || ! sound)
                return expect (false, "Missing cable mute or sound settings button");
            expect (cableMute->isVisible() && cableMute->isEnabled() && cableMute->getWidth() == 136
                    && cableMute->getRight() + 10 == sound->getX() && cableMute->getY() == sound->getY()
                    && cableMute->getTooltip().contains (first.name));
            for (const bool muted : { true, false, true })
            {
                cableMute->onClick();
                sheet->refresh();
                expect (controller.virtualCables().front().mix.muted == muted && cableMute->getToggleState() == muted);
                expectEquals (cableMute->getButtonText(), tr (muted ? Text::unmute : Text::mute));
            }
            expect (controls == 2 && controller.virtualCables().front().mix == sar::Mix { -12, -12, sar::Mix::stereo, true });
            expectEquals (controller.virtualCables().front().ppm, first.ppm);
            expect (! controller.virtualCables().front().requireEffects);
            expect (! sheet->confirming() && first.samePair (controller.virtualCables().front()));
            snapshot (view, "virtual-mix-" + code);
            {
                CableTools tools (controller, 0);
                tools.placeIn (view.getLocalBounds());
                snapshot (tools, "tools-status-" + code);
                const bool ru = code == "ru";
                auto click = [&] (const char* r, const char* e)
                {
                    auto* button = findButton (tools, juce::String::fromUTF8 (ru ? r : e));
                    expect (button && button->isVisible());
                    if (button && button->onClick) button->onClick();
                };
                click ("Подробнее", "Details");
                snapshot (tools, "tools-detail-" + code);
                click ("Кратко", "Summary");
                const auto* latencyButton = findButton (tools, juce::String::fromUTF8 (ru ? "Задержка…" : "Latency…"));
                expect (latencyButton && ! latencyButton->isEnabled(), "No audio probe in simulation");
                auto* monitor = findButton (tools, "CPU / RAM");
                if (! monitor) return expect (false, "Missing VST monitor");
                monitor->setToggleState (true, juce::dontSendNotification);
                click ("CPU / RAM", "CPU / RAM");
                snapshot (tools, "tools-resources-" + code);
                expect (tools.diagnosticReport().contains ("100% CPU"));
                click ("К кабелям", "Back to cables");
                CableEngine::Reading health;
                health.state = CableEngine::State::ready;
                expect (CableTools::canProbe (health.cable, &health, false) && CableTools::canProbe (health.cable, &health, true));
                health.playback = true;
                expect (! CableTools::canProbe (health.cable, &health, false) && CableTools::canProbe (health.cable, &health, true),
                        "Only latency can mix with active playback");
                health.cable.mix.muted = true;
                expect (! CableTools::canProbe (health.cable, &health, true));
                health.cable.mix.muted = false;
                health.state = CableEngine::State::blocked;
                expect (! CableTools::canProbe (health.cable, &health, true));
                health.state = CableEngine::State::ready;
                health.playback = false;
                expect (CableTools::recommendations (health).isEmpty());
                health.stats.clipped = health.stats.late = 1;
                health.stats.processed = true;
                health.stats.load = 80;
                const auto advice = CableTools::recommendations (health);
                expect (advice.contains (juce::String::fromUTF8 (ru ? "усиление" : "gain"))
                        && advice.contains (juce::String::fromUTF8 (ru ? "буфер" : "buffer")) && advice.contains ("VST"));
                health.cable.bufferMs = 40;
                expect (! CableTools::recommendations (health).contains (juce::String::fromUTF8 (ru ? "буфер" : "buffer")));
                health.state = CableEngine::State::failed;
                expect (CableTools::recommendations (health).isEmpty());
                UsageSampler sampler;
                const auto usage = sampler.read (GetCurrentProcess());
                expect (usage.pid == GetCurrentProcessId() && usage.residentMiB > 0 && usage.cpu < 0);
                expect (sampler.read (nullptr).pid == 0 && sampler.read (GetCurrentThread(), true).residentMiB < 0);
                click ("Приложения", "Applications");
                snapshot (tools, "tools-apps-" + code);
                for (const auto& actionName : { juce::String::fromUTF8 (ru ? "Назначить" : "Assign"),
                                                juce::String::fromUTF8 (ru ? "Снять привязку" : "Remove binding") })
                {
                    const auto* button = findButton (tools, actionName);
                    expect (button && ! button->isEnabled(), "Choose an app before changing an assignment");
                }
                if (controller.simulatesCables())
                {
                    const auto journal = controller.paths().root.getChildFile ("cables.log.txt");
                    const auto original = journal.loadFileAsString();
                    expect (journal.appendText ("\n12:00  " + first.name + ": ready render capture profile failed=7 retry_s=5\n"
                                                "12:01  Other: test-excluded\n12:02  SAR skipped: 12\n"));
                    const auto diagnostics = tools.diagnosticReport();
                    expect (diagnostics.contains ("profile failed=7") && ! diagnostics.contains ("test-excluded")
                            && diagnostics.contains ("timer_us_requested=") && ! diagnostics.contains (controller.paths().root.getFullPathName()));
                    click ("Журнал", "Events");
                    snapshot (tools, "tools-events-" + code);
                    juce::String eventsText;
                    for (auto* child : tools.getChildren())
                        if (auto* events = dynamic_cast<juce::TextEditor*> (child); events && events->isVisible())
                            eventsText = events->getText();
                    expect (eventsText.contains (juce::String::fromUTF8 (ru ? "повтор через 5 с" : "retry in 5 s"))
                            && eventsText.contains ("12:02") && ! eventsText.contains ("test-excluded"));
                    expect (journal.replaceWithText (original));
                }
                click ("Каналы", "Channels");
                TrackSlider* trim = nullptr;
                juce::ToggleButton* strict = nullptr;
                DropDown *stereo = nullptr, *vst = nullptr, *profile = nullptr;
                for (auto* child : tools.getChildren())
                {
                    if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child); toggle && toggle->getButtonText() == tr (Text::requireVst))
                        strict = toggle;
                    if (auto* track = dynamic_cast<TrackSlider*> (child); track && track->getTitle() == tr (Text::cableCorrection))
                        trim = track;
                    if (auto* box = dynamic_cast<DropDown*> (child))
                    {
                        if (box->getTitle() == tr (Text::cableChannels)) stereo = box;
                        if (box->getTitle().contains ("VST")) vst = box;
                        if (box->getTitle() == juce::String::fromUTF8 (ru ? "Профиль" : "Profile")) profile = box;
                    }
                }
                expect (trim && trim->isVisible() && trim->getTooltip().isNotEmpty());
                expect (stereo && stereo->isVisible() && vst && vst->getNumItems() == 2 && profile && ! profile->isVisible());
                if (! trim || ! stereo || ! vst || ! profile || ! strict) return expect (false, "Missing channel controls");
                expect (strict->isVisible() && ! strict->getToggleState() && strict->getTooltip().isNotEmpty()
                        && strict->getY() >= vst->getBottom());
                strict->setToggleState (true, juce::sendNotificationSync);
                expect (! controller.virtualCables().front().requireEffects);
                vst->setSelectedId (2, juce::sendNotificationSync);
                expect (profile->isVisible() && ! findButton (tools, tr (Text::cableApply))->isEnabled());
                snapshot (tools, "tools-profile-" + code);
                vst->setSelectedId (1, juce::sendNotificationSync);
                expect (! profile->isVisible());
                stereo->setSelectedId (sar::Mix::swap + 1, juce::sendNotificationSync);
                expectEquals (controller.virtualCables().front().mix.mode, first.mix.mode);
                trim->setValue (-12, juce::sendNotificationSync);
                expectEquals (controller.virtualCables().front().ppm, first.ppm);
                click ("Применить", "Apply");
                const auto expected = controller.virtualCables().front();
                expect (expected.mix.mode == sar::Mix::swap && expected.isolatedProfile.isEmpty() && expected.requireEffects);
                expectEquals (expected.ppm, -12);
                trim->setValue (25, juce::sendNotificationSync);
                click ("Диагностика", "Diagnostics");
                expect (! trim->isVisible() && ! strict->isVisible());
                click ("Каналы", "Channels");
                expect (strict->isVisible() && strict->getToggleState());
                expectEquals (juce::roundToInt (trim->getValue()), -12);
                snapshot (tools, "tools-channels-" + code);
                click ("Копии", "Backups");
                snapshot (tools, "tools-backup-" + code);
                click ("Дублировать", "Duplicate");
                const auto& list = controller.virtualCables();
                expect (list.size() == 2 && ! list.back().enabled && list.back().id != first.id
                        && list.back().mix == list.front().mix && list.back().name != first.name);
                expect (list.front() == expected && list.back().ppm == -12);
                auto wide = list.back();
                wide.range.low.count = wide.range.high.count = 8;
                wide.ppm = 50;
                wide.autoClock = true;
                wide.isolatedProfile = juce::Uuid().toDashedString();
                expect (controller.saveCables ({ expected, wide }).wasOk());
                click ("Каналы", "Channels");
                for (auto* child : tools.getChildren())
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->getText() == first.name)
                        box->setSelectedId (3, juce::sendNotificationSync);
                expectEquals (juce::roundToInt (trim->getValue()), 50);
                trim->setValue (42, juce::sendNotificationSync);
                snapshot (tools, "tools-channels-wide-" + code);
                click ("Применить", "Apply");
                wide.ppm = 42;
                expect (list.front() == expected && list.back() == wide, "Trim changes only the selected cable's ppm");
                click ("Матрица", "Matrix");
                click ("По порядку", "Sequential");
                snapshot (tools, "tools-matrix-" + code);
                click ("Применить", "Apply");
                expect (list.back().matrix && (*list.back().matrix)[7][7] == 100 && (*list.back().matrix)[7][0] == 0);
                click ("Группа", "Batch");
                auto* applyBatch = findButton (tools, juce::String::fromUTF8 (ru ? "Применить…" : "Apply…"));
                if (! applyBatch) return expect (false, "Missing batch controls");
                expect (! applyBatch->isEnabled());
                TrackSlider* amount = nullptr;
                SmoothViewport* batchList = nullptr;
                for (auto* child : applyBatch->getParentComponent()->getChildren())
                {
                    if (auto* track = dynamic_cast<TrackSlider*> (child)) amount = track;
                    if (auto* scroll = dynamic_cast<SmoothViewport*> (child)) batchList = scroll;
                }
                if (! amount || ! batchList) return expect (false, "Missing batch slider or list");
                const auto row = [&] (int i) { return dynamic_cast<juce::ToggleButton*> (batchList->getViewedComponent()->getChildComponent (i)); };
                if (! row (0) || ! row (1)) return expect (false, "Missing batch rows");
                const auto beforeBatch = list;
                snapshot (tools, "tools-batch-empty-" + code);
                click ("Выбрать все", "Select all");
                expect (row (0)->getToggleState() && row (1)->getToggleState());
                expect (! applyBatch->isEnabled(), "Both cables are already muted");
                click ("Вернуть звук", "Unmute");
                expect (applyBatch->isEnabled() && row (1)->getDescription().contains (juce::String::fromUTF8 ("→")));
                snapshot (tools, "tools-batch-" + code);
                click ("Применить…", "Apply…");
                expect (list == beforeBatch, "Batch waits for confirmation");
                click ("Отмена", "Cancel");
                click ("Баланс", "Balance");
                expect (amount->isVisible() && amount->getMinimum() == -100 && amount->getMaximum() == 100);
                expect (! row (1)->isEnabled() && ! row (1)->getToggleState() && row (0)->getToggleState());
                amount->setValue (25, juce::sendNotificationSync);
                click ("Применить…", "Apply…");
                snapshot (tools, "tools-batch-balance-" + code);
                amount->setValue (-35, juce::sendNotificationSync);
                expect (list == beforeBatch && applyBatch->getButtonText() == juce::String::fromUTF8 (ru ? "Применить…" : "Apply…"));
                click ("Применить…", "Apply…");
                click ("Подтвердить", "Confirm");
                auto changed = beforeBatch;
                changed.front().mix.balance = -35;
                expect (list == changed && ! row (0)->getToggleState() && ! applyBatch->isEnabled());
                click ("Громкость", "Volume");
                expect (amount->getMinimum() == -60 && amount->getMaximum() == 12 && row (1)->isEnabled());
                click ("Выбрать все", "Select all");
                amount->setValue (-6, juce::sendNotificationSync);
                changed.front().ppm = 17;
                expect (controller.saveCables (changed).wasOk());
                click ("Применить…", "Apply…");
                expect (list == changed && applyBatch->getButtonText() == juce::String::fromUTF8 (ru ? "Применить…" : "Apply…"),
                        "Refresh stale preview before confirmation");
                click ("Применить…", "Apply…");
                changed.front().ppm = 18;
                expect (controller.saveCables (changed).wasOk());
                click ("Подтвердить", "Confirm");
                expect (list == changed, "Do not overwrite a change made during confirmation");
                click ("Применить…", "Apply…");
                click ("Снять выбор", "Clear selection");
                expect (list == changed && ! applyBatch->isEnabled());
                row (1)->setToggleState (true, juce::sendNotificationSync);
                click ("Применить…", "Apply…");
                click ("Подтвердить", "Confirm");
                changed.back().mix.db = -6;
                expect (list == changed, "Disabled cable keeps its state and matrix");
                click ("Если VST недоступен", "If VST is unavailable");
                click ("Выбрать все", "Select all");
                expect (! amount->isVisible() && applyBatch->isEnabled());
                click ("Применить…", "Apply…");
                click ("Подтвердить", "Confirm");
                for (auto& c : changed) c.requireEffects = false;
                expect (list == changed);
                click ("Звук", "Sound");
                click ("Вернуть звук", "Unmute");
                click ("Выбрать все", "Select all");
                click ("Применить…", "Apply…");
                click ("Подтвердить", "Confirm");
                for (auto& c : changed) c.mix.muted = false;
                expect (list == changed);
                click ("Компоненты", "Components");
                auto* refreshButton = findButton (tools, juce::String::fromUTF8 (ru ? "Обновить статус" : "Refresh status"));
                expect (refreshButton && ! refreshButton->getMouseClickGrabsKeyboardFocus() && refreshButton->getWantsKeyboardFocus());
                click ("Обновить статус", "Refresh status");
                click ("Копии", "Backups");
                expect (refreshButton == findButton (tools, juce::String::fromUTF8 (ru ? "Дублировать" : "Duplicate")));
                click ("Компоненты", "Components");
                juce::String serviceReport;
                DropDown* components = nullptr;
                for (auto* child : tools.getChildren())
                {
                    if (auto* reportEditor = dynamic_cast<juce::TextEditor*> (child))
                        serviceReport = reportEditor->getText();
                    if (auto* box = dynamic_cast<DropDown*> (child); box && box->isVisible() && box->getNumItems() == 3)
                        components = box;
                }
                expect (serviceReport.contains ("VST Connector") && serviceReport.contains ("SAR:") && serviceReport.contains ("APO:"));
                snapshot (tools, "tools-service-" + code);
                if (! components) return expect (false, "Missing component selector");
                for (int id = 1; id <= 3; ++id)
                {
                    components->setSelectedId (id, juce::sendNotificationSync);
                    int disabledActions = 0;
                    for (auto* child : tools.getChildren())
                        if (auto* button = dynamic_cast<juce::TextButton*> (child); button && button->isVisible() && ! button->isEnabled())
                            ++disabledActions;
                    expect (disabledActions >= 2, "Component maintenance is unavailable in simulations");
                    if (id > 1) snapshot (tools, (id == 2 ? "tools-driver-" : "tools-apo-") + code);
                }
            }
            DetailsSheet details (controller, AppController::Page::virtualCable);
            details.placeIn (view.getLocalBounds());
            for (auto* child : details.getChildren())
                if (auto* box = dynamic_cast<DropDown*> (child))
                {
                    box->setSelectedId (2, juce::sendNotificationSync);
                    expect (box->getText() == first.name);
                    snapshot (details, "virtual-one-" + code);
                }
            expect (controller.saveCables ({ first }).wasOk());
            sheet->refresh();
        }
        const auto rowAction = [&] (Text command)
        {
            for (auto* child : sheet->listPanel().getChildComponent (0)->getChildren())
                if (auto* button = dynamic_cast<juce::Button*> (child); button && button->getTitle() == tr (command, { "Discord" })
                    && button->isEnabled() && button->onClick)
                    return button->onClick();
            expect (false, tr (command, { "Discord" }));
        };
        expect (! sheet->formatPanel().isVisible());
        rowAction (Text::cableDisable);
        expect (! controller.needsCables() && ! controller.virtualCables().front().enabled);
        auto* disabledMute = findButton (*sheet, tr (Text::mute));
        expect (disabledMute && ! disabledMute->isEnabled());
        sheet->updateMeters (0.25);
        expect (std::ranges::any_of (sheet->listPanel().getChildComponent (0)->getChildren(), [] (auto* child)
        {
            const auto* meter = dynamic_cast<LevelMeter*> (child);
            return meter && meter->isVisible() && meter->valueText() == juce::String::fromUTF8 ("−∞ dB");
        }), "Disabled cable shows silence");
        snapshot (view, "virtual-disabled-" + code);
        CableStore::List savedDisabled;
        expect (CableStore::load (controller.paths().cables(), savedDisabled) == CableStore::Status::loaded
                && savedDisabled == controller.virtualCables());
        rowAction (Text::cableEnable);
        expect (controller.virtualCables().front() == first);
        if (code == "ru")
            verifyCableAnimation (controller);
        rowAction (Text::cableUnfold);
        expect (sheet->formatPanel().isVisible());
        expect (sheet->formatPanel().getMouseCursor() == juce::MouseCursor::NormalCursor);
        expect (sheet->formatPanel().getTitle() == tr (Text::cableFormats));
        std::vector<juce::ComboBox*> limits;
        juce::ToggleButton* processing = nullptr;
        for (auto* child : sheet->formatPanel().getChildren())
            if (auto* box = dynamic_cast<juce::ComboBox*> (child))
            {
                expect (box->isVisible() && box->isEnabled() == (limits.size() < 3) && box->getTooltip().isNotEmpty());
                limits.push_back (box);
            }
            else if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child))
                processing = toggle;
        if (limits.size() != 6)
            return expect (false, "Expected device and processing formats");
        for (auto* box : limits)
            expect (! box->isTextEditable());
        for (auto* box : { limits[0], limits[3] })
        {
            expectEquals (box->getSelectedId(), 48000);
            expectEquals (box->getNumItems(), 15);
            expectEquals (box->getItemId (0), 8000);
            expectEquals (box->getItemId (14), 192000);
        }
        expectEquals (limits[1]->getItemId (0), 8);
        expect (! findButton (sheet->formatPanel(), tr (Text::cableApply))->isEnabled());
        if (! processing)
            return expect (false, "Missing audio processing toggle");
        expect (! processing->getToggleState() && processing->getButtonText() == tr (Text::cableProcessing));
        processing->setToggleState (true, juce::sendNotificationSync);
        expect (limits[3]->isEnabled() && ! limits[3]->isItemEnabled (96000) && ! limits[4]->isItemEnabled (24));
        limits[3]->setSelectedId (8000, juce::sendNotificationSync);
        limits[4]->setSelectedId (8, juce::sendNotificationSync);
        press (Text::cableApply);
        expect (! sheet->confirming() && first.samePair (controller.virtualCables().front()));
        expect (controller.virtualCables().front().processing == sar::Format { 8000, 8, 2 });
        expect (std::ranges::any_of (sheet->formatPanel().getChildren(), [] (auto* item)
        {
            auto* label = dynamic_cast<TextLabel*> (item);
            return label && label->isVisible() && label->getText() == tr (Text::cableWindowsFormat,
                   { tr (Text::cableSelected, { formatRate (48000), "16", "2" }) });
        }));
        snapshot (view, "virtual-processing-" + code);
        processing->setToggleState (false, juce::sendNotificationSync);
        press (Text::cableApply);
        expect (! sheet->confirming() && controller.virtualCables().front() == first);
        limits[0]->setSelectedId (32000, juce::sendNotificationSync);
        expectEquals (limits[3]->getSelectedId(), 32000);
        limits[1]->setSelectedId (24, juce::sendNotificationSync);
        expectEquals (limits[4]->getSelectedId(), 24);
        press (Text::cableApply);
        expect (sheet->confirming() && first.samePair (controller.virtualCables().front()));
        press (Text::cancel);
        expectEquals (limits[0]->getSelectedId(), 48000);
        expectEquals (limits[4]->getSelectedId(), 16);
        limits[2]->setSelectedId (1, juce::sendNotificationSync);
        limits[1]->setSelectedId (24, juce::sendNotificationSync);
        limits[0]->setSelectedId (44100, juce::sendNotificationSync);
        snapshot (view, "virtual-device-" + code);
        press (Text::cableApply);
        snapshot (view, "virtual-format-confirm-" + code);
        press (Text::cableConfirm);
        expect (controller.virtualCables().front().id == first.id
                && controller.virtualCables().front().range.selected() == sar::Format { 44100, 24, 1 });
        limits[0]->setSelectedId (192000, juce::sendNotificationSync);
        press (Text::cableApply);
        press (Text::cableConfirm);
        checkAutoBuffer (10);
        for (int i = 0; i < 3; ++i)
            limits[i]->setSelectedId (std::array { 48000, 16, 2 }[i % 3], juce::sendNotificationSync);
        press (Text::cableApply);
        press (Text::cableConfirm);
        checkAutoBuffer (10);
        editor = startEdit (Text::cableAdd);
        if (! editor) return;
        dialog = editor->getParentComponent();
        enterName (*editor, " discord ");
        create = findButton (*dialog, tr (Text::cableCreate));
        expect (create && ! create->isEnabled());
        const auto duplicate = [&]
        {
            return std::ranges::any_of (dialog->getChildren(), [] (auto* child)
            {
                const auto* label = dynamic_cast<TextLabel*> (child);
                return label && label->getText() == tr (Text::cableDuplicateName);
            });
        };
        expect (duplicate());
        snapshot (view, "virtual-duplicate-" + code);
        enterName (*editor, "Voice chat");
        expect (create && create->isEnabled() && ! duplicate());
        closeSheet (view);
        editor = startEdit (Text::rename);
        if (! editor) return;
        dialog = editor->getParentComponent();
        expect (controller.virtualCables().front() == first && ! findButton (*dialog, tr (Text::cableRecreate))->isEnabled());
        enterName (*editor, "Voice chat");
        snapshot (view, "virtual-recreate-" + code);
        const auto originalLanguage = currentLanguage();
        for (auto language : { originalLanguage == Language::russian ? Language::english : Language::russian, originalLanguage })
        {
            controller.setLanguage (language);
            view.refresh();
            auto* confirm = findButton (*dialog, tr (Text::cableRecreate));
            expect (confirm && confirm->isEnabled());
            expect (std::ranges::any_of (dialog->getChildren(), [] (auto* child)
            {
                auto* label = dynamic_cast<TextLabel*> (child);
                return label && label->isVisible() && label->getText() == tr (Text::cableRenameWarning);
            }));
            expect (controller.virtualCables().front() == first && ! view.canOpenSheet());
        }
        closeSheet (view);
        expect (controller.virtualCables().front() == first);
        saveName (Text::rename, "Voice chat");
        const auto recreated = controller.virtualCables().front();
        expect (recreated.name == "Voice chat" && recreated.id != first.id);
        CableStore::List saved;
        expect (CableStore::load (controller.paths().cables(), saved) == CableStore::Status::loaded
                && saved == CableStore::List { recreated });
        const auto longName = juce::String::repeatedString ("W", 62) + "1";
        const auto nextName = longName.dropLastCharacters (1) + "2";
        saveName (Text::rename, longName);
        editor = startEdit (Text::rename);
        if (! editor) return;
        expectEquals (editor->getText(), longName);
        enterName (*editor, nextName);
        expectEquals (editor->getText(), nextName);
        snapshot (view, "virtual-long-name-" + code);
        closeSheet (view);
        expect (controller.virtualCables().front().name == longName);
        saveName (Text::rename, recreated.name);
        for (auto cableName : { "Discord", "Music", "Browser", "Games", "OBS", "Microphone" })
            saveName (Text::cableAdd, cableName);
        expect (controller.virtualCables().size() == 7 && view.canOpenSheet() && findButton (*sheet, tr (Text::cableAdd)));
        for (auto* row : sheet->listPanel().getChildren())
        {
            LevelMeter* meter = nullptr;
            TextLabel* status = nullptr;
            TextLabel* cableName = nullptr;
            for (auto* child : row->getChildren())
            {
                if (auto* level = dynamic_cast<LevelMeter*> (child))
                    meter = level;
                if (auto* label = dynamic_cast<TextLabel*> (child))
                    (label->getText() == tr (Text::cableWaiting) ? status : cableName) = label;
            }
            expect (meter && cableName && status && status->getWidth() >= 78 && cableName->getRight() == status->getX()
                    && cableName->getBottom() == meter->getY() && meter->getRight() == status->getRight()
                    && meter->getBottom() == status->getBottom() + LevelMeter::deviceBarSpace,
                    "At minimum width the level sits under the name and the scale under the status");
        }
        for (auto* child : sheet->getChildren())
            if (child->isVisible())
                expect (! child->getBounds().isEmpty() && sheet->getLocalBounds().contains (child->getBounds()));
        expectTextsFit (*sheet, code);
        snapshot (view, "virtual-devices-" + code);
        for (auto* child : sheet->getChildren())
            expect (! dynamic_cast<juce::ToggleButton*> (child), "Listen belongs only in cable settings");
        saveName (Text::cableAdd, longName);
        expect (controller.virtualCables().size() == 8 && controller.virtualCables().back().listen == true);
        {
            CableTools tools (controller, 0);
            tools.placeIn ({ 0, 0, 960, 524 });
            const auto click = [&] (const char* r, const char* e)
            {
                auto* button = findButton (tools, juce::String::fromUTF8 (code == "ru" ? r : e));
                if (! button) return expect (false, "Missing batch button");
                button->onClick();
            };
            click ("Группа", "Batch");
            click ("Если VST недоступен", "If VST is unavailable");
            click ("Тишина", "Silence");
            click ("Выбрать все", "Select all");
            auto* apply = findButton (tools, juce::String::fromUTF8 (code == "ru" ? "Применить…" : "Apply…"));
            if (! apply) return expect (false, "Missing batch apply");
            SmoothViewport* scroll = nullptr;
            for (auto* child : apply->getParentComponent()->getChildren())
                if (auto* viewport = dynamic_cast<SmoothViewport*> (child)) scroll = viewport;
            if (! scroll) return expect (false, "Missing batch viewport");
            auto* rows = scroll->getViewedComponent();
            auto* last = dynamic_cast<juce::ToggleButton*> (rows->getChildComponent (7));
            if (! last) return expect (false, "Missing eighth cable");
            expect (last->getToggleState() && last->getTooltip().startsWith (longName));
            expect (scroll->getViewArea().getBottom() == last->getY(), "Seven whole rows fit at minimum size");
            rows->getChildComponent (7)->focusGained (juce::Component::focusChangedByTabKey);
            expect (scroll->getViewPositionY() == last->getHeight() && scroll->getViewArea().contains (last->getBounds()));
            snapshot (tools, "tools-batch-many-" + code);
            rows->getChildComponent (0)->focusGained (juce::Component::focusChangedByTabKey);
            expectEquals (scroll->getViewPositionY(), 0);
            click ("Громкость", "Volume");
            for (auto* child : apply->getParentComponent()->getChildren())
                if (auto* track = dynamic_cast<TrackSlider*> (child)) track->setValue (-6, juce::sendNotificationSync);
            snapshot (tools, "tools-batch-volume-" + code);
        }
        saveName (Text::rename, "Eighth");
        const auto rowControl = [&] (const juce::String& cable, const juce::String& title) -> juce::Component*
        {
            for (auto* row : sheet->listPanel().getChildren())
                if (auto* button = dynamic_cast<juce::Button*> (row); button && button->getButtonText() == cable)
                    for (auto* child : row->getChildren())
                        if (child->getTitle() == title)
                            return child;
            return nullptr;
        };
        const auto appField = [&] (const juce::String& cable)
        {
            return dynamic_cast<juce::ComboBox*> (rowControl (cable, tr (Text::cableApp) + ": " + cable));
        };
        for (auto* child : sheet->settingsPanel().getChildren())
        {
            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child); toggle && toggle->getButtonText() == tr (Text::cableListen))
            {
                expect (toggle->getTooltip() == tr (Text::cableListenHint));
                expect (toggle->isEnabled() && toggle->getToggleState());
                toggle->setToggleState (false, juce::dontSendNotification);
                toggle->onClick();
            }
        }
        expect (controller.virtualCables().back().listen == false);
        auto* apps = appField ("Eighth");
        auto* music = appField ("Music");
        auto* mixer = dynamic_cast<juce::Button*> (rowControl ("Eighth", tr (Text::cableMixer)));
        auto* resetApp = dynamic_cast<juce::Button*> (rowControl ("Eighth", tr (Text::cableReset)));
        auto* reload = dynamic_cast<juce::Button*> (rowControl ("Eighth", tr (Text::asioReset)));
        if (! apps || ! music || ! mixer || ! resetApp || ! reload)
            return expect (false);
        expect (apps->getRight() <= mixer->getX() && mixer->getRight() <= reload->getX()
                && reload->getRight() <= resetApp->getX() && resetApp->getRight() == apps->getParentWidth() - 6,
                "Each app list is followed by the Windows mixer, refresh and reset");
        expectEquals (apps->getItemText (0), tr (Text::cableReset));
        expect (apps->getTooltip().contains (tr (Text::cableAppHint)) && ! resetApp->isEnabled());
        expectEquals (apps->getTextWhenNothingSelected(), tr (Text::cableChooseApp));
        view.setSize (MainView::preferredWidth + 180, MainView::preferredHeight);
        expectEquals (apps->getTextWhenNothingSelected(), tr (Text::cableChooseApp));
        for (const bool fromList : { false, true })
        {
            apps->setSelectedItemIndex (1, juce::sendNotificationSync);
            expectEquals (apps->getText(), juce::String ("Browser.exe"));
            expect (resetApp->isEnabled() && music->getItemText (1).contains ("Eighth"));
            expect (controller.cableBindings().size() == 1 && controller.cableBindings().front().id == controller.virtualCables().back().id);
            reload->onClick();
            expect (apps->getSelectedItemIndex() == 1 && apps->isItemEnabled (apps->getItemId (0)));
            if (! fromList)
            {
                apps->setSelectedItemIndex (2, juce::sendNotificationSync);
                expect (music->getItemText (1).contains ("Eighth") && music->getItemText (2).contains ("Eighth"));
                expect (controller.cableBindings().size() == 2);
                snapshot (view, "virtual-notice-" + code);
                resetApp->onClick();
                expect (controller.cableBindings().size() == 1);
                expect (apps->getSelectedItemIndex() == 1 && ! music->getItemText (2).contains ("Eighth"));
            }
            if (fromList)
            {
                apps->showPopup();
                auto* popup = juce::Component::getCurrentlyModalComponent();
                auto* rows = popup ? dynamic_cast<juce::ListBox*> (popup->getChildComponent (0)) : nullptr;
                if (! rows)
                    return expect (false, "Application list did not open");
                expectEquals (rows->getSelectedRow(), 1);
                rows->keyPressed (juce::KeyPress (juce::KeyPress::upKey));
                rows->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                expect (test::pumpUntil ([&] { return ! resetApp->isEnabled(); }, 1000));
            }
            else
                resetApp->onClick();
            expectEquals (apps->getSelectedItemIndex(), -1);
            expectEquals (apps->getItemText (1), juce::String ("Browser.exe"));
            expect (! resetApp->isEnabled() && ! music->getItemText (1).contains ("Eighth") && controller.cableBindings().empty());
        }
        snapshot (view, "virtual-default-" + code);
        apps->setSelectedItemIndex (1, juce::sendNotificationSync);
        view.setSize (MainView::minimumWidth, MainView::minimumHeight + 260);
        const auto chooseCable = [&] (const juce::String& label)
        {
            for (auto* child : sheet->listPanel().getChildren())
                if (auto* button = dynamic_cast<juce::Button*> (child); button && button->isVisible()
                    && button->getButtonText() == label && button->onClick)
                    return button->onClick();
            expect (false, label);
        };
        chooseCable ("Music");
        expect (! music->isItemEnabled (music->getItemId (0)));
        music->setSelectedItemIndex (0, juce::sendNotificationSync);
        expect (music->getItemText (1).contains ("Eighth") && controller.cableBindings().size() == 1, "Keep another cable's assignment");
        music->setSelectedItemIndex (1, juce::sendNotificationSync);
        expect (apps->getItemText (1).contains ("Music") && controller.cableBindings().size() == 1 && ! resetApp->isEnabled());
        chooseCable ("Eighth");
        apps->setSelectedItemIndex (1, juce::sendNotificationSync);
        expect (resetApp->isEnabled() && controller.cableBindings().size() == 1);
        press (Text::remove);
        press (Text::cableConfirm);
        expect (controller.cableBindings().empty());
        expect (controller.virtualCables().size() == 7 && controller.virtualCables().back().name == "Microphone");
        press (Text::remove);
        expect (! findButton (*sheet, tr (Text::openSoundSettings)));
        press (Text::cancel);
        expect (controller.virtualCables().size() == 7);
        press (Text::remove);
        press (Text::cableConfirm);
        expect (controller.virtualCables().size() == 6 && view.canOpenSheet());
        verifyCableDrag (controller, view, *sheet, code);
        editor = startEdit (Text::cableAdd);
        if (! editor) return;
        dialog = editor->getParentComponent();
        enterName (*editor, "Offline");
        for (auto* child : dialog->getChildren())
        {
            if (auto* box = dynamic_cast<DropDown*> (child))
            {
                if (box->getTitle() == tr (Text::cableRate)) box->setSelectedId (44100, juce::sendNotificationSync);
                if (box->getTitle() == tr (Text::cableDepth)) box->setSelectedId (24, juce::sendNotificationSync);
                if (box->getTitle() == tr (Text::cableChannels)) box->setSelectedId (1, juce::sendNotificationSync);
            }
            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child))
                toggle->setToggleState (false, juce::sendNotificationSync);
        }
        for (auto* child : dialog->getChildren())
            if (child->getTitle() == tr (Text::cableTarget)) expect (! child->isEnabled());
        snapshot (view, "virtual-create-offline-" + code);
        findButton (*dialog, tr (Text::cableCreate))->onClick();
        test::pumpMessages (40);
        const auto& offline = controller.virtualCables().back();
        expect (offline.name == "Offline" && ! offline.enabled && offline.listen == false
                && offline.range.selected() == sar::Format { 44100, 24, 1 });
        expect (controller.saveCables ({}).wasOk());
        view.showDirectPage (false);
        view.setBounds (size);
    }

    void verifySheets (AppController& controller, MainView& view)
    {
        beginTest ("Dialogs in both languages");
        const auto importFile = makeImportFile();

        for (const auto& [language, code] : { std::pair (Language::russian, "ru"), std::pair (Language::english, "en") })
        {
            controller.setLanguage (language);
            verifyCablePage (controller, view, code);
            const auto show = [&, suffix = juce::String ("-") + code] (std::unique_ptr<Sheet> sheet, const juce::String& sheetName)
            {
                view.openSheet (std::move (sheet));
                snapshot (view, sheetName + suffix);
                expectTextsFit (view, sheetName + suffix);
            };
            auto settings = std::make_unique<SettingsSheet> (controller);
            settings->placeIn ({ MainView::minimumWidth, MainView::minimumHeight });
            juce::StringArray links;
            juce::Rectangle<int> projectBounds, checkBounds, downloadBounds;
            for (auto* child : settings->getChildren())
            {
                expect (! child->getBounds().isEmpty() && settings->getLocalBounds().contains (child->getBounds()), child->getName());
                if (auto* button = dynamic_cast<PushButton*> (child))
                {
                    if (button->getButtonText() == tr (Text::uninstallApoAll))
                    {
                        expectEquals (button->getTooltip(), tr (Text::uninstallApoAllHint));
                        expect (juce::GlyphArrangement::getStringWidthInt (theme::font(), button->getButtonText()) <= button->getWidth() - 12);
                    }
                    if (button->getButtonText() == tr (Text::checkUpdates))
                    {
                        expect (button->isVisible() && button->isEnabled() && button->onClick != nullptr);
                        checkBounds = button->getBounds();
                        expect (juce::GlyphArrangement::getStringWidthInt (theme::font(), tr (Text::updateRestart)) <= button->getWidth() - 12);
                    }
                    if (button->getButtonText() == tr (Text::manualDownload))
                    {
                        expect (! button->isVisible() && button->onClick != nullptr);
                        downloadBounds = button->getBounds();
                    }
                }
                if (auto* link = dynamic_cast<juce::HyperlinkButton*> (child))
                {
                    expect (link->getButtonText().isNotEmpty());
                    links.add (link->getURL().toString (false));
                    if (link->getButtonText() == "GitHub")
                        projectBounds = link->getBounds();
                }
            }
            expect (links.contains ("https://github.com/lonegore"));
            expect (! checkBounds.isEmpty() && ! projectBounds.isEmpty() && ! downloadBounds.isEmpty());
            expect (checkBounds.getRight() == projectBounds.getRight() && checkBounds.getY() > projectBounds.getBottom());
            expect (checkBounds.getX() == downloadBounds.getX() && checkBounds.getY() > downloadBounds.getBottom());
            expect (links.contains ("https://github.com/lonegore/VSTConnector"));
            show (std::move (settings), "settings");
            show (std::make_unique<FoldersSheet> (controller), "folders");
            show (std::make_unique<DetailsSheet> (controller), "details");
            show (std::make_unique<NameSheet> (Text::newProfile, Text::create, "Name", [] (const juce::String&) {}), "name");
            show (std::make_unique<QuestionSheet> (Text::deleteProfile, tr (Text::deleteProfileQuestion, { "Voice chat" }), Text::remove, [] {}), "delete");

            show (std::make_unique<QuestionSheet> (Text::installApo, tr (Text::captureEnableQuestion, { "Microphone (USB Audio Device)" }),
                                                   Text::installApo, [] {}), "install-apo");
            show (std::make_unique<QuestionSheet> (Text::manageApo, tr (Text::replaceApoQuestion,
                                                   { "1.2.1.0", "C:\\Program Files\\EqualizerAPO\\EqualizerAPO.dll", "Line 1 (Virtual Audio Cable)" }),
                                                   Text::replaceApo, [] {}), "manage-apo");
            show (std::make_unique<QuestionSheet> (Text::uninstallApo, tr (Text::uninstallApoQuestion, { "Microphone (USB Audio Device)" }),
                                                   Text::uninstallApo, [] {}), "uninstall-device");
            show (std::make_unique<QuestionSheet> (Text::uninstallApoAll, tr (Text::uninstallApoAllQuestion, { "USB Microphone, Speakers" }),
                                                   Text::uninstallApo, [] {}), "uninstall-apo");

            auto import = std::make_unique<ImportSheet> (controller);
            import->open (importFile);
            auto* dialog = import.get();
            show (std::move (import), "import");
            dialog->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            expect (test::pumpUntil ([&] { return view.canOpenSheet(); }, 1000), "Close import before opening another dialog");
        }

        NameSheet nameSheet (Text::saveProfileAs, Text::create, "Name", [] (const juce::String&) {});
        nameSheet.setBounds (0, 0, 420, 186);
        expect (findButton (nameSheet, tr (Text::create))->getRight() < findButton (nameSheet, tr (Text::cancel))->getX(), "the action comes first");

        importFile.deleteFile();
        beginTest ("The tray menu offers the commands and all effects");
        const auto menu = menus::tray (controller, view, [] {}, [] {});
        auto entries = 0, effects = 0;

        for (juce::PopupMenu::MenuItemIterator item (menu, true); item.next();)
        {
            ++entries;

            if (std::any_of (std::begin (effectNames), std::end (effectNames), [&item] (const char* effect) { return item.getItem().text == effect; }))
                ++effects;
        }

        expectEquals (effects, 10);
        expect (entries > 100, juce::String (entries));
    }

    static juce::File makeImportFile()
    {
        const auto file = juce::File::createTempFile (".settings");
        const auto state = juce::MemoryBlock ("CcnK....FBCh....", 16).toBase64Encoding();
        juce::String plugins, values;
        int order = 0;
        for (const juce::String name : { "Dynamic EQ", "Bus Comp", "Stereo Width" })
        {
            const auto number = juce::String (++order);
            plugins += "<PLUGIN name=\"" + name + "\" format=\"VST\" manufacturer=\"Northwind\" version=\"1.0\" file=\"C:\\Plugins\\Northwind\\"
                     + name + ".dll\" uid=\"" + number + "\"/>";
            values += "<VALUE name=\"plugin-order-" + name + "1.0VST\" val=\"" + number + "\"/>"
                      "<VALUE name=\"plugin-state-" + name + "1.0VST\" val=\"" + state + "\"/>";
        }
        file.replaceWithText ("<PROPERTIES><VALUE name=\"pluginListActive\"><KNOWNPLUGINS>" + plugins
                              + "</KNOWNPLUGINS></VALUE>" + values + "</PROPERTIES>");
        return file;
    }

    void verifySizes (AppController& controller, MainView& view)
    {
        beginTest ("Small windows and high scaling keep the main actions visible");
        controller.setLanguage (Language::russian);
        view.openSheet (std::make_unique<DetailsSheet> (controller));
        view.setSize (MainView::minimumWidth, MainView::minimumHeight);
        snapshot (view, "sheet-small");
        controller.report (tr (Text::deviceGone, { "Test Microphone (Studio USB 2000)" }), AppController::NoticeAction::start);
        closeSheet (view);
        view.refresh();
        snapshot (view, "main-small");
        expectTextsFit (view, "small");

        for (const auto* text : { "Запустить", "Заглушить", "Сканировать" })
        {
            auto* button = findButton (view, juce::String::fromUTF8 (text));
            expect (button != nullptr, text);

            if (button != nullptr)
                expect (view.getLocalBounds().contains (view.getLocalArea (button, button->getLocalBounds())), text);
        }

        auto* listen = findButton (view, juce::String::fromUTF8 ("Прослушать"));
        const auto isVisible = [&view] (juce::Component* control)
        { return control != nullptr && view.panels().getLocalBounds().contains (view.panels().getLocalArea (control, control->getLocalBounds())); };
        const auto turnWheel = [&view] (float amount)
        {
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> position { 100.0f, 100.0f };
            view.panels().mouseWheelMove ({ juce::Desktop::getInstance().getMainMouseSource(), position, {}, juce::MouseInputSource::defaultPressure,
                                            0.0f, 0.0f, 0.0f, 0.0f, &view.panels(), &view.panels(), now, position, now, 1, false },
                                          { 0.0f, amount, false, false, false });
        };
        expect (! isVisible (listen));
        turnWheel (-5.0f);
        expect (test::pumpUntil ([&] { return isVisible (listen); }, 1500), "the monitoring can be reached by scrolling");
        snapshot (view, "main-small-scrolled");
        turnWheel (5.0f);

        view.setSize (1600, 900);
        snapshot (view, "main-large");
        expectEquals (listen->getParentComponent()->getY() - AudioPanel::height, 14, "free space is below the panels, not between them");
        view.setSize (MainView::preferredWidth, MainView::preferredHeight);
        const auto before = listen->getScreenPosition();
        turnWheel (-5.0f);
        expect (isVisible (listen) && listen->getScreenPosition() == before, "nothing scrolls at the normal size");

        for (const auto scale : { 1.25f, 1.5f, 2.0f })
            snapshot (view, "main-" + juce::String (juce::roundToInt (scale * 100.0f)), scale);

        controller.dismissNotice();
    }

    /** Escape closes a sheet through its own key handler. */
    static void closeSheet (MainView& view)
    {
        for (auto* child : view.getChildren())
            if (auto* sheet = dynamic_cast<Sheet*> (child))
            {
                sheet->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                break;
            }

        test::pumpMessages (50);
    }

    static juce::TextButton* findButton (juce::Component& parent, const juce::String& text)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* button = dynamic_cast<juce::TextButton*> (child); button != nullptr && button->getButtonText() == text && button->isVisible())
                return button;

            if (auto* found = findButton (*child, text))
                return found;
        }

        return nullptr;
    }

    void verifyHeader (MainWindow& window)
    {
        beginTest ("The header tells Windows where to drag and which button is which");
        window.setSize (MainView::preferredWidth, MainView::preferredHeight);
        using Kind = juce::Component::WindowControlKind;
        const auto at = [&window] (float x, float y) { return window.findControlAtPoint ({ x, y }); };
        expect (at (300.0f, 36.0f) == Kind::caption);
        expect (at (1155.0f, 38.0f) == Kind::close);
        expect (at (1114.0f, 38.0f) == Kind::maximise);
        expect (at (1073.0f, 38.0f) == Kind::minimise);
        expect (at (720.0f, 38.0f) == Kind::client, "the profile list");
        expect (at (300.0f, 300.0f) == Kind::client);
    }

    void verifyStatusBar (MainView& view, bool virtualCable = false, bool asio = false, bool voice = false)
    {
        beginTest ("Only interactive status bars show a pointer and open details");
        const auto hasDetails = [&view]
        {
            return std::any_of (view.getChildren().begin(), view.getChildren().end(),
                                [] (juce::Component* child) { return dynamic_cast<DetailsSheet*> (child) || dynamic_cast<AsioDetails*> (child); });
        };
        closeSheet (view);
        expect (! hasDetails());

        const juce::Point<int> numbers { view.getWidth() - 120, MainView::preferredHeight - 26 };
        auto* target = view.getComponentAt (numbers);
        expect (dynamic_cast<StatusBar*> (target) != nullptr, "nothing covers the status bar");

        if (target == nullptr)
            return;
        expect (target->getMouseCursor() == (voice ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor));
        expect (dynamic_cast<StatusBar*> (target) && static_cast<StatusBar*> (target)->getTooltip().isEmpty());

        const auto position = target->getLocalPoint (&view, numbers).toFloat();
        const auto now = juce::Time::getCurrentTime();
        target->mouseUp ({ juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier,
                           juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, target, target, now, position, now, 1, false });
        expect (hasDetails() == ! voice);
        if (asio)
            expect (std::ranges::any_of (view.getChildren(), [] (auto* child) { return dynamic_cast<AsioDetails*> (child) != nullptr; }));
        if (virtualCable)
            for (auto* child : view.getChildren())
                if (auto* sheet = dynamic_cast<DetailsSheet*> (child))
                    expect (sheet->getTitle() == tr (Text::cableTiming) && findButton (*sheet, tr (Text::resetCounters)));
        closeSheet (view);
    }

    void verifyKeyboard (AppController& controller, MainView& view)
    {
        beginTest ("The chain can be edited with the keyboard");
        juce::ListBox* list = nullptr;
        findChainList (view.panels(), list);
        expect (list != nullptr);

        if (list == nullptr)
            return;

        const auto id = controller.chain()[0].record.id;
        list->selectRow (0);
        list->keyPressed (juce::KeyPress (juce::KeyPress::downKey, juce::ModifierKeys::altModifier, 0));
        expectEquals (controller.chain().indexOf (id), 1);
        expectEquals (list->getSelectedRow(), 1);
        list->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
        expect (controller.chain()[1].record.bypassed);
        list->keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
        expectEquals (controller.chain().size(), 9);
    }

    static void sendMouse (juce::Component& target, void (juce::Component::*handler) (const juce::MouseEvent&), int y, int startY)
    {
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> start { 10.0f, static_cast<float> (startY) };
        (target.*handler) ({ juce::Desktop::getInstance().getMainMouseSource(), { 10.0f, static_cast<float> (y) },
                             juce::ModifierKeys::leftButtonModifier, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &target,
                             &target, now, start, now, 1, y != startY });
    }

    void verifyMovingRows (AppController& controller, MainView& view)
    {
        beginTest ("A row is moved with the mouse; the chain changes when it is dropped");
        juce::ListBox* list = nullptr;
        findChainList (view.panels(), list);
        expect (list != nullptr);

        if (list == nullptr)
            return;

        view.refresh();
        const auto& chain = controller.chain();
        const auto id = chain[1].record.id;
        const auto next = chain[2].record.id;
        const auto topOf = [list] (int row) { return list->getComponentForRowNumber (row)->getParentComponent()->getY(); };
        const auto drag = [&] (int row, int distance)
        {
            auto* component = list->getComponentForRowNumber (row);
            sendMouse (*component, &juce::Component::mouseDown, 20, 20);
            sendMouse (*component, &juce::Component::mouseDrag, 20 + distance, 20);
            return component;
        };

        auto* row = drag (1, 3 * ChainPanel::rowHeight - 10);
        verifyLiftedRow (*row);
        expectEquals (chain.indexOf (id), 1, "nothing changes while dragging");
        expectEquals (topOf (2), ChainPanel::rowHeight, "the next row has moved up");
        expectEquals (topOf (4), 3 * ChainPanel::rowHeight);
        expectEquals (topOf (5), 5 * ChainPanel::rowHeight, "the rows below stay");
        snapshot (view, "chain-dragging");
        sendMouse (*row, &juce::Component::mouseUp, 20 + 3 * ChainPanel::rowHeight - 10, 20);
        expectEquals (chain.indexOf (id), 4);
        expectEquals (chain.indexOf (next), 1);
        expectEquals (list->getSelectedRow(), 4);

        for (int index = 0; index < chain.size(); ++index)
            expectEquals (topOf (index), index * ChainPanel::rowHeight);

        beginTest ("Dragging beyond the ends, cancelling and tiny movements");
        row = drag (4, -2000);
        sendMouse (*row, &juce::Component::mouseUp, -1980, 20);
        expectEquals (chain.indexOf (id), 0);
        row = drag (0, 200);
        list->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        sendMouse (*row, &juce::Component::mouseDrag, 260, 20);
        sendMouse (*row, &juce::Component::mouseUp, 260, 20);
        expectEquals (chain.indexOf (id), 0);
        expectEquals (topOf (1), ChainPanel::rowHeight);
        row = drag (0, 3);
        sendMouse (*row, &juce::Component::mouseUp, 23, 20);
        expectEquals (chain.indexOf (id), 0);

        beginTest ("A click beside a row clears the selection, a click on a button does not");
        const auto click = [&view] (juce::Component& target, juce::Point<int> position)
        {
            const auto now = juce::Time::getCurrentTime();
            view.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), position.toFloat(), juce::ModifierKeys::leftButtonModifier,
                                              juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &target, &target, now,
                                              position.toFloat(), now, 1, false)
                                .getEventRelativeTo (&view));
        };
        list->selectRow (2);
        click (*list->getComponentForRowNumber (2), { 100, 20 });
        expectEquals (list->getSelectedRow(), 2, "its own row");
        click (*findButton (view, controller.appSettings().muted ? tr (Text::unmute) : tr (Text::mute)), { 5, 5 });
        expectEquals (list->getSelectedRow(), 2, "a button");
        const auto bounds = view.getBounds();
        const auto belowRows = chain.size() * list->getRowHeight() + 5;
        if (belowRows >= list->getHeight())
            view.setSize (view.getWidth(), view.getHeight() + belowRows - list->getHeight() + 5);
        expect (belowRows < list->getHeight());
        click (*list, { 100, belowRows });
        expectEquals (list->getSelectedRow(), -1, "below the last row");
        view.setBounds (bounds);
        list->selectRow (2);
        click (view.catalog(), { 5, 200 });
        expectEquals (list->getSelectedRow(), -1, "another panel");

        beginTest ("A name that is fully visible has no tooltip");
        view.refresh();

        for (int index = 0; index < chain.size(); ++index)
        {
            const auto tip = dynamic_cast<juce::TooltipClient&> (*list->getComponentForRowNumber (index)).getTooltip();
            const auto& effect = chain[index];
            expect (! tip.contains (effect.record.plugin.name) || effect.record.plugin.name.length() > 30, tip);
        }

        beginTest ("A catalogue entry can be dropped between two effects");
        auto* target = dynamic_cast<juce::DragAndDropTarget*> (list->getParentComponent());
        expect (target != nullptr, "JUCE looks for the target in the same way");

        if (target == nullptr)
            return;

        const auto size = chain.size();
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
        const juce::DragAndDropTarget::SourceDetails details (ChainPanel::describePlugin (*found[0]), &view,
                                                              { 100, list->getY() + 2 * ChainPanel::rowHeight + 5 });
        expect (target->isInterestedInDragSource (details));
        target->itemDropped (details);
        expectEquals (chain.size(), size + 1);
        expect (chain[2].isLoaded() && chain[2].record.plugin.name == found[0]->name);
    }

    void verifyMovingPanels (AppController& controller, MainView& view)
    {
        beginTest ("Panels are moved by their titles and stay where they were dropped");
        view.setSize (MainView::preferredWidth, MainView::preferredHeight);
        auto& panels = view.panels();
        const juce::String standard ("audio,monitoring|chain|plugins");
        expectEquals (panels.arrangement(), standard);
        const auto panelWith = [&view, this] (const char* title) -> GroupPanel&
        {
            for (auto* child : view.panels().getChildren())
                if (auto* panel = dynamic_cast<GroupPanel*> (child); panel != nullptr && panel->getTitle() == juce::String::fromUTF8 (title))
                    return *panel;

            expect (false, title);
            return view.catalog();
        };
        auto& audio = panelWith ("Аудиоустройства");
        auto& monitoring = panelWith ("Мониторинг");
        auto& chain = panelWith ("Цепочка эффектов");
        GroupPanel& plugins = view.catalog();

        // Positions are relative to the area of all panels.
        const auto send = [] (GroupPanel& panel, void (juce::Component::*handler) (const juce::MouseEvent&), juce::Point<int> position, juce::Point<int> start)
        {
            const auto now = juce::Time::getCurrentTime();
            const auto local = [&] (juce::Point<int> point) { return (point - panel.getPosition()).toFloat(); };
            (panel.getParentComponent()->*handler) ({ juce::Desktop::getInstance().getMainMouseSource(), local (position),
                juce::ModifierKeys::leftButtonModifier, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &panel, &panel, now,
                local (start), now, 1, position != start });
        };
        const auto pull = [&send] (GroupPanel& panel, juce::Point<int> distance)
        {
            const auto start = panel.getPosition() + juce::Point<int> (30, 8);
            send (panel, &juce::Component::mouseDown, start, start);

            for (int step = 1; step <= 20; ++step)
                send (panel, &juce::Component::mouseDrag, start + distance * step / 20, start);

            return start + distance;
        };
        const auto drop = [&] (GroupPanel& panel, juce::Point<int> distance)
        {
            const auto end = pull (panel, distance);
            send (panel, &juce::Component::mouseUp, end, end);
            return panels.arrangement();
        };
        const auto expectTidy = [&, this]
        {
            for (auto* first : { &audio, &monitoring, &chain, &plugins })
            {
                expect (first->getX() >= 0 && first->getRight() <= panels.getWidth(), panels.arrangement());

                for (auto* second : { &audio, &monitoring, &chain, &plugins })
                    expect (first == second || ! first->getBounds().intersects (second->getBounds()), panels.arrangement());
            }
        };

        expectEquals (drop (plugins, { 3, 0 }), standard, "a tiny movement");
        expectEquals (drop (plugins, { -60, 20 }), standard, "too little to change anything");
        expectTidy();

        pull (plugins, { -500, 0 });
        snapshot (view, "panel-dragging");
        expectEquals (panels.arrangement(), juce::String ("audio,monitoring|plugins|chain"), "the others make room at once");
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        expectEquals (panels.arrangement(), standard, "Escape puts it back");
        expect (controller.appSettings().panelArrangement.isEmpty(), "nothing has been stored yet");
        expectTidy();

        expectEquals (drop (monitoring, { 0, -390 }), juce::String ("monitoring,audio|chain|plugins"));
        expectTidy();
        expectEquals (drop (audio, { 0, -170 }), standard);
        expectEquals (drop (plugins, { -840, 0 }), juce::String ("plugins|audio,monitoring|chain"));
        expectTidy();
        expectEquals (drop (chain, { -320, 0 }), juce::String ("plugins|chain|audio,monitoring"));
        expectTidy();
        snapshot (view, "panels-mirrored");
        expectEquals (drop (monitoring, { -840, 0 }), juce::String ("plugins,monitoring|chain|audio"));
        expectTidy();
        snapshot (view, "panels-monitoring-moved");
        expectEquals (controller.appSettings().panelArrangement, panels.arrangement());

        juce::String warning;
        expectEquals (Settings::load (controller.paths().settings(), warning).panelArrangement, panels.arrangement(), "it survives a restart");
        view.setSize (MainView::minimumWidth, MainView::minimumHeight);
        expectTidy();
        snapshot (view, "panels-small");
        view.setSize (MainView::preferredWidth, MainView::preferredHeight);

        for (const auto* damaged : { "", "audio", "audio,audio|chain|plugins", "audio|monitoring|chain|plugins", "audio,monitoring||chain,plugins", "a,b|c|d" })
        {
            panels.setArrangement (damaged);
            expectEquals (panels.arrangement(), standard, damaged);
        }

        panels.setArrangement ("chain|plugins|audio,monitoring");
        panels.restoreStandard();
        expectEquals (controller.appSettings().panelArrangement, standard);

        beginTest ("Virtual cable panels drag independently and remember their layout");
        view.openVirtualDevices();
        auto& devices = view.virtualCablePage();
        auto& routing = devices.enginePanel();
        auto& layout = dynamic_cast<Workspace&> (*routing.getParentComponent());
        expectEquals (layout.arrangement(), juce::String ("cables|settings,engine"));
        pull (routing, { 0, -230 });
        expectEquals (layout.arrangement(), juce::String ("cables|engine,settings"));
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        expectEquals (layout.arrangement(), juce::String ("cables|settings,engine"));
        const auto finish = pull (routing, { 0, -230 });
        send (routing, &juce::Component::mouseUp, finish, finish);
        expectEquals (Settings::load (controller.paths().settings(), warning).virtualCableArrangement, juce::String ("cables|engine,settings"));
        expectEquals (panels.arrangement(), standard);
        layout.restoreStandard();

        beginTest ("Cable-free panels share the movement controls and save their own layout");
        view.showDirectPage (true);
        auto& page = *findButton (view, tr (Text::addOutput))->findParentComponentOfClass<DirectPage>();
        auto& catalog = page.catalog();
        auto& direct = dynamic_cast<Workspace&> (*catalog.getParentComponent());
        expectEquals (direct.arrangement(), juce::String ("devices,monitoring|plugins"));
        pull (catalog, { -860, 0 });
        expectEquals (direct.arrangement(), juce::String ("plugins|devices,monitoring"));
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        expectEquals (direct.arrangement(), juce::String ("devices,monitoring|plugins"));
        const auto end = pull (catalog, { -860, 0 });
        send (catalog, &juce::Component::mouseUp, end, end);
        const auto saved = Settings::load (controller.paths().settings(), warning);
        expectEquals (saved.directPanelArrangement, juce::String ("plugins|devices,monitoring"));
        expectEquals (saved.panelArrangement, standard);
        view.showDirectPage (false);
        view.showDirectPage (true);
        expect (catalog.getX() == 0 && panels.arrangement() == standard);
        direct.restoreStandard();
        expectEquals (controller.appSettings().directPanelArrangement, juce::String ("devices,monitoring|plugins"));
        view.showDirectPage (false);
    }

    void verifyDetails (AppController& controller)
    {
        beginTest ("Every line of the audio details is explained in one fixed place");

        for (const auto page : { AppController::Page::cable, AppController::Page::direct, AppController::Page::virtualCable })
        for (const auto language : { Language::english, Language::russian })
        {
            controller.setLanguage (language);
            const bool direct = page == AppController::Page::direct, virtualCable = page == AppController::Page::virtualCable;
            DetailsSheet sheet (controller, page);
            sheet.placeIn ({ MainView::minimumWidth, MainView::minimumHeight });
            auto* reset = findButton (sheet, tr (Text::resetCounters));
            auto* close = findButton (sheet, tr (Text::close));
            auto* check = findButton (sheet, tr (Text::checkAudio));
            expect (direct ? check && reset && close && check->getX() > reset->getRight() && check->getRight() < close->getX()
                             && check->getTooltip() == tr (Text::checkAudioHint) : ! check);
            expect (reset && close && reset->getRight() < close->getX() && reset->getY() == close->getY());
            if (reset)
                reset->onClick();
            juce::Label* hint = nullptr;

            for (auto* child : sheet.getChildren())
                if (auto* label = dynamic_cast<juce::Label*> (child))
                    hint = label;

            const auto place = hint->getBounds();
            juce::StringArray hints;
            const auto now = juce::Time::getCurrentTime();
            const auto checkHint = [&] (const juce::String& message)
            {
                juce::AttributedString text;
                text.append (message, hint->getFont());
                juce::TextLayout layout;
                layout.createLayout (text, static_cast<float> (hint->getWidth()));
                expect (layout.getHeight() <= static_cast<float> (hint->getHeight()), message);
            };

            for (int y = 0; y < sheet.getHeight(); ++y)
            {
                const juce::Point<float> position { 200.0f, static_cast<float> (y) };
                sheet.mouseMove ({ juce::Desktop::getInstance().getMainMouseSource(), position, {}, juce::MouseInputSource::defaultPressure,
                                   0.0f, 0.0f, 0.0f, 0.0f, &sheet, &sheet, now, position, now, 1, false });

                if (! hints.contains (hint->getText()))
                {
                    hints.add (hint->getText());
                    checkHint (hint->getText());
                }

                if (y == (virtualCable ? 95 : 180))
                    snapshot (sheet, juce::String (virtualCable ? "virtual-details-" : direct ? "apo-details-" : "details-")
                                     + (language == Language::russian ? "ru" : "en"));
            }

            expectEquals (hints.size(), 12, "Each row and the invitation have distinct text");
            if (virtualCable)
            {
                expect (hints.contains (tr (Text::serviceNoData)));
                checkHint (tr (Text::serviceHint, { "152204", "0" }));
            }
            expect (hint->getBounds() == place);

            for (auto* child : sheet.getChildren())
                expect (child == hint || ! child->getBounds().intersects (place));
        }

        beginTest ("A tooltip stands at its element and stays inside the window");
        const juce::Rectangle<int> window { 960, 524 };
        expect (theme::tooltipBounds ({ 100, 100, 80, 31 }, 200, 50, window) == juce::Rectangle<int> (100, 135, 200, 50));
        expect (theme::tooltipBounds ({ 900, 480, 40, 31 }, 200, 50, window) == juce::Rectangle<int> (760, 426, 200, 50), "above at the lower edge");
    }

    void verifyDropDown()
    {
        beginTest ("A list opens beside its field, shows the choice and scrolls");
        juce::Component layer;
        DropDown field;
        auto changes = 0;
        layer.setSize (300, 700);
        layer.addAndMakeVisible (field);
        field.setBounds (16, 300, 260, theme::controlHeight);
        field.onChange = [&changes] { ++changes; };

        for (int index = 1; index <= 32; ++index)
            field.addItem (juce::String (index * 32) + " samples", index);

        field.setItemEnabled (3, false);
        field.setSelectedId (20, juce::dontSendNotification);
        field.showPopup();
        expectEquals (layer.getNumChildComponents(), 2);

        auto* popup = layer.getChildComponent (1);
        auto* rows = dynamic_cast<juce::ListBox*> (popup->getChildComponent (0));
        expect (rows != nullptr);

        if (rows == nullptr)
            return;

        expect (popup->getY() >= field.getBottom() && popup->getY() < field.getBottom() + 5, "directly below");
        expectGreaterThan (popup->getHeight(), 300);
        expect (layer.getLocalBounds().contains (popup->getBounds()));
        expectEquals (rows->getSelectedRow(), 19);
        expect (rows->getLocalBounds().contains (rows->getRowPosition (19, true)), "the choice is visible");
        layer.setOpaque (false);
        snapshot (layer, "list-below");

        rows->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        rows->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        test::pumpMessages (50);
        expectEquals (field.getSelectedId(), 21);
        expectEquals (changes, 1);
        expectEquals (layer.getNumChildComponents(), 1, "the list is gone");

        beginTest ("A list at the lower edge opens upwards; it closes without a choice");
        field.setTopLeftPosition (16, 640);
        field.showPopup();
        popup = layer.getChildComponent (1);
        expect (popup->getBottom() <= field.getY(), "above");
        snapshot (layer, "list-above");
        rows = dynamic_cast<juce::ListBox*> (popup->getChildComponent (0));
        rows->selectRow (2);
        rows->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        test::pumpMessages (50);
        expectEquals (layer.getNumChildComponents(), 2, "a disabled entry cannot be chosen");
        popup->inputAttemptWhenModal();
        test::pumpMessages (50);
        expectEquals (layer.getNumChildComponents(), 1);
        expect (! field.hasKeyboardFocus (true) && field.createComponentSnapshot (field.getLocalBounds()).getPixelAt (0, 0) == theme::border,
                "Clicking outside dismisses the list without a focus outline");
        expectEquals (field.getSelectedId(), 21);
        expectEquals (changes, 1);

        beginTest ("A field that disappears takes its open list with it");
        {
            DropDown temporary;
            layer.addAndMakeVisible (temporary);
            temporary.setBounds (16, 10, 260, theme::controlHeight);
            temporary.addItem ("One", 1);
            temporary.showPopup();
            expectEquals (layer.getNumChildComponents(), 3);
        }
        test::pumpMessages (50);
        expectEquals (layer.getNumChildComponents(), 1);
    }

    void verifyMeter()
    {
        beginTest ("The level glides, can be read and does not flicker in a quiet room");
        constexpr auto step = 0.04;
        LevelMeter meter;
        meter.setSize (260, 18);
        const auto run = [&meter] (float gain, double seconds)
        {
            auto largestRise = 0.0f;

            for (auto time = 0.0; time < seconds; time += step)
            {
                const auto before = meter.levelDb();
                meter.setPeak (gain, step);
                largestRise = juce::jmax (largestRise, meter.levelDb() - before);
            }

            return largestRise;
        };
        const auto gain = [] (float db) { return juce::Decibels::decibelsToGain (db); };
        const auto silent = meter.valueText();
        expect (silent.contains (juce::String::charToString (0x221e)));

        expectLessThan (run (gain (-20.0f), 0.08), 35.0f, "no jump from silence");
        run (gain (-20.0f), 0.4);
        expectWithinAbsoluteError (meter.levelDb(), -20.0f, 0.5f);
        run (0.0f, 0.3);
        expectWithinAbsoluteError (meter.heldPeakDb(), -20.0f, 0.5f, "only the marker holds the peak");
        expect (meter.levelDb() < -30.0f && meter.valueText() == silent && silent.endsWith (" dBFS"));
        run (0.0f, 1.0);
        expect (meter.levelDb() < -60.0f && meter.heldPeakDb() < -30.0f, "then both fall steadily");
        run (0.0f, 5.0);
        expect (meter.valueText() == silent);

        meter.setPeak (gain (-4.0f), step);
        run (gain (-52.0f), 0.24);
        expect (meter.valueText().contains ("52.0 dBFS") && meter.heldPeakDb() > -5.0f);
        juce::Random random (7);
        run (gain (-62.0f), 1.0);

        for (int index = 0; index < 200; ++index)
        {
            meter.setPeak (gain (-62.0f + 4.0f * random.nextFloat()), step);
            expect (meter.valueText() != silent, "background noise is not silence");
        }

        meter.setPeak (1.0f, step);
        expect (meter.getTooltip().isEmpty(), "An exact full-scale peak is valid");
        meter.setPeak (1.01f, step);
        expect (meter.getTooltip() == tr (Text::clipping), "clipping is reported at once");
        meter.setPeak (0, 1.75);
        meter.setPeak (1.01f, step);
        meter.setPeak (gain (-53.0f), 1.75);
        expect (meter.getTooltip() == tr (Text::clipping), "A new overload extends the warning");
        meter.setPeak (0, 0.25);
        expect (meter.getTooltip().isEmpty(), "The warning clears two seconds after the last overshoot");
        meter.setPeak (0.99f, step, true);
        expect (meter.getTooltip() == tr (Text::clipping));
        sendMouse (meter, &juce::Component::mouseDown, 5, 5);
        expect (meter.getTooltip().isEmpty(), "Clicking clears the warning immediately");

        LevelMeter compact (LevelMeter::Layout::deviceHeader);
        for (int i = 0; i < 49; ++i)
            compact.setPeak (gain (-20.0f), 0.02);
        expect (compact.valueText().endsWith ("20.0 dB"));
        for (int i = 0; i < 7; ++i)
            compact.setPeak (gain (-60.0f), 0.02);
        expectWithinAbsoluteError (compact.levelDb(), -24.76f, 0.05f);
        expect (compact.valueText().endsWith ("24.8 dB"), "The number follows the falling bar instead of jumping to the next peak");
        compact.setPeak (1.0f, 0.02);
        expect (compact.levelDb() < -15.0f && compact.heldPeakDb() == 0.0f && compact.getTooltip() != tr (Text::clipping));
        compact.setPeak (1.01f, 0.02);
        expect (compact.getTooltip() == tr (Text::clipping));
        compact.setPeak (0, 2.0);
        expect (compact.getTooltip() == tr (Text::devicePeak));
        compact.setSize (210, 20);
        compact.setInterceptsMouseClicks (false, false);
        expect (! compact.hitTest (10, 5), "An ordinary click selects the cable");
        compact.setPeak (1.0f, step, true);
        expect (compact.hitTest (10, 5) && ! compact.hitTest (110, 5));
        sendMouse (compact, &juce::Component::mouseDown, 5, 5);
        expect (! compact.hitTest (10, 5));
        compact.setInterceptsMouseClicks (true, false);
        const auto left = LevelMeter::deviceLabelWidth;
        for (const int width : { 112, 193, 258, 351 })
        {
            compact.setSize (left + width, 20);
            expect (compact.hitTest (left - 1, 8) && ! compact.hitTest (left, 8), "Keep the device selector clickable");
            const auto image = compact.createComponentSnapshot (compact.getLocalBounds());
            const auto lit = [&] (int x, int y) { return image.getPixelAt (left + x, y).getAlpha() != 0; };
            expect (! lit (0, 15) && ! lit (0, 16) && lit (0, 17) && lit (width - 1, 19),
                    "Two clear pixels above a full-width three-pixel meter");
        }
    }

    static void findChainList (juce::Component& parent, juce::ListBox*& result)
    {
        for (auto* child : parent.getChildren())
            if (auto* box = dynamic_cast<DropDown*> (child); box && box->getTitle() == tr (Text::appSource))
                return;
        for (auto* child : parent.getChildren())
        {
            if (auto* list = dynamic_cast<juce::ListBox*> (child); list != nullptr && dynamic_cast<ChainPanel*> (&parent) != nullptr)
                result = list;

            findChainList (*child, result);
        }
    }
};

UiTests uiTests;

} // namespace
