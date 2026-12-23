#pragma once

#include "app/AppController.h"
#include "audio/AsioStream.h"

/** The interface stays closed until an explicit driver probe or Start. */
class AsioRoute final : public ChainController
{
public:
    explicit AsioRoute (AppController&);
    ~AsioRoute() override;

    void visit();
    void refreshDrivers (std::unique_ptr<juce::AudioIODeviceType> source = {});
    void selectDriver (const juce::String&, bool showPanel = false);
    void configure (AsioStream::Format, const juce::String& send);
    void start();
    bool stop();
    void toggleMute();
    void service();
    AppController::Status status() const;
    enum class Mix { off, stopped, paused, muted, waiting, on };
    Mix mixStatus() const;
    juce::String report() const;
    bool ready() const { return validFormat() && ! chain().nextToLoad(); }
    const AsioStream& audio() const { return stream; }
    float inputPeak() { return stream.takeInput(); }
    float outputPeak() { return stream.takeOutput(); }
    const juce::StringArray& drivers() const { return driverNames; }
    const juce::String& driver() const { return selected; }
    const juce::StringArray& inputs() const { return inputNames; }
    const juce::StringArray& outputs() const { return outputNames; }
    const juce::Array<double>& rates() const { return sampleRates; }
    const juce::Array<int>& buffers() const { return bufferSizes; }
    const juce::String& sendId() const { return destination; }
    static constexpr int minSendDb = -60, maxSendDb = 12;
    int sendLevelDb() const { return sendDb; }
    void setSendLevelDb (int);
    AsioStream::Format format() const { return requested; }
    bool canShowPanel() const { return hasPanel; }

    const juce::String& sourceProfile() const { return profileId; }
    void chooseProfile (const juce::String&);
    void saveProfile (const juce::String& copy = {});
    void suspend (const juce::String&);
    const EffectRack& chain() const noexcept override { return stream.rack; }
    void addEffect (const juce::PluginDescription&, int) override;
    void removeEffect (const juce::String&) override;
    void moveEffect (const juce::String&, int) override;
    void setBypassed (const juce::String&, bool) override;
    void setUnloaded (const juce::String&, bool) override;
    void setAllBypassed (bool) override;
    void openEditor (const juce::String&) override;
    void reloadEffect (const juce::String&) override;
    bool loadsOnDemand() const override { return false; }
    juce::String loadingEffect() const override;

private:
    std::unique_ptr<juce::AudioIODevice> createDevice();
    bool validFormat() const;
    juce::String microphoneToken() const;
    bool read (const juce::File&);
    void changed (bool success = true);
    void save();
    void loadNext();
    void fail (const juce::String& message, const char* stage);

    AppController& app;
    const juce::File file;
    std::unique_ptr<juce::AudioIODeviceType> type;
    AsioStream stream;
    juce::StringArray driverNames, inputNames, outputNames;
    juce::Array<double> sampleRates;
    juce::Array<int> bufferSizes;
    AsioStream::Format requested;
    int sendDb = 0;
    juce::String selected, destination, activeToken, profileId, version, saveProblem, errorStage;
    bool hasPanel = false, dirty = false, recovered = false, unreadable = false, waitingForFactory = false;
    juce::uint32 lastWrite = 0;
};
