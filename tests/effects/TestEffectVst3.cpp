#include "TestEffectDsp.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace
{

class TestEffectProcessor final : public juce::AudioProcessor
{
public:
    TestEffectProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput ("Input", juce::AudioChannelSet::stereo())
                              .withOutput ("Output", juce::AudioChannelSet::stereo())
                              .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false))
    {
        const char* names[] = { "Amount", "Op", "Latency" };

        for (int i = 0; i < TestEffectDsp::numParameters; ++i)
            addParameter (parameters[static_cast<size_t> (i)] = new juce::AudioParameterFloat (
                              juce::ParameterID { "p" + juce::String (i), 1 }, names[i],
                              juce::NormalisableRange<float> (0.0f, 1.0f), dsp.values[static_cast<size_t> (i)]));
    }

    const juce::String getName() const override { return "Test Gain"; }
    void prepareToPlay (double, int) override
    {
        readParameters();
        dsp.reset();
        setLatencySamples (dsp.latencySamples());
    }
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        readParameters();
        dsp.process (buffer.getArrayOfWritePointers(), juce::jmin (2, buffer.getNumChannels()), buffer.getNumSamples());

        if (dsp.latencySamples() != getLatencySamples())
            setLatencySamples (dsp.latencySamples());
    }

    void getStateInformation (juce::MemoryBlock& destination) override
    {
        juce::MemoryOutputStream stream (destination, false);

        for (auto* parameter : parameters)
            stream.writeFloat (parameter->get());
    }

    void setStateInformation (const void* data, int size) override
    {
        juce::MemoryInputStream stream (data, static_cast<size_t> (size), false);

        for (auto* parameter : parameters)
            if (! stream.isExhausted())
                *parameter = stream.readFloat();
    }

private:
    void readParameters()
    {
        for (size_t i = 0; i < parameters.size(); ++i)
            dsp.values[i] = parameters[i]->get();
    }

    TestEffectDsp dsp;
    std::array<juce::AudioParameterFloat*, TestEffectDsp::numParameters> parameters {};
};

} // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TestEffectProcessor(); }
