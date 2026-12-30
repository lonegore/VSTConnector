#include "CaptureTest.h"
#include "apo/CaptureHost.h"
#include "apo/HostBridge.h"
#include "TestSupport.h"
#include "effects/TestEffectDsp.h"
#include "plugins/EffectChain.h"
#include "plugins/EffectRack.h"
#include "plugins/PluginHost.h"
#include "plugins/PluginCatalog.h"
#include "plugins/BuiltinEffect.h"
#include "state/BuiltinPresets.h"
#include "ui/DropDown.h"
#include "app/Strings.h"
#include "ui/Widgets.h"
#include "Snapshot.h"

namespace
{

constexpr auto sampleRateHz = 48000.0;
constexpr auto blockFrames = 480;

/** The same life cycle for both formats: find, create, process, edit, save, recreate, restore. */
class PluginFormatTests final : public juce::UnitTest
{
public:
    PluginFormatTests() : UnitTest ("Plugin formats", "PluginFormats") {}

    void runTest() override
    {
        verifyBuiltins();
        verifyFormat (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll"));
        verifyFormat (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH));
        verifyRestoredVst3();
        verifyMixedOrder();
        verifyCaptureSessions();
        verifyMissedDeadline();
        verifyPacketLengths();
    }

private:
    void verifyToggle (juce::ToggleButton& toggle)
    {
        const auto middle = toggle.getHeight() / 2;
        const auto end = 22 + juce::GlyphArrangement::getStringWidthInt (theme::font(), toggle.getButtonText());
        const auto hit = [&] (int x, int y) { return toggle.getLocalBounds().contains (x, y) && toggle.hitTest (x, y); };
        expect (hit (6, middle) && hit (28, middle), "Square and label are clickable");
        expect (hit (6, middle - 6) && hit (6, middle + 4)
                && ! hit (6, middle - 7) && ! hit (6, middle + 5), "Hit area follows the raised 11px square");
        expect (! hit (16, middle) && ! hit (end + 3, middle) && ! hit (28, 1),
                "Empty space must not toggle an effect setting");
        expect (! toggle.getMouseClickGrabsKeyboardFocus() && toggle.getWantsKeyboardFocus(),
                "Mouse clicks do not latch the keyboard highlight");
    }

    void verifyCompressorControls (juce::AudioProcessorEditor& editor, BuiltinEffect& fx)
    {
        juce::TextButton* details = nullptr;
        for (auto* child : editor.getChildren())
        {
            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (child)) verifyToggle (*toggle);
            if (auto* b = dynamic_cast<juce::TextButton*> (child); b && b->getButtonText() == tr (Text::compressorDetails))
                details = b;
        }
        if (! details) return expect (false, "Missing compressor controls");
        const auto initial = fx.settings();
        details->onClick();
        expect (fx.settings() == initial, "Opening details leaves simple compression unchanged");
        const Text titles[] { Text::threshold, Text::ratio, Text::attack, Text::release, Text::makeupGain };
        const char* values[] { "-30", "10", "0.1", "50,1", "0" };
        for (auto* child : editor.getChildren())
            for (auto* item : child->getChildren())
            {
                if (auto* slider = dynamic_cast<TrackSlider*> (item); slider && slider->getName() == tr (Text::release))
                    expect (slider->getInterval() == 1);
                if (auto* toggle = dynamic_cast<juce::ToggleButton*> (item))
                {
                    verifyToggle (*toggle);
                    toggle->setToggleState (true, juce::sendNotificationSync);
                }
                if (auto* label = dynamic_cast<juce::Label*> (item))
                    for (int i = 0; i < 5; ++i)
                        if (label->getName() == tr (titles[i]))
                        {
                            label->showEditor();
                            if (auto* field = label->getCurrentTextEditor()) field->setText (values[i]);
                            label->hideEditor (false);
                        }
            }
        expect (fx.settings().dynamics == BuiltinEffect::Compression { -3000, 1000, 1, 50, 0, 220 });
        test::pumpMessages (40);
        expect (test::snapshotNow (editor, currentLanguage() == Language::russian ? "Compression-ru" : "Compression-en"));
        details->onClick();
    }

