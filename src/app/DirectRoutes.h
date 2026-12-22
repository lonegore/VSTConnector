#pragma once

#include "apo/CaptureHost.h"
#include "app/AppController.h"
#include "app/CaptureSetup.h"
#include "app/Strings.h"
#include "state/DirectDrafts.h"

class DirectRoutes;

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
    const juce::String& sourceProfile() const noexcept { return profileId; }
    bool isExpanded() const noexcept { return expanded; }
    const juce::String& group() const noexcept { return groupId; }
    void unlink();
    void setExpanded (bool shouldBeExpanded);

    /** Only while the microphone is not enabled. */
    void chooseDevice (const Endpoint& endpoint);

    /** Copies a profile. An empty ID only detaches the existing chain from its profile. */
    juce::Result copyProfile (const juce::String& id);

    // The chain
    const EffectRack& chain() const noexcept override { return rack; }
    void addEffect (const juce::PluginDescription&, int index) override;
    void removeEffect (const juce::String& id) override;
    void moveEffect (const juce::String& id, int newIndex) override;
    void setBypassed (const juce::String& id, bool bypassed) override;
    void setAllBypassed (bool bypassed) override;
    void openEditor (const juce::String& id) override;
    void reloadEffect (const juce::String& id) override { loadEffect (id); }
    juce::String loadingEffect() const override;
    juce::Result loadEffect (const juce::String& id);

    // The microphone
    const CaptureSetup::State& setup() const noexcept { return setupState; }
    CaptureHost::Link link() const noexcept { return host.link(); }
    int lostPackets() const noexcept { return host.lostPackets(); }
    juce::String metrics() const;

    /** Another chain comes first for the same device. */
    bool isDuplicate() const noexcept { return duplicate; }
    bool isEnabled() const noexcept { return setupState.enabled && ! duplicate; }

    /** Why Windows does not or will not use the effect. */
    std::optional<Text> setupProblem() const;

    /** Enabling it again would help. */
    bool needsRepair() const noexcept { return isEnabled() && setupState.outdated && setupState.obstacle == CaptureSetup::Obstacle::none; }
    AppController::Status status() const;

private:
    friend class DirectRoutes;

    DirectDraft snapshot() const;
    void edited (bool succeeded = true);
    bool isActive() const noexcept { return host.isProcessing(); }

    DirectRoutes& owner;
    DeviceChoice choice;
    juce::String profileId, groupId;
    bool expanded = true;
    bool duplicate = false;
    CaptureSetup::State setupState;
    CaptureHost host;
    double sampleRate = 0;
    int maximumFrames = 0;
    EffectRack rack { host };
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
    bool uses (const juce::String& id) const;

    struct Summary
    {
        int enabled = 0, inputs = 0, outputs = 0, activePlugins = 0;
        juce::int64 lost = 0;
        double lowestRate = 0, highestRate = 0, longestPacketMs = 0;
        double maxPluginMs = 0, maxTotalMs = 0, maxLoadPercent = 0;
    };
    Summary summary() const;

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
    void setEnabled (const DirectRoute& route, bool shouldBeEnabled);
    bool isChangingSetup() const noexcept { return changingSetup; }

    /** Enables all again that need it, with a single question of Windows. */
    void repair();
    juce::StringArray namesToRepair() const;

    /** Also microphones without a chain or of another user. For the time before the program is deleted. */
    void disableAll();
    juce::StringArray namesEnabled() const;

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

    void timerCallback() override;
    void changed();
    void syncGroup (DirectRoute& source);
    void setSourceProfile (DirectRoute& route, const juce::String& id);
    void addMissingRoutes();
    void reportSetupProblems();
    void changeSetup (const juce::StringArray& ids, const juce::StringArray& names, bool shouldBeEnabled);
    void setupFinished (CaptureSetup::Outcome outcome);
    juce::String nameOf (const CaptureSetup::Microphone& microphone) const;
    void scheduleSave();
    bool write (bool isRetry);
    void scheduleLoading();
    std::function<void()> loadingStep();
    bool loadNext();
    bool captureStates (bool alsoWhileTalking);
    juce::String describe (CaptureSetup::Outcome outcome) const;

    AppController& controller;
    const CaptureSetup setup;
    const juce::String prefix;
    std::vector<std::unique_ptr<DirectRoute>> routes;
    DirectDrafts::Status fileStatus = DirectDrafts::Status::missing;
    bool dirty = false, paused = true;
    juce::String lastSaveError;
    int loadingTicket = 0;
    juce::uint32 lastCaptureMs = 0, lastWriteMs = 0;

    bool changingSetup = false;
    juce::String setupDevices;    // that are being changed
    juce::String reportedProblem; // so that the user hears of it once

    JUCE_DECLARE_WEAK_REFERENCEABLE (DirectRoutes)
    JUCE_DECLARE_NON_COPYABLE (DirectRoutes)
};
