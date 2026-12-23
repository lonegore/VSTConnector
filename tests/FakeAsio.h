#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

namespace test
{
class FakeAsio final : public juce::AudioIODeviceType
{
public:
    FakeAsio() : AudioIODeviceType ("ASIO") {}

    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return names; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice*, bool) const override { return 0; }
    bool hasSeparateInputsAndOutputs() const override { return false; }

    struct Device final : juce::AudioIODevice
    {
        explicit Device (FakeAsio& driver) : AudioIODevice (driver.names[0], "ASIO"), owner (driver) {}
        ~Device() override { close(); }
        juce::StringArray getInputChannelNames() override { return { "Mic", "Instrument" }; }
        juce::StringArray getOutputChannelNames() override { return { "Left", "Right", "Phones L", "Phones R" }; }
        juce::Array<double> getAvailableSampleRates() override { return { 44100, 48000 }; }
        juce::Array<int> getAvailableBufferSizes() override { return { 64, 128, 256 }; }
        int getDefaultBufferSize() override { return 256; }
        juce::String open (const juce::BigInteger& in, const juce::BigInteger& out, double rate, int frames) override
        {
            if (owner.busy)
                return "Busy";
            owner.inputs = in;
            owner.outputs = out;
            hz = rate;
            size = frames;
            return {};
        }
        void close() override { stop(); size = 0; }
        bool isOpen() override { return size != 0; }
        void start (juce::AudioIODeviceCallback* cb) override
        {
            owner.callback = cb;
            cb->audioDeviceAboutToStart (this);
        }
        void stop() override
        {
            if (auto* cb = std::exchange (owner.callback, nullptr))
                cb->audioDeviceStopped();
        }
        bool isPlaying() override { return owner.callback != nullptr; }
        juce::String getLastError() override { return {}; }
        int getCurrentBufferSizeSamples() override { return size; }
        double getCurrentSampleRate() override { return hz; }
        int getCurrentBitDepth() override { return 24; }
        juce::BigInteger getActiveOutputChannels() const override { return owner.outputs; }
        juce::BigInteger getActiveInputChannels() const override { return owner.inputs; }
        int getOutputLatencyInSamples() override { return 96; }
        int getInputLatencyInSamples() override { return 64; }
        bool hasControlPanel() const override { return true; }
        FakeAsio& owner;
        int size = 0;
        double hz = 0;
    };

    juce::AudioIODevice* createDevice (const juce::String& out, const juce::String& in) override
    {
        ++probes;
        return names.contains (in) && in == out ? new Device (*this) : nullptr;
    }

    juce::StringArray names { "Studio USB ASIO" };
    juce::AudioIODeviceCallback* callback = nullptr;
    juce::BigInteger inputs, outputs;
    int probes = 0;
    bool busy = false;
};
}