    void verifyPresetLibrary (juce::AudioProcessorEditor& editor, BuiltinEffect& fx)
    {
        DropDown::ActionButton* manage = nullptr;
        for (auto* child : editor.getChildren())
            if (auto* button = dynamic_cast<DropDown::ActionButton*> (child)) manage = button;
        if (! manage || manage->actions().size() != 1) return expect (false, "Missing Save As");
        juce::Component window;
        window.setBounds (-30000, -30000, editor.getWidth(), editor.getHeight());
        window.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        window.addAndMakeVisible (editor);
        window.setVisible (true);
        const auto checkFocus = [&]
        {
            expect (test::pumpUntil ([&] { return editor.hasKeyboardFocus (false); }, 250),
                    "Closing a preset sheet returns focus to the editor without highlighting Save");
            expect (! manage->hasKeyboardFocus (false) && manage->getWantsKeyboardFocus());
        };
        const auto name = [&] (const juce::String& text)
        {
            for (auto* child : editor.getChildren())
                for (auto* item : child->getChildren())
                    if (auto* field = dynamic_cast<juce::TextEditor*> (item))
                    {
                        field->setText (text);
                        field->onReturnKey();
                        return;
                    }
            expect (false, "Missing preset name editor");
        };
        manage->actions().front().invoke();
        name ("Voice");
        checkFocus();
        manage->grabKeyboardFocus();
        expect (manage->hasKeyboardFocus (false), "Save remains accessible by keyboard");
        editor.grabKeyboardFocus();
        if (manage->actions().size() != 4) return expect (false, "Saved preset actions");
        const auto id = fx.selection.id;
        expect (! id.isNull());
        BuiltinEffect other (fx.kind);
        std::unique_ptr<juce::AudioProcessorEditor> second (other.createEditorAndMakeActive());
        juce::ComboBox* box = nullptr;
        for (auto* child : second->getChildren())
            if (auto* menu = dynamic_cast<juce::ComboBox*> (child)) box = menu;
        if (! box || box->getItemText (4) != "Voice") return expect (false, "Presets are shared between instances");
        box->setSelectedId (5, juce::sendNotificationSync);
        expect (other.settings() == fx.settings() && other.selection.id == id);
        const auto original = other.settings();
        juce::MemoryBlock state;
        other.getStateInformation (state);
        BuiltinEffect restored (fx.kind);
        restored.setStateInformation (state.getData(), int (state.getSize()));
        expect (restored.settings() == original && restored.selection == other.selection,
                "A chain opened from a saved preset retains both its sound and preset ID");
        auto modified = original;
        ++modified.first;
        fx.change (modified);
        manage->actions()[0].invoke();
        manage->actions()[2].invoke();
        name ("Speech");
        checkFocus();
        BuiltinPresets::List saved;
        expect (BuiltinPresets::load (saved) && saved.size() == 1 && saved[0].name == "Speech"
                && saved[0].values == modified && saved[0].id == id);
        expect (other.settings() == original, "Saving does not overwrite another chain");
        manage->actions()[3].invoke();
        juce::TextButton* confirm = nullptr;
        for (auto* child : editor.getChildren())
            for (auto* item : child->getChildren())
                if (auto* b = dynamic_cast<juce::TextButton*> (item); b && b->getButtonText() == tr (Text::remove))
                    confirm = b;
        if (! confirm) return expect (false, "Missing delete confirmation");
        confirm->onClick();
        checkFocus();
        expect (BuiltinPresets::load (saved) && saved.empty() && fx.selection.id.isNull() && fx.settings() == modified);
        fx.change (original);
    }

