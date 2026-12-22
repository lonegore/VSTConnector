#include "TestSupport.h"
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
        prepareData (folder.path);
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);

        const AppController::Options options { { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH) };
        AppController controller (options);
        controller.launch();
        test::pumpUntil ([&] { return controller.loadingEffect().isEmpty(); }, 10000);
        {
            MainWindow window (controller);
            auto& view = window.view();
            view.catalog().setExpanded ("Northwind", true);
            verifyLanguages (controller, view);
            verifySheets (controller, view);
            verifySizes (controller, view);
            verifyHeader (window);
            verifyStatusBar (view);
            verifyKeyboard (controller, view);
            verifyMovingRows (controller, view);
            verifyMovingPanels (controller, view);
            verifyDetails (controller);
        }
        verifyDropDown();
        verifyMeter();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

private:
    static constexpr const char* effectNames[] = { "Air", "Echo Remover", "Clarity", "Northwind Comp 2", "Test Gain", "Northwind Tone 3",
                                                   "Northwind De-Esser", "Equaliser with an unusually long name 1969", "Tape Colour", "Test Gain" };

    void prepareData (const juce::File& root)
    {
        beginTest ("The window works with a full chain and catalogue");
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
        host.describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH).getFullPathName(), found);
        expectEquals (found.size(), 2);

        Profile profile;
        profile.name = "Voice chat";

        for (int index = 0; index < juce::numElementsInArray (effectNames); ++index)
        {
            EffectRecord effect;
            // A VST3 file is found by the name of its class, so only the VST2 effect can be renamed.
            effect.plugin = *found[index == 4 || index == 9 ? 1 : 0];

            if (index != 4 && index != 9)
                effect.plugin.name = effectNames[index];

            effect.bypassed = index == 8;
            profile.effects.push_back (std::move (effect));
        }

        const auto data = root.getChildFile ("data");
        expect (ProfileStore (data.getChildFile ("profiles")).save (profile).wasOk());

        auto settings = Settings::defaults();
        settings.activeProfileId = profile.id;
        settings.input = { "missing-in", "Test Microphone (Studio USB 2000)" };
        settings.output = { "missing-out", "Line 1 (Test Audio Cable)" };
        settings.monitor = { "missing-phones", "Headphones (Studio USB 2000)" };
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
            plugin.fileOrIdentifier = "C:\\Plugins\\" + vendor + "\\" + effect + format;
            catalog.put ({ { plugin.fileOrIdentifier, format, {} }, ScanOutcome::ok, { plugin } });
        };

        for (const auto* vendor : { "Acme", "Blue Hill", "Contoso", "Fabrikam", "Tailspin", "Wingtip", "" })
            for (const auto* effect : { "One", "Two", "Three" })
                add (vendor, effect, "VST3");

        for (const auto* effect : { "Northwind Comp 2", "Northwind Tone 3", "Northwind De-Esser" })
            add ("Northwind", effect, "VST");

        for (const auto* effect : { "Comp 3", "Tone 4 with quite a long descriptive name" })
            add ("Northwind", effect, "VST3");

        catalog.put ({ { "C:\\Plugins\\Broken effect.dll", "VST", {} }, ScanOutcome::crashed, {} });
        catalog.put ({ { "C:\\Plugins\\Old effect.dll", "VST", {} }, ScanOutcome::wrongArchitecture, {} });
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

    void verifyLanguages (AppController& controller, MainView& view)
    {
        beginTest ("Russian and English, switched without a restart");
        view.setSize (MainView::preferredWidth, MainView::preferredHeight);

        for (const auto& [language, code] : { std::pair (Language::russian, "ru"), std::pair (Language::english, "en") })
        {
            controller.setLanguage (language);
            view.refresh();
            snapshot (view, juce::String ("main-") + code);
            expectTextsFit (view, code);
        }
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
        file.replaceWithText (
            "<PROPERTIES><VALUE name=\"pluginListActive\"><KNOWNPLUGINS>"
            "<PLUGIN name=\"Comp 3\" format=\"VST3\" manufacturer=\"Northwind\" version=\"1.0\" file=\"C:\\x.vst3\" uid=\"1\"/>"
            "<PLUGIN name=\"Northwind Tone 3\" format=\"VST\" manufacturer=\"Northwind\" version=\"0.9\" file=\"C:\\y.dll\" uid=\"2\"/>"
            "<PLUGIN name=\"Lost Effect\" format=\"VST\" manufacturer=\"Nobody\" version=\"3\" file=\"C:\\z.dll\" uid=\"3\"/>"
            "</KNOWNPLUGINS></VALUE><VALUE name=\"plugin-order-Comp 31.0VST3\" val=\"1\"/>"
            "<VALUE name=\"plugin-bypass-Lost Effect3VST\" val=\"1\"/></PROPERTIES>");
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
        findChainList (view, list);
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
        findChainList (view, list);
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
        const auto send = [&panels] (GroupPanel& panel, void (juce::Component::*handler) (const juce::MouseEvent&), juce::Point<int> position, juce::Point<int> start)
        {
            const auto now = juce::Time::getCurrentTime();
            const auto local = [&] (juce::Point<int> point) { return (point - panel.getPosition()).toFloat(); };
            (static_cast<juce::Component&> (panels).*handler) ({ juce::Desktop::getInstance().getMainMouseSource(), local (position),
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
    }

    void verifyDetails (AppController& controller)
    {
        beginTest ("Every line of the audio details is explained in one fixed place");

        for (const auto language : { Language::english, Language::russian })
        {
            controller.setLanguage (language);
            DetailsSheet sheet (controller);
            sheet.placeIn ({ MainView::minimumWidth, MainView::minimumHeight });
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
                    snapshot (sheet, language == Language::russian ? "details-ru" : "details-en");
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
        expectWithinAbsoluteError (meter.levelDb(), -20.0f, 0.5f, "a peak is held");
        run (0.0f, 1.0);
        expect (meter.levelDb() < -30.0f && meter.levelDb() > -60.0f, "then it falls steadily");
        run (0.0f, 5.0);
        expect (meter.valueText() == silent);

        juce::Random random (7);
        run (gain (-62.0f), 1.0);

        for (int index = 0; index < 200; ++index)
        {
            meter.setPeak (gain (-62.0f + 4.0f * random.nextFloat()), step);
            expect (meter.valueText() != silent, "background noise is not silence");
        }

        meter.setPeak (1.0f, step);
        expect (meter.getTooltip().isNotEmpty(), "clipping is reported at once");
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
