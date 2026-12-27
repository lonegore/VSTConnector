#include "TestSupport.h"
#include "FakeAsio.h"
#include "Studio.h"
#include "app/AppController.h"
#include "app/Strings.h"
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
        verifyDropDown();
        verifyMeter();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

private:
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
            view.showDirectPage (false);
            verifyKeyboard (controller, view);
            verifyMovingRows (controller, view);
            verifyMovingPanels (controller, view);
            verifyDetails (controller);
        }
        verifyDraftRestore (controller);
    }

    static constexpr const char* effectNames[] = { "Air", "Echo Remover", "Clarity", "Voice Comp", "Noise Gate", "Tone EQ",
                                                   "De-Esser", "Studio Limiter", "Tape Colour", "Test Gain" };

    void prepareData (const juce::File& root, const test::Studio& studio)
    {
        beginTest ("The window works with a full chain and catalogue");
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
        host.describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH).getFullPathName(), found);
        expectEquals (found.size(), 2);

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

        const auto data = root.getChildFile ("data");
        expect (ProfileStore (data.getChildFile ("profiles")).save (profile).wasOk());
        Profile music;
        music.name = "Music";
        music.effects = { profile.effects[0], profile.effects[8], profile.effects[9] };
        expect (ProfileStore (data.getChildFile ("profiles")).save (music).wasOk());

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

    void snapshot (juce::Component& component, const juce::String& title, float scale = 1.0f)
    {
        test::pumpMessages (30);
        const auto image = component.createComponentSnapshot (component.getLocalBounds(), true, scale);
        expect (image.isValid() && ! isBlank (image), title);
        const auto folder = juce::SystemStats::getEnvironmentVariable ("VSTC_SNAPSHOTS", {});

        if (juce::File::isAbsolutePath (folder))
        {
            const auto file = juce::File (folder).getChildFile (title + ".png");
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (image, stream);
        }
    }

    static bool isBlank (const juce::Image& image)
    {
        const auto first = image.getPixelAt (0, 0);

        for (int y = 0; y < image.getHeight(); y += 7)
            for (int x = 0; x < image.getWidth(); x += 7)
                if (image.getPixelAt (x, y) != first)
                    return false;

        return true;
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
                        expect (slider->getX() == source->getX() && slider->getRight() == source->getRight()
                                && slider->getBottom() < enable->getY(), "Full-width voice slider above the buttons");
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
            controller.setVoice (id, { 80, 2, 0, true });
            expect (studio.speak (200));
            const auto state = panel->selected()->voiceStatus();
            expect (state.speech && state.delayMs > 350 && state.delayMs < 430, "The selected APO is slowing a live phrase");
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
            slider->setValue (-6, juce::sendNotificationSync);
            expectEquals (guitar.sendLevelDb(), -6);
            expect (! controller.notice (AppController::Page::asio));
            view.refresh();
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
                snapshot (view, "direct-" + code);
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
        const auto event = [&] (float x)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent { juce::Desktop::getInstance().getMainMouseSource(), { x, 12.0f },
                                      juce::ModifierKeys::leftButtonModifier, juce::MouseInputSource::defaultPressure,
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

        beginTest ("Opening one input above five outputs leaves the headers aligned throughout the animation");
        DirectRoutes routes (controller, {}, {});
        routes.open (false);
        routes.all().front()->setExpanded (false);
        for (int i = 0; i < 5; ++i)
            routes.add (EndpointDirection::render).setExpanded (false);
        DirectPage page (controller, routes);
        window.setSize (1080, 570);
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
            target->mouseWheelMove (event, delta);
            // JUCE also notifies the group's recursive listener with the original event.
            if (target != &group && group.isParentOf (target))
                group.mouseWheelMove (event, delta);
        };
        const auto scroll = [&] (juce::Component& area, juce::Viewport& view, const juce::String& label, int steps = 1)
        {
            const auto bottom = view.getViewedComponent()->getHeight() - view.getViewHeight();
            const auto distance = juce::roundToInt (2.8 * view.getVerticalScrollBar().getSingleStepSize());
            const auto end = juce::jmin (bottom, distance * steps);
            expect (end > 0 && view.getViewPositionY() == 0, label + ": scrollable");
            for (int step = 0; step < steps; ++step)
                wheel (area);
            if (theme::animationsAreEnabled())
                expect (test::pumpUntil ([&] { return view.getViewPositionY() > 0 && view.getViewPositionY() < end; }, 1200),
                        label + ": intermediate frame");
            expect (test::pumpUntil ([&] { return view.getViewPositionY() == end; }, 1500), label + ": final position");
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
                const auto before = plugins->getListBoxModel()->getNumRows();
                if (auto* vendor = plugins->getComponentAt (60, 16))
                {
                    sendMouse (*vendor, &juce::Component::mouseDown, 16, 16);
                    sendMouse (*vendor, &juce::Component::mouseUp, 16, 16);
                }
                expect (plugins->getListBoxModel()->getNumRows() > before, "the vendor still opens on click");
                expectEquals (plugins->getSelectedRow(), 0);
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
                    if (! box->findParentComponentOfClass<VoicePanel>())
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
        const auto pullUp = [&]
        {
            sendMouse (second, &juce::Component::mouseDown, 20, 20);
            sendMouse (second, &juce::Component::mouseDrag, 20 - second.getY(), 20);
            expect (first.getY() > second.getY() && routes.all().front().get() == input);
        };
        pullUp();
        verifyLiftedRow (second);
        snapshot (view, "device-dragging");
        expect (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        expect (second.getAlpha() == 1.0f);
        sendMouse (second, &juce::Component::mouseUp, 20, 20);
        expect (first.getY() == 0 && routes.all().front().get() == input);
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
            page.refresh (true);
            expect (! findButton (page, tr (Text::addInput))->isEnabled() && ! page.catalog().isEnabled());
        }
        expectEquals (file.loadFileAsString(), newer);
    }

    void verifySheets (AppController& controller, MainView& view)
    {
        beginTest ("Dialogs in both languages");
        const auto importFile = makeImportFile();

        for (const auto& [language, code] : { std::pair (Language::russian, "ru"), std::pair (Language::english, "en") })
        {
            controller.setLanguage (language);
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
            show (std::move (import), "import");
        }

        NameSheet nameSheet (Text::saveProfileAs, Text::create, "Name", [] (const juce::String&) {});
        nameSheet.setBounds (0, 0, 420, 186);
        expect (findButton (nameSheet, tr (Text::create))->getRight() < findButton (nameSheet, tr (Text::cancel))->getX(), "the action comes first");

        importFile.deleteFile();
        view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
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
        expect (isVisible (listen), "the monitoring can be reached by scrolling");
        snapshot (view, "main-small-scrolled");
        turnWheel (5.0f);

        view.setSize (1600, 900);
        snapshot (view, "main-large");
        auto* start = findButton (view, juce::String::fromUTF8 ("Запустить"));
        expectEquals (listen->getParentComponent()->getY() - start->getParentComponent()->getBottom(), 14, "free space is below the panels, not between them");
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

    void verifyStatusBar (MainView& view)
    {
        beginTest ("A click on the numbers in the status bar opens the audio details");
        const auto hasDetails = [&view]
        {
            return std::any_of (view.getChildren().begin(), view.getChildren().end(),
                                [] (juce::Component* child) { return dynamic_cast<DetailsSheet*> (child) != nullptr; });
        };
        closeSheet (view);
        expect (! hasDetails());

        const juce::Point<int> numbers { 200, MainView::preferredHeight - 26 };
        auto* target = view.getComponentAt (numbers);
        expect (dynamic_cast<StatusBar*> (target) != nullptr, "nothing covers the status bar");

        if (target == nullptr)
            return;

        const auto position = target->getLocalPoint (&view, numbers).toFloat();
        const auto now = juce::Time::getCurrentTime();
        target->mouseUp ({ juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys::leftButtonModifier,
                           juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, target, target, now, position, now, 1, false });
        expect (hasDetails());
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
        click (*list, { 100, list->getHeight() - 5 });
        expectEquals (list->getSelectedRow(), -1, "below the last row");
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

        for (const auto direct : { false, true })
        for (const auto language : { Language::english, Language::russian })
        {
            controller.setLanguage (language);
            DetailsSheet sheet (controller, direct);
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

            for (int y = 0; y < sheet.getHeight(); ++y)
            {
                const juce::Point<float> position { 200.0f, static_cast<float> (y) };
                sheet.mouseMove ({ juce::Desktop::getInstance().getMainMouseSource(), position, {}, juce::MouseInputSource::defaultPressure,
                                   0.0f, 0.0f, 0.0f, 0.0f, &sheet, &sheet, now, position, now, 1, false });

                if (! hints.contains (hint->getText()))
                {
                    hints.add (hint->getText());
                    juce::AttributedString text;
                    text.append (hint->getText(), hint->getFont());
                    juce::TextLayout layout;
                    layout.createLayout (text, static_cast<float> (hint->getWidth()));
                    expect (layout.getHeight() <= static_cast<float> (hint->getHeight()), hint->getText());
                }

                if (y == 180)
                    snapshot (sheet, juce::String (direct ? "apo-details-" : "details-") + (language == Language::russian ? "ru" : "en"));
            }

            expectEquals (hints.size(), 12, "eleven lines and the invitation");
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
        expect (meter.getTooltip().isNotEmpty(), "clipping is reported at once");

        LevelMeter compact (LevelMeter::Layout::deviceHeader);
        for (int i = 0; i < 49; ++i)
            compact.setPeak (gain (-20.0f), 0.02);
        expect (compact.valueText().endsWith ("20.0 dB"));
        for (int i = 0; i < 7; ++i)
            compact.setPeak (gain (-60.0f), 0.02);
        expectWithinAbsoluteError (compact.levelDb(), -24.76f, 0.05f);
        expect (compact.valueText().endsWith ("24.8 dB"), "The number follows the falling bar instead of jumping to the next peak");
        compact.setPeak (1.0f, 0.02);
        expect (compact.levelDb() < -15.0f && compact.heldPeakDb() == 0.0f && compact.getTooltip() == tr (Text::clipping),
                "The bar rises gradually while clipping and the peak marker respond immediately");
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
        {
            if (auto* list = dynamic_cast<juce::ListBox*> (child); list != nullptr && dynamic_cast<ChainPanel*> (&parent) != nullptr)
                result = list;

            findChainList (*child, result);
        }
    }
};

UiTests uiTests;

} // namespace