    void verifyBuiltins()
    {
        test::TemporaryFolder root;
        juce::ScopedValueSetter<juce::File> library (BuiltinPresets::file, root.path.getChildFile ("effect-presets.json"));
        beginTest ("Factory effects are available on a clean installation without scanning");
        const PluginCatalog catalog;
        const auto groups = catalog.vendors();
        expect (groups.size() == 1 && groups.front().plugins.size() == 3);
        using FX = BuiltinEffect;
        const auto& plugins = FX::list();
        const auto language = currentLanguage();
        theme::LookAndFeel look;
        for (const auto& d : plugins)
        {
            beginTest (d.name + ": editor, signal isolation and state");
            expect (catalog.resolve (d) == &d);
            auto source = create (d);
            auto* fx = dynamic_cast<FX*> (source.get());
            if (! fx) return expect (false);
            FX other (fx->kind);
            other.prepareToPlay (sampleRateHz, blockFrames);
            other.monitor (true);
            expectEquals (fx->getLatencySamples(), 0);
            for (auto lang : { Language::russian, Language::english })
            {
                setCurrentLanguage (lang);
                expect (catalog.vendors (fx->getName()).size() == 1);
                std::unique_ptr<juce::AudioProcessorEditor> editor (fx->createEditorAndMakeActive());
                if (! editor) return expect (false, "Editor must reopen on the same processor");
                editor->setLookAndFeel (&look);
                int sliders = 0;
                for (auto* child : editor->getChildren())
                    if (auto* slider = dynamic_cast<TrackSlider*> (child))
                    {
                        if (! sliders++) slider->setValue (fx->kind == FX::compressor ? 60 : -6, juce::sendNotificationSync);
                    }
                expectEquals (sliders, fx->kind == FX::equalizer ? 3 : 1);
                expect (fx->settings().first == (fx->kind == FX::compressor ? 60 : -6));
                const auto signal = processConstant ({ fx }, 0.9f);
                const auto peaks = fx->takePeaks();
                expect (peaks.input == 0.9f && peaks.output > 0 && other.takePeaks().input == 0);
                if (fx->kind == FX::equalizer)
                {
                    FX::SpectrumFrame frame;
                    expect (fx->readSpectrum (frame) && ! other.readSpectrum (frame));
                    expectWithinAbsoluteError (signal, 0.9f * juce::Decibels::decibelsToGain (-6.0f), 0.001f);
                }
                else expect (peaks.reduction > 0 && signal < 0.55f);
                juce::AudioBuffer<float> audio (2, FX::fftSize);
                juce::MidiBuffer midi;
                for (int block = 0; block < 7; ++block)
                {
                    for (int i = 0; i < audio.getNumSamples(); ++i)
                    {
                        const auto sample = float (0.8 * std::sin (i * 0.065) + 0.12 * std::cos (i * 0.53));
                        audio.setSample (0, i, sample);
                        audio.setSample (1, i, -sample * 0.5f);
                    }
                    fx->processBlock (audio, midi);
                    test::pumpMessages (35);
                }
                expect (test::snapshotNow (*editor, d.name + (lang == Language::russian ? "-ru" : "-en")));
                if (fx->kind == FX::equalizer)
                {
                    juce::TextButton* details = nullptr;
                    for (auto* child : editor->getChildren())
                        if (auto* b = dynamic_cast<juce::TextButton*> (child); b && b->getButtonText() == tr (Text::eqFrequencies))
                            details = b;
                    if (! details) return expect (false, "Missing frequency settings");
                    const int compact = editor->getHeight();
                    details->onClick();
                    expect (editor->getHeight() > compact);
                    int bands = 0, cuts = 0;
                    for (auto* child : editor->getChildren())
                        for (auto* item : child->getChildren())
                        {
                            if (auto* slider = dynamic_cast<TrackSlider*> (item))
                            {
                                expect (slider->getMinimum() == 20 && slider->getMaximum() == 20000);
                                ++bands;
                            }
                            if (auto* toggle = dynamic_cast<juce::ToggleButton*> (item))
                            {
                                verifyToggle (*toggle);
                                toggle->setToggleState (true, juce::sendNotificationSync);
                                ++cuts;
                            }
                            if (auto* label = dynamic_cast<juce::Label*> (item); label && label->getName() == tr (Text::lowCut))
                            {
                                label->showEditor();
                                if (auto* field = label->getCurrentTextEditor())
                                    field->setText ("250");
                                label->hideEditor (false);
                            }
                        }
                    expect (bands == 5 && cuts == 2 && fx->settings().hz[3] == 250 && fx->settings().cuts == 3);
                    fx->processBlock (audio, midi);
                    test::pumpMessages (40);
                    expect (test::snapshotNow (*editor, lang == Language::russian ? "Frequencies-ru" : "Frequencies-en"));
                    details->onClick();
                    expect (editor->getHeight() == compact && fx->settings().cuts == 3);
                }
                if (fx->kind == FX::compressor) verifyCompressorControls (*editor, *fx);
                verifyPresetLibrary (*editor, *fx);
                for (auto* child : editor->getChildren())
                    if (auto* menu = dynamic_cast<juce::ComboBox*> (child))
                    {
                        const auto manual = fx->settings();
                        menu->setSelectedId (3, juce::sendNotificationSync);
                        expect (fx->settings() != FX::defaults (fx->kind));
                        expect (menu->getItemText (menu->indexOfItemId (4)) == tr (Text::presetCustom),
                                "The last manual settings must remain selectable");
                        menu->setSelectedId (4, juce::sendNotificationSync);
                        expect (fx->settings() == manual, "Switching back must restore all manual parameters");
                        menu->setSelectedId (1, juce::sendNotificationSync);
                        expect (fx->settings() == FX::defaults (fx->kind));
                        menu->setSelectedId (2, juce::sendNotificationSync);
                    }
                editor->setLookAndFeel (nullptr);
            }
            juce::MemoryBlock state;
            fx->getStateInformation (state);
            expect (PluginHost::isKnownState (d, state));
            expect (! PluginHost::isKnownState (plugins[d.uniqueId % 3], state));
            other.setStateInformation (state.getData(), int (state.getSize()));
            expect (other.settings() == fx->settings() && other.selection == fx->selection);
            state[5] = 127;
            expect (! PluginHost::isKnownState (d, state));
            other.setStateInformation (state.getData(), int (state.getSize()));
            expect (other.settings() == fx->settings());
        }
        setCurrentLanguage (language);

        beginTest ("Compressor ratio and detector-only low cut");
        FX compressor (FX::compressor);
        compressor.prepareToPlay (sampleRateHz, blockFrames);
        auto dynamics = FX::defaults (FX::compressor);
        dynamics.dynamics = { -3000, 1000, 1, 50, 0, 0 };
        compressor.change (dynamics);
        expectWithinAbsoluteError (processConstant ({ &compressor }, 1), juce::Decibels::decibelsToGain (-27.0f), 0.0001f);
        dynamics.dynamics[5] = 220;
        compressor.change (dynamics);
        expectWithinAbsoluteError (processConstant ({ &compressor }, 1, 60), 1.0f, 0.001f);

        beginTest ("EQ accepts old three-band profiles and extended frequency settings");
        const auto& eq = plugins[1];
        const uint8_t legacy[] { 'V', 'C', 'F', '1', 2, 0, 3, 0 };
        expect (PluginHost::isKnownState (eq, juce::MemoryBlock (legacy, sizeof (legacy))));
        const uint8_t extended[] { 'V', 'C', 'F', '2', 2, 0, 3, 0, 180, 0, 176, 4, 136, 19, 250, 0, 224, 46, 3 };
        expect (PluginHost::isKnownState (eq, juce::MemoryBlock (extended, sizeof (extended))));
        FX filter (FX::equalizer);
        filter.prepareToPlay (48000, 256);
        filter.setStateInformation (extended, sizeof (extended));
        expect (filter.settings().hz[3] == 250 && filter.settings().cuts == 3);
        juce::MemoryBlock encoded;
        filter.getStateInformation (encoded);
        expect (encoded == juce::MemoryBlock (extended, sizeof (extended)));
        encoded[9] = 255;
        expect (! PluginHost::isKnownState (eq, encoded));
        filter.setStateInformation (legacy, sizeof (legacy));
        expect (filter.settings().hz[3] == 80 && ! filter.settings().cuts);
        filter.getStateInformation (encoded);
        expect (encoded == juce::MemoryBlock (legacy, sizeof (legacy)));

        beginTest ("Low and high cuts attenuate opposite ends of the spectrum; the mid band follows its centre");
        const auto measure = [&] (FX::Settings p, double hz)
        {
            filter.change (p);
            filter.reset();
            juce::AudioBuffer<float> b (2, 256);
            juce::MidiBuffer events;
            double energy = 0;
            for (int k = 0; k < 60; ++k)
            {
                b.clear();
                for (int n = 0; n < 256; ++n)
                    b.setSample (0, n, float (std::sin (juce::MathConstants<double>::twoPi * hz * (k * 256 + n) / 48000)));
                filter.processBlock (b, events);
                if (k >= 30)
                    for (int n = 0; n < 256; ++n)
                        energy += juce::square (b.getSample (0, n));
            }
            return std::sqrt (2 * energy / (30 * 256));
        };
        auto p = FX::defaults (FX::equalizer);
        p.hz = { 100, 2500, 9000, 250, 4000 };
        p.cuts = 1;
        expectWithinAbsoluteError (measure (p, 250), 0.707, 0.001);
        expect (measure (p, 50) < 0.05 && measure (p, 8000) > 0.99);
        p.cuts = 2;
        expectWithinAbsoluteError (measure (p, 4000), 0.707, 0.001);
        expect (measure (p, 16000) < 0.05 && measure (p, 50) > 0.99);
        p.cuts = 3;
        expect (measure (p, 50) < 0.05 && measure (p, 1000) > 0.98 && measure (p, 16000) < 0.05);
        p.cuts = 0;
        p.second = 6;
        expectWithinAbsoluteError (measure (p, 2500), juce::Decibels::decibelsToGain (6.0), 0.001);

        beginTest ("Sample limiting links all channels and catches the first transient");
        juce::String error;
        auto limiter = host.create (plugins[2], sampleRateHz, 128, error, 8);
        if (! limiter) return expect (false, error);
        limiter->prepareToPlay (sampleRateHz, 128);
        juce::AudioBuffer<float> surround (8, 128);
        surround.clear();
        surround.setSample (7, 0, -2.0f);
        surround.setSample (0, 0, 1.0f);
        juce::MidiBuffer midi;
        limiter->processBlock (surround, midi);
        expectWithinAbsoluteError (surround.getMagnitude (0, 128), juce::Decibels::decibelsToGain (-3.0f), 1.0e-6f);
        expectEquals (surround.getSample (0, 0), -0.5f * surround.getSample (7, 0));
        for (int db = 0; db >= -30; --db)
        {
            limiter->reset(); // Test the first transient without the previous ceiling's release.
            static_cast<FX&> (*limiter).change ({ FX::limiter, int8_t (db) });
            surround.clear();
            surround.setSample (7, 0, 2.0f);
            limiter->processBlock (surround, midi);
            expectWithinAbsoluteError (surround.getMagnitude (0, 128), juce::Decibels::decibelsToGain (float (db)), 1.0e-6f);
        }

        beginTest ("The limiter graph measures attenuation, not the input level");
        auto& meter = static_cast<FX&> (*limiter);
        meter.reset();
        meter.monitor (true);
        meter.change ({ FX::limiter, -1 });
        surround.clear();
        surround.setSample (0, 0, juce::Decibels::decibelsToGain (-36.9f));
        meter.processBlock (surround, midi);
        const auto quiet = meter.takePeaks();
        expect (quiet.input > 0 && quiet.input == quiet.output && quiet.reduction == 0);
        meter.change ({ FX::limiter, -6 });
        surround.setSample (0, 0, juce::Decibels::decibelsToGain (-3.0f));
        meter.processBlock (surround, midi);
        expectWithinAbsoluteError (-juce::Decibels::gainToDecibels (1 - meter.takePeaks().reduction), 3.0f, 0.001f);
    }

