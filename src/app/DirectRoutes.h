#pragma once

#include "apo/CaptureHost.h"
#include "app/AppController.h"
#include "app/CaptureSetup.h"
#include "app/Strings.h"
#include "state/DirectDrafts.h"

class DirectRoutes;
class BackgroundAudio;

/** One device with a chain of its own. A microphone that the user has enabled is processed whenever the program runs,
    whether its page or any window is visible or not. */
class DirectRoute final : public ChainController
{
public:
    DirectRoute (DirectRoutes& owner, EndpointDirection direction, DeviceChoice device);
    DirectRoute (DirectRoutes& owner, DirectDraft&& saved);
    ~DirectRoute() override;

    const EndpointDirection direction;
    const DeviceChoice& device() const noexcept { return choice; }
    const DeviceChoice& liveDevice() const noexcept { return followsCable() ? replacement : choice; }
    bool followsCable() const noexcept { return replacement.isSet(); }
    bool needsRebind() const noexcept { return alternate && ! followsCable(); }
    const juce::String& sourceProfile() const noexcept { return profileId; }
    bool isExpanded() const noexcept { return expanded; }
    const juce::String& group() const noexcept { return groupId; }
    void unlink();
    void setExpanded (bool shouldBeExpanded);

    /** A draft can be reassigned directly. Installed devices require a confirmed move. */
    void chooseDevice (const Endpoint& endpoint);
    bool canMoveApo() const;
    bool checkMoveTarget (const Endpoint&) const;
    void moveApo (const Endpoint&);

    /** Copies a profile. An empty ID only detaches the existing chain from its profile. */
    juce::Result copyProfile (const juce::String& id);

    // The chain
    const EffectRack& chain() const noexcept override { return rack; }
    void addEffect (const juce::PluginDescription&, int index) override;
    void removeEffect (const juce::String& id) override;
    void moveEffect (const juce::String& id, int newIndex) override;
    void setBypassed (const juce::String& id, bool bypassed) override;
    void setUnloaded (const juce::String& id, bool unloaded) override;
    void setAllBypassed (bool bypassed) override;
    void openEditor (const juce::String& id) override;
    void reloadEffect (const juce::String& id) override { loadEffect (id); }
    juce::String loadingEffect() const override;
    juce::Result loadEffect (const juce::String& id);

    // The microphone
    const CaptureSetup::State& setup() const noexcept { return setupState; }
    CaptureHost::Link link() const noexcept;
    const juce::String& mixToken() const { return isActive() ? host.mixToken() : remoteMix; }
    int lostPackets() const noexcept;
    float outputPeak() noexcept;
    VoiceSpeed::Status voiceStatus() const noexcept { return isActive() ? host.voiceSpeed().status() : remote.voice; }
    juce::String metrics() const;
    double workerCpu() const noexcept { return remote.cpu; }
    ProcessorUsage hostUsage() const noexcept { return remote.usage; }

    /** Another chain comes first for the same device. */
    bool isDuplicate() const noexcept { return duplicate; }
    bool isEnabled() const noexcept { return setupState.enabled && ! duplicate; }
    /** Independent of APO installation, linked chains and the master switch. */
    bool areEffectsOn() const noexcept { return effectsOn; }
    bool effectsStopped() const noexcept override;
    void setEffectsOn (bool on);

    /** Why Windows does not or will not use the effect. */
    juce::String setupProblem() const;

    /** Enabling it again would help. */
    bool needsRepair() const noexcept { return isEnabled() && setupState.outdated && setupState.obstacle == CaptureSetup::Obstacle::none; }
    AppController::Status status() const;

private:
    friend class DirectRoutes;
    friend class BackgroundAudio;

    DirectDraft snapshot() const;
    void finishMove();
    void edited (bool succeeded = true);
    bool isActive() const noexcept { return host.isProcessing(); }

    DirectRoutes& owner;
    DeviceChoice choice, moveTarget;
    DeviceChoice replacement;
    bool alternate = false;
    juce::String profileId, groupId;
    bool expanded = true;
    bool effectsOn = true;
    bool duplicate = false;
    CaptureSetup::State setupState;
    CaptureHost host;
    UsageSampler workerSampler;
    double sampleRate = 0;
    int maximumFrames = 0;
    EffectRack rack { host };
    struct Statistics
    {
        CaptureHost::Link link {};
        int frames = 0, lost = 0, latency = 0, active = 0;
        double load = 0;
        bool preparing = false;
        float peak = 0;
        juce::uint32 peakTime = 0;
        bool receiving = false;
        VoiceSpeed::Status voice;
        bool fromCable = false;
        double cpu = -1;
        ProcessorUsage usage;
        int bufferedFrames (int maximum) const noexcept { return fromCable ? 2 * maximum : maximum; }
    };
    Statistics statistics() const;
    Statistics remote;
    juce::String remoteLoading, remoteMix;
};

/** All cable-free chains: keeps them in their file, loads the plugins of the enabled ones and lets the user enable them. */
class DirectRoutes final : private juce::Timer
{
public:
    DirectRoutes (AppController& controller, CaptureSetup::Places places, juce::String sessionPrefix);
    ~DirectRoutes() override;

