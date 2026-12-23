#pragma once

#include "audio/ChainRunner.h"
#include "audio/MicrophoneMix.h"
#include "plugins/EffectRack.h"

#include <juce_audio_devices/juce_audio_devices.h>

/** The microphone mix gets a copy after the effects and never delays headphone playback. */
class AsioStream final : public ChainRunner, private juce::AudioIODeviceCallback
{
public:
    struct Format
    {
        int input = -1, output = -1; // zero-based mono input and first channel of the output pair
        double rate = 0;
        int frames = 0;
    };

    EffectRack rack { *this };
    ~AsioStream() override;
    juce::Result start (std::unique_ptr<juce::AudioIODevice>, Format, const juce::String& mixToken);
    bool stop();
    bool isProcessing() const noexcept override { return running.load(); }
    bool isOpen() const noexcept { return device != nullptr; }
    bool failed() const;
    void clearStatistics();
    void setMuted (bool mute);
    void setSendLevel (float gain) noexcept { send.setLevel (gain); }
    bool isMuted() const noexcept { return muted.load(); }
    float takeInput() { return inputPeak.exchange (0); }
    float takeOutput() { return outputPeak.exchange (0); }
    int xruns() const;
    int estimatedLatency() const
    {
        return inputLatency < 0 || outputLatency < 0 ? -1 : inputLatency + outputLatency + rack.latencySamples();
    }
    int sendDrops() const { return device ? send.drops() : lastDrops; }
    int invalid() const { return signalPath.invalidBlocks(); }
    int overBudget() const { return slow.load(); }
    int inputLatency = -1, outputLatency = -1;
    Format actual;

private:
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override { running.store (false); }
    void audioDeviceError (const juce::String&) override { fault.store (true); }
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;

    std::unique_ptr<juce::AudioIODevice> device;
    MicrophoneMix::Send send;
    int channels = 0, lastXruns = -1, lastDrops = 0;
    juce::AudioBuffer<float> block;
    std::atomic<float> inputPeak {}, outputPeak {};
    std::atomic<bool> running {}, muted {}, fault {};
    std::atomic<int> slow {};
    std::atomic<double> lastBlock {};
};