    using Instance = std::unique_ptr<juce::AudioPluginInstance>;

    juce::PluginDescription describe (const juce::String& format, const juce::File& file)
    {
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (format, file.getFullPathName(), found);
        expectEquals (found.size(), 1, file.getFullPathName());
        return found.isEmpty() ? juce::PluginDescription() : *found.getFirst();
    }

    Instance create (const juce::PluginDescription& description)
    {
        juce::String error;
        auto instance = host.create (description, sampleRateHz, blockFrames, error);
        expect (instance != nullptr, error);

        if (instance != nullptr)
            instance->prepareToPlay (sampleRateHz, blockFrames);

        return instance;
    }

    static void setParameter (juce::AudioPluginInstance& plugin, int index, float value)
    {
        plugin.getParameters()[index]->setValueNotifyingHost (value);
    }

    /** Feeds a constant and returns the last output sample, when any delay has passed. */
    static float processConstant (const std::vector<juce::AudioProcessor*>& effects, float input, int blocks = 12)
    {
        EffectChain chain;
        chain.prepare (blockFrames);
        chain.setEffects (effects);
        juce::AudioBuffer<float> buffer (2, blockFrames);

        for (int block = 0; block < blocks; ++block)
        {
            for (int channel = 0; channel < 2; ++channel)
                juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), input, blockFrames);

