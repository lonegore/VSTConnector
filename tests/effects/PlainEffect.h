#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

/** A stereo processor without any plugin format, parameters or state. Subclasses add processBlock(). */
class PlainEffect : public juce::AudioProcessor
{
public:
    PlainEffect()
        : AudioProcessor (BusesProperties()
                              .withInput ("In", juce::AudioChannelSet::stereo())
                              .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
    }

    const juce::String getName() const override { return "Plain"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};
