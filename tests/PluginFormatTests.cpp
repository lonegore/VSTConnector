#include "TestSupport.h"
#include "effects/TestEffectDsp.h"
#include "plugins/EffectChain.h"
#include "plugins/PluginHost.h"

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
        verifyFormat (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll"));
        verifyFormat (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH));
        verifyMixedOrder();
    }

private:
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

    void verifyMixedOrder()
    {
        beginTest ("The order of a VST2 and a VST3 effect matters and is respected");
        auto gain = create (describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll")));
        auto bias = create (describe (PluginHost::vst3FormatName, juce::File (TEST_VST3_PATH)));

        if (gain == nullptr || bias == nullptr)
            return;

        setParameter (*gain, TestEffectDsp::amount, 1.0f); // x2
        setParameter (*bias, TestEffectDsp::operation, 1.0f);
        setParameter (*bias, TestEffectDsp::amount, 0.1f); // +0.1

        expectWithinAbsoluteError (processConstant ({ gain.get(), bias.get() }, 0.2f), 0.5f, 1.0e-4f);
        expectWithinAbsoluteError (processConstant ({ bias.get(), gain.get() }, 0.2f), 0.6f, 1.0e-4f);
    }

    PluginHost host;
};

PluginFormatTests pluginFormatTests;

} // namespace