            chain.process (buffer);
        }

        return buffer.getSample (1, blockFrames - 1);
    }

    void verifyFormat (const juce::String& format, const juce::File& file)
    {
        beginTest (format + ": description");
        const auto description = describe (format, file);
        // JUCE names a VST2 plugin after its file, which is also what tells variants such as "(Mono)" apart.
        expectEquals (description.name, juce::String (format == PluginHost::vst2FormatName ? "TestGain" : "Test Gain"));
        expectEquals (description.descriptiveName, juce::String ("Test Gain"));
        expectEquals (description.manufacturerName, juce::String ("Test Vendor"));

        beginTest (format + ": buses, processing and parameters");
        auto plugin = create (description);

        if (plugin == nullptr)
            return;

        expectEquals (plugin->getMainBusNumInputChannels(), 2);
        expectEquals (plugin->getTotalNumInputChannels(), 2, "the side-chain must be off");
        setParameter (*plugin, TestEffectDsp::amount, 0.75f);
        expectWithinAbsoluteError (processConstant ({ plugin.get() }, 0.2f), 0.3f, 1.0e-5f);

        beginTest (format + ": native editor opens and closes");
        {
            juce::Component window;
            window.setSize (400, 300);
            window.addToDesktop (0);
            std::unique_ptr<juce::AudioProcessorEditor> editor (plugin->createEditorAndMakeActive());
            expect (editor != nullptr);

            if (editor != nullptr)
            {
                window.addAndMakeVisible (*editor);
                test::pumpMessages (100);
                expect (editor->getWidth() > 0 && editor->getHeight() > 0);
                window.removeChildComponent (editor.get());
            }
        }

        beginTest (format + ": state survives a new instance");
        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        expect (state.getSize() > 0);
        plugin.reset();

        auto restored = create (description);
        auto independent = create (description);

        if (restored == nullptr || independent == nullptr)
            return;

        restored->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        test::pumpMessages (50);
        expectWithinAbsoluteError (restored->getParameters()[TestEffectDsp::amount]->getValue(), 0.75f, 1.0e-4f);
        expectWithinAbsoluteError (processConstant ({ restored.get() }, 0.2f), 0.3f, 1.0e-5f);
        expectWithinAbsoluteError (processConstant ({ independent.get() }, 0.2f), 0.2f, 1.0e-5f);

        beginTest (format + ": reported latency");
        setParameter (*restored, TestEffectDsp::latency, 0.5f);
        processConstant ({ restored.get() }, 0.0f);
        test::pumpMessages (300);
        expectEquals (restored->getLatencySamples(), 2400);

        restored->releaseResources();
        independent->releaseResources();
    }

    void verifyRestoredVst3()
    {
        beginTest ("VST3 prepares the saved delay before the first block in either startup order");
        EffectRecord saved;
        saved.plugin = describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH));
        auto source = create (saved.plugin);
        if (! source)
            return;
        setParameter (*source, TestEffectDsp::latency, 0.5f);
        processConstant ({ source.get() }, 0.0f);
        source->getStateInformation (saved.state);
        source->releaseResources();

        for (const bool streamFirst : { false, true })
        {
            CaptureHost capture ("Local\\VstcTest-" + juce::Uuid().toString());
            EffectRack rack (capture);
            expect (rack.setRecords ({ saved }));
            if (streamFirst)
                rack.prepare (sampleRateHz, blockFrames);
            rack.loadNext();
            if (! streamFirst)
                rack.prepare (sampleRateHz, blockFrames);
            auto* plugin = rack[0].processor();
            expect (plugin != nullptr, rack[0].problem);
            if (! plugin)
                return;
            test::pumpMessages (100);
            expectEquals (rack.latencySamples(), 2400, streamFirst ? "stream first" : "plugin first");
            expectWithinAbsoluteError (processConstant ({ plugin }, 0.25f, 5), 0.0f, 1.0e-5f);
            expectWithinAbsoluteError (processConstant ({ plugin }, 0.25f, 1), 0.25f, 1.0e-5f);
            expect (rack.setBypassed (saved.id, true) && rack.setBypassed (saved.id, false));
            test::pumpMessages (100);
            expectEquals (rack.latencySamples(), 2400, "after re-enabling");
            setParameter (*plugin, TestEffectDsp::latency, 0.25f);
            rack.prepare (44100.0, 441);
            test::pumpMessages (100);
            expectEquals (rack.latencySamples(), 1200, "new stream format reaches the active VST3");
            rack.release();
        }
    }

    /** Twice the input from VST2, then +0.1 from VST3. */
    std::vector<Instance> createGainThenBias()
    {
        std::vector<Instance> effects;
        effects.push_back (create (describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll"))));
        effects.push_back (create (describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH))));

        if (effects[0] == nullptr || effects[1] == nullptr)
            return {};

        setParameter (*effects[0], TestEffectDsp::amount, 1.0f);
        setParameter (*effects[1], TestEffectDsp::operation, 1.0f);
        setParameter (*effects[1], TestEffectDsp::amount, 0.1f);
        return effects;
    }

    void verifyMixedOrder()
    {
        beginTest ("The order of a VST2 and a VST3 effect matters and is respected");
        const auto effects = createGainThenBias();

        if (effects.empty())
            return;

        expectWithinAbsoluteError (processConstant ({ effects[0].get(), effects[1].get() }, 0.2f), 0.5f, 1.0e-4f);
        expectWithinAbsoluteError (processConstant ({ effects[1].get(), effects[0].get() }, 0.2f), 0.6f, 1.0e-4f);
    }

    /** The peer checks the samples, refusals and silence. Here the host comes and goes. */
    void verifyCaptureSessions()
    {
        beginTest ("A capture peer gets VST2 then VST3 audio, loses the host and gets a new one");
        constexpr auto cycles = 6;
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        const apo::Handle next (CreateEventW (nullptr, FALSE, FALSE, (prefix + "next").toWideCharPointer()));
        const apo::Handle done (CreateEventW (nullptr, FALSE, FALSE, (prefix + "done").toWideCharPointer()));
        juce::ChildProcess peer;
        const auto started = peer.start (juce::StringArray { TEST_CAPTURE_PEER, prefix, juce::String (cycles) }, 0);
        expect (started);
        captureTest::Resources afterFirst;

        const auto peerAsks = [&]
        {
            auto asked = false;
            test::pumpUntil ([&] { return (asked = WaitForSingleObject (next.get(), 0) == WAIT_OBJECT_0) || ! peer.isRunning(); }, 20000);
            return asked;
        };

        for (int cycle = 0; started && cycle < cycles && peerAsks(); ++cycle)
        {
            {
                auto plugins = createGainThenBias();
                CaptureHost captureHost (prefix);
                std::vector<juce::AudioProcessor*> order;
                for (const auto& plugin : plugins)
                    order.push_back (plugin.get());
                expect (captureHost.editChain ([&] (EffectChain& chain) { chain.setEffects (std::move (order)); }));
                auto prepared = 0;
                captureHost.onPrepare = [&] (double rate, int frames)
                {
                    ++prepared;
                    expect (rate == sampleRateHz && frames == blockFrames);
                    for (const auto& plugin : plugins)
                        plugin->prepareToPlay (rate, frames);
                };
                captureHost.start (captureTest::microphone);
                expect (captureHost.link() == CaptureHost::Link::waiting);
                SetEvent (done.get());

                expect (peerAsks());
                expect (captureHost.link() == CaptureHost::Link::connected && captureHost.processedPackets() > captureTest::fullPackets);
                expectEquals (prepared, 2, "once for each stream");
                expect (captureHost.stop() && captureHost.link() == CaptureHost::Link::off);
            }
            SetEvent (done.get());

            const auto resources = captureTest::Resources::count();
            if (cycle == 0)
                afterFirst = resources;
            if (cycle == cycles - 1)
                expect (! resources.leakedSince (afterFirst, cycle), "a host leaves something behind");
        }

        if (started && ! test::pumpUntil ([&] { return ! peer.isRunning(); }, 10000))
        {
            expect (false, "the peer hangs");
            peer.kill();
            peer.waitForProcessToFinish (5000);
        }

        expectEquals (static_cast<int> (peer.getExitCode()), 0, "the failed line of CapturePeer.cpp");
    }

    void verifyMissedDeadline()
    {
        beginTest ("Capture emits silence on a missed deadline and never replays late audio");
        apo::Exchange exchange;
        apo::CaptureBridge capture (exchange, { 1, 1, 48000 });
        apo::CaptureBridge::Packets packets;
        float sample = 0.25f, result = 1.0f;
        APO_CONNECTION_PROPERTY input { reinterpret_cast<UINT_PTR> (&sample), 1, BUFFER_VALID, 0 };
        APO_CONNECTION_PROPERTY output { reinterpret_cast<UINT_PTR> (&result), 0, BUFFER_INVALID, 0 };
        capture.processTracked (input, output, packets);
        expect (packets.busy == 0 && packets.late == 0);
        expect (output.u32BufferFlags == BUFFER_SILENT && result == 0.0f);
        expect (exchange.stereo[0][0] == sample && exchange.stereo[1][0] == sample);
        sample = 0.5f;
        result = 1.0f;
        capture.processTracked (input, output, packets);
        expect (packets.busy == 1 && packets.late == 1);
        capture.processTracked (input, output, packets);
        expect (packets.busy == 2 && packets.late == 1, "An unsent packet has no reply deadline");
        expect (output.u32BufferFlags == BUFFER_SILENT && result == 0.0f && exchange.stereo[0][0] == 0.25f);
        exchange.state.store (apo::Exchange::State::output);
        capture.processTracked (input, output, packets);
        expect (output.u32BufferFlags == BUFFER_SILENT && exchange.stereo[0][0] == sample);
        exchange.state.store (apo::Exchange::State::output);
        input.u32BufferFlags = BUFFER_SILENT;
        capture.processTracked (input, output, packets);
        expect (packets.busy == 2 && packets.late == 1, "An on-time reply adds no misses");
        expect (output.u32BufferFlags == BUFFER_VALID && result == sample);
        expect (exchange.stereo[0][0] == 0.0f && exchange.stereo[1][0] == 0.0f);
        exchange.stereo[0][0] = std::numeric_limits<float>::quiet_NaN();
        exchange.state.store (apo::Exchange::State::output);
        capture.process (input, output);
        expect (output.u32BufferFlags == BUFFER_SILENT && result == 0.0f);
        exchange.state.store (apo::Exchange::State::output);
        input.u32ValidFrameCount = 2;
        result = 1.0f;
        capture.process (input, output);
        expect (output.u32ValidFrameCount == 0 && result == 1.0f);
        expect (output.u32BufferFlags == BUFFER_SILENT && exchange.state.load() == apo::Exchange::State::output);
    }

    /** Every sample is unique for a long time, so a shift, a gap or a repeat of a single frame is noticed. */
    void verifyPacketLengths()
    {
        beginTest ("Packets of changing length keep a constant delay, whatever is late or lost");

        for (const auto& format : { apo::BlockFormat { 480, 2, 48000 }, apo::BlockFormat { 441, 1, 44100 },
                                    apo::BlockFormat { apo::Exchange::maxFrames, 2, 48000 }, apo::BlockFormat { 1, 1, 48000 } })
            verifyPackets (format, nullptr, 0);

        beginTest ("An effect with a delay line sees every frame once");
        auto effect = create (describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll")));
        if (effect != nullptr)
        {
            constexpr auto delayFrames = 120;
            setParameter (*effect, TestEffectDsp::latency, static_cast<float> (delayFrames) / TestEffectDsp::maxLatencySamples);
            verifyPackets ({ blockFrames, 2, 48000 }, effect.get(), delayFrames);
        }

        beginTest ("The host refuses a packet that is longer than its own buffer");
        apo::Exchange exchange;
        juce::AudioBuffer<float> block (2, blockFrames);
        for (const auto frames : { 0u, blockFrames + 1u, ~0u })
        {
            exchange.frames = frames;
            exchange.state = apo::Exchange::State::input;
            expectEquals (apo::takeRequest (exchange, block), 0);
            expect (exchange.state.load() == apo::Exchange::State::idle);
        }

        beginTest ("The host only accepts the block of its own microphone in a format it knows");
        const auto accepts = [] (const auto& change)
        {
            apo::Exchange offered;
            apo::BlockFormat format;
            apo::publish (offered, captureTest::microphone, captureTest::format, 1);
            offered.state = apo::Exchange::State::input;
            change (offered);
            return apo::attach (offered, captureTest::microphone, format) && format == captureTest::format
                && offered.state.load() == apo::Exchange::State::idle;
        };
        expect (accepts ([] (auto&) {}));
        expect (! accepts ([] (auto& e) { e.version = 0; }));
        expect (! accepts ([] (auto& e) { ++e.version; }));
        expect (! accepts ([] (auto& e) { e.size -= 4; }));
        expect (! accepts ([] (auto& e) { e.closed = 1; }));
        expect (! accepts ([] (auto& e) { e.endpointId[0] = L'X'; }));
        expect (! accepts ([] (auto& e) { e.endpointId[wcslen (captureTest::microphone)] = L'2'; }));
        expect (! accepts ([] (auto& e) { e.format.maxFrames = apo::Exchange::maxFrames + 1; }));
        expect (! accepts ([] (auto& e) { e.format.channels = 3; }));
        expect (! accepts ([] (auto& e) { e.format.sampleRate = 0; }));
    }

    /** With an effect the host is always in time: lost packets would never reach its delay line. */
    static void answer (apo::Exchange& exchange, SignalPath& path, juce::AudioBuffer<float>& block)
    {
        if (const auto frames = apo::takeRequest (exchange, block); frames > 0)
        {
            juce::AudioBuffer<float> packet (block.getArrayOfWritePointers(), 2, frames);
            path.process (packet);
            apo::reply (exchange, block, frames);
        }
    }

    void verifyPackets (const apo::BlockFormat& format, juce::AudioProcessor* effect, int effectDelay)
    {
        const auto maxFrames = static_cast<int> (format.maxFrames);
        const auto channels = static_cast<int> (format.channels);
        apo::Exchange exchange;
        apo::CaptureBridge capture (exchange, format);
        SignalPath path;
        path.prepare (format.sampleRate, maxFrames);
        if (effect != nullptr)
            path.chainForEditing().setEffects ({ effect });
        juce::AudioBuffer<float> block (2, maxFrames);
        block.clear();
        for (int faded = 0; faded < 480; faded += maxFrames)
            path.process (block);

        juce::Random random (47);
        std::vector<float> expected (static_cast<size_t> (maxFrames + effectDelay), 0.0f); // the delay, then one value per frame
        std::vector<float> samples (format.maxFrames * format.channels);
        int position = 0, previousStart = 0, wrong = 0, lost = 0;
        auto previousIsOpen = false;

        const auto call = [&] (std::uint32_t frames, APO_BUFFER_FLAGS flags)
        {
            APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (samples.data()), frames, flags, 0 };
            capture.process (buffer, buffer);
            return buffer;
        };

        for (int packet = 0; packet < 3000; ++packet)
        {
            if (packet % 13 == 0) // neither of these may move anything
            {
                expectEquals (static_cast<int> (call (0, BUFFER_VALID).u32ValidFrameCount), 0);
                expectEquals (static_cast<int> (call (format.maxFrames + 1, BUFFER_VALID).u32ValidFrameCount), 0);
            }

            const auto frames = packet % 5 == 0 ? maxFrames : 1 + random.nextInt (maxFrames);
            const auto silent = random.nextInt (20) == 0;
            const auto start = static_cast<int> (expected.size());

            for (int i = 0; i < frames; ++i)
            {
                const auto value = static_cast<float> ((start + i) % 65521 + 1) / 65536.0f;
                expected.push_back (silent ? 0.0f : value);
                for (int channel = 0; channel < channels; ++channel)
                    samples[static_cast<size_t> (i * channels + channel)] = channel == 0 ? value : -value;
            }

            // An unanswered packet is lost, and so is one that finds the host still busy.
            const auto hostIsBusy = exchange.state.load() == apo::Exchange::State::input;
            if (hostIsBusy && previousIsOpen)
                std::fill (expected.begin() + previousStart, expected.begin() + start, 0.0f);
            if (hostIsBusy)
                std::fill (expected.begin() + start, expected.end(), 0.0f);
            lost += hostIsBusy ? 1 : 0;
            previousIsOpen = ! hostIsBusy;
            previousStart = start;

            const auto noData = packet % 2 == 0 ? BUFFER_SILENT : BUFFER_INVALID;
            const auto result = call (static_cast<std::uint32_t> (frames), silent ? noData : BUFFER_VALID);
            auto audible = false;
            for (int i = 0; i < frames; ++i, ++position)
            {
                const auto value = expected[static_cast<size_t> (position)];
                audible = audible || value != 0.0f;
                for (int channel = 0; channel < channels; ++channel)
                    wrong += samples[static_cast<size_t> (i * channels + channel)] != (channel == 0 ? value : -value) ? 1 : 0;
            }
            wrong += result.u32ValidFrameCount != static_cast<std::uint32_t> (frames) ? 1 : 0;
            wrong += result.u32BufferFlags != (audible ? BUFFER_VALID : BUFFER_SILENT) ? 1 : 0;

            if (effect != nullptr || random.nextInt (10) != 0)
                answer (exchange, path, block);
        }

        expectEquals (wrong, 0, juce::String (maxFrames) + " frames");
        expect (effect != nullptr ? lost == 0 : lost > 100);
        expect (exchange.lost.load() >= static_cast<unsigned> (lost));
    }

    PluginHost host;
};

PluginFormatTests pluginFormatTests;

} // namespace