    std::function<void()> onChange;
    std::function<void (const char* stage, const EffectInstance*)> onRiskyStage;

    /** Loads the file. No plugin is loaded while paused. */
    void open (bool paused);
    void setPaused (bool shouldBePaused);
    bool hasEnabled() const;
    bool hasDevices() const;
    bool canToggleEffects() const { return ! paused && ! changingSetup && hasDevices(); }
    bool areEffectsStopped() const noexcept { return effectsStopped; }
    juce::String loadingEffect() const;
    void setEffectsStopped (bool stopped);
    bool stopBackground();
    bool stopForExit (bool stopCables);
    bool uses (const juce::String& id) const;
    const Endpoint* monitorInput (const juce::String& preferredId) const;

    struct Summary
    {
        int enabled = 0, inputs = 0, outputs = 0, activePlugins = 0;
        juce::int64 lost = 0;
        double lowestRate = 0, highestRate = 0, longestPacketMs = 0;
        double maxPluginMs = 0, maxTotalMs = 0, maxLoadPercent = 0;
    };
    Summary summary() const;
    void resetDropouts();
    void showMeters (bool visible);
    void updateMeterInput (const DirectRoute* selected);

    /** The one that needs the most attention. */
    AppController::Status status() const;

    /** Follows the settings. A muted microphone is silent even while no plugin may be loaded. */
    void applyMute();

    /** Leaves out an effect that may have ended the previous run. Written at once. */
    void suspendEffect (const juce::String& id);

    /** False if a plugin hangs. */
    bool stop();

    const std::vector<std::unique_ptr<DirectRoute>>& all() const noexcept { return routes; }
    DirectRoute& add (EndpointDirection direction, DeviceChoice device = {});
    DirectRoute& linkDevice (DirectRoute& source);
    bool appendDrafts (std::vector<DirectDraft> drafts);
    void remove (const DirectRoute& route);
    bool move (int from, int to);

    /** A device has appeared or gone. */
    void refresh();

    /** Asks Windows to use or to leave out the effect. Takes a few seconds; the result is reported. */
    void changeDevice (const DirectRoute& route, CaptureSetup::Action);
    bool isChangingSetup() const noexcept { return changingSetup; }
    bool canCheckAudio() const;
    void checkAudio (bool manual, const juce::StringArray& disconnected = {});
    void recoverAudio (int noticeSerial);

    /** Enables all again that need it, with a single question of Windows. */
    void repair();
    juce::StringArray namesToRepair() const;

    /** Also microphones without a chain or of another user. For the time before the program is deleted. */
    void disableAll();
    juce::StringArray namesEnabled() const;
    juce::String apoBuild() const { return setup.installedBuild(); }

    /** Asks the plugins for their settings and writes the file. A running chain pauses for that. False if that failed. */
    bool save();
    void saveProfile (DirectRoute& route, const juce::String& newName = {});
    void forgetProfile (const juce::String& id);

    /** Called often. Saves in a pause in speech, and repeats what has failed. */
    void saveWhenQuiet();

    enum class FileState { fresh, ready, recovered, unreadable, saveFailed };
    FileState fileState() const noexcept;
    const juce::String& saveError() const noexcept { return lastSaveError; }

private:
    friend class DirectRoute;
    friend class AppController;
    friend class BackgroundAudio;

    void timerCallback() override;
    void closeMeterInput();
    bool setVoice (const juce::String&, VoiceSpeed::Options, bool reset);
    void changed();
    void syncGroup (DirectRoute& source);
    void setSourceProfile (DirectRoute& route, const juce::String& id);
    void addMissingRoutes();
    void reportSetupProblems();
    void changeSetup (const juce::StringArray& ids, const juce::StringArray& names, CaptureSetup::Action, DirectRoute* moving = nullptr);
    void setupFinished (CaptureSetup::Outcome outcome, DeviceChoice target, CaptureSetup::Action);
    juce::String nameOf (const CaptureSetup::Microphone& microphone) const;
    void scheduleSave();
    juce::Result saveDrafts() const;
    bool write (bool isRetry);
    void scheduleLoading();
    std::function<void()> loadingStep();
    bool loadNext();
    bool captureStates (bool alsoWhileTalking);

    AppController& controller;
    const CaptureSetup setup;
    const juce::String prefix;
    std::vector<std::unique_ptr<DirectRoute>> routes;
    std::unique_ptr<BackgroundAudio> background;
    std::unique_ptr<WasapiStream::Client> meterClient;
    juce::String meterId;
    bool metersVisible = false;
    bool meterStarted = false;
    DirectDrafts::Status fileStatus = DirectDrafts::Status::missing;
    bool dirty = false, paused = true, effectsStopped = false, cablesOnly = false;
    juce::String lastSaveError;
    int loadingTicket = 0;
    size_t nextRoute = 0;
    juce::uint32 lastCaptureMs = 0, lastWriteMs = 0;

    bool changingSetup = false;
    bool checkingAudio = false;
    int checkGeneration = 0;
    juce::String reportedProblem; // so that the user hears of it once

    JUCE_DECLARE_WEAK_REFERENCEABLE (DirectRoutes)
    JUCE_DECLARE_NON_COPYABLE (DirectRoutes)
};
