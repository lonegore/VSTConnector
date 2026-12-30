#pragma once

#include "app/AppPaths.h"
#include "app/AudioController.h"
#include "app/CaptureSetup.h"
#include "app/Log.h"
#include "app/StartupEntry.h"
#include "app/UnattendedStart.h"
#include "app/Updates.h"
#include "audio/CableEngine.h"
#include "plugins/PluginScanner.h"
#include "state/ProfileStore.h"
#include "state/ConfigArchive.h"
#include "state/SessionGuard.h"

#include <thread>

class DirectRoutes;
class AsioRoute;
namespace appOutputs { struct Session; }

/** Commands shared by the live chain and the independent device drafts. */
struct ChainController
{
    ChainController() = default;
    virtual ~ChainController() = default;
    virtual const EffectRack& chain() const noexcept = 0;
    virtual void addEffect (const juce::PluginDescription&, int index) = 0;
    virtual void removeEffect (const juce::String& id) = 0;
    virtual void moveEffect (const juce::String& id, int newIndex) = 0;
    virtual void setBypassed (const juce::String& id, bool bypassed) = 0;
    virtual void setUnloaded (const juce::String& id, bool unloaded) = 0;
    virtual void setAllBypassed (bool bypassed) = 0;
    virtual void openEditor (const juce::String& id) = 0;
    virtual void reloadEffect (const juce::String& id) = 0;
    virtual juce::String loadingEffect() const { return {}; }
    virtual bool effectsStopped() const noexcept { return false; }
    virtual bool loadsOnDemand() const { return true; }
    virtual bool hasRemoteHost() const { return false; }
    bool canOpen (const EffectInstance& effect) const
    {
        return ! effect.record.unloaded && (effect.isAvailable() || (loadsOnDemand() && ! effect.record.suspended && effect.problem.isEmpty()));
    }

    JUCE_DECLARE_WEAK_REFERENCEABLE (ChainController)
};

/** The one model behind the window and the tray menu.

    Both call the same commands and are told about every change through the ChangeBroadcaster.
    All members live on the message thread.
*/
class AppController final : public ChainController, public juce::ChangeBroadcaster, private juce::Timer, private juce::AsyncUpdater
{
public:
    enum class Role { local, interfaceOnly, engine };
    struct Options
    {
        AppPaths paths;
        juce::File startupFolder;
        juce::File executable;
        double deviceWaitSeconds = 60.0;
        CaptureSetup::Places captureSetup; // by default no microphone can be enabled
        juce::String capturePrefix = "Local\\VstConnectorTest-";
        EndpointCatalog::Source* devices = nullptr;
        Role role = Role::local;
        juce::File testFolder;
        std::function<std::unique_ptr<WasapiStream::Client> (const juce::String&)> openMeter;
    };

    explicit AppController (Options options);
    ~AppController() override;

    /** Loads the last profile and, if the user has allowed it, starts the processing. */
    void launch();
    std::unique_ptr<ConfigArchive> restoreOnExit;

    // --- Status --------------------------------------------------------------------------------
    /** In rising order of the attention they need. */
    enum class Status
    {
        stopped,
        ready, // a cable-free microphone is enabled and no program uses it
        running,
        muted,
        waiting,
        error
    };

    enum class Page { cable, virtualCable, direct, asio, voice };
    enum class NoticeAction
    {
        none,
        start,
        startAnyway,
        loadPlugins,
        repairMicrophones,
        restartDevice,
        recoverAudio
    };

    /** Each page keeps its own message and pending action. */
    struct Notice
    {
        juce::String text;
        NoticeAction action = NoticeAction::none;
        bool isError = true;
        bool isConfirmation = false; // disappears by itself
        int serial = 0; // changes with every new notice
        DeviceChoice restartTarget;
    };

    /** Of the cable mode. DirectRoutes has its own. */
    Status status() const;
    bool cableActive() const { return audio.isRunning() || startAfterLoading || unattendedStart.isPending(); }
    bool cableInUseByApo() const;
    const std::optional<Notice>& notice (Page page = Page::cable) const noexcept { return notices[static_cast<int> (page)]; }
    void dismissNotice (Page page = Page::cable);
    void reportTemporary (Page page, const juce::String& text, int durationMs, bool success = true);
    void runNoticeAction (Page page = Page::cable);
    void report (const juce::String& text, NoticeAction action = NoticeAction::none, bool isError = true);
    void report (Page page, const juce::String& text, NoticeAction action = NoticeAction::none, bool isError = true, DeviceChoice restartTarget = {});

    /** Tells the user about a file that could not be written, and takes that back later. "problem" is kept by the
        caller. A retry that fails for the same reason says nothing. Returns whether the file is written. */
    bool noteSaved (const juce::Result& result, juce::String& problem, bool isRetry, Page page = Page::cable);
    static constexpr juce::uint32 saveRetryMs = 2000;

    /** The effect being loaded, or empty. */
    juce::String loadingEffect() const override;
    juce::String preparingPlugin() const { return factoryTask ? factoryName : juce::String(); }

    // --- Audio ---------------------------------------------------------------------------------
    /** Started by the user. Asks through a notice if an effect is missing. */
    void start();
    void stop();
    void toggleRunning() { status() == Status::waiting || audio.isRunning() ? stop() : start(); }

    /** Both modes: whatever other programs hear from this one falls silent. */
    void setMuted (bool muted);
    void setListening (bool listening, const juce::String& directInput = {}, Page page = Page::cable);
    void setMonitorLevel (float decibels);
    void setVoice (const juce::String& source, VoiceSpeed::Options value, bool reset = false);
    void chooseVoiceDevice (const Endpoint&);
    void saveVoiceLayout (const juce::String& source, const juce::String& arrangement);
    const AudioEngine& voiceCable() const noexcept { return voiceEngine; }
    float takeVoicePeak() noexcept { return voiceEngine.takePeaks().output; }
    bool isListening() const noexcept { return audio.isListening() || voiceEngine.isMonitorOpen(); }
    void chooseDevice (EndpointDirection direction, const Endpoint& endpoint);
    void chooseMonitor (const Endpoint& endpoint);
    void setBufferFrames (int frames);
    void setChannels (ChannelChoice input, ChannelChoice output);

    const AudioController& audioState() const noexcept { return audio; }
    const EndpointCatalog& endpoints() const noexcept { return endpointCatalog; }
    AudioEngine::Peaks takePeaks() noexcept { return engine.takePeaks(); }
    AudioEngine::Counters counters() const noexcept { return engine.counters(); }
    void resetCounters (bool voice = false) noexcept { (voice ? voiceEngine : engine).resetCounters(); }
    const AudioEngine& audioEngine() const noexcept { return engine; }

    // --- Chain ---------------------------------------------------------------------------------
    const EffectRack& chain() const noexcept override { return rack; }
    void addEffect (const juce::PluginDescription& plugin, int index) override;
    void removeEffect (const juce::String& id) override;
    void moveEffect (const juce::String& id, int newIndex) override;
    void setBypassed (const juce::String& id, bool bypassed) override;
    void setUnloaded (const juce::String& id, bool unloaded) override;
    void setAllBypassed (bool bypassed) override;
    bool loadsOnDemand() const override { return cableDeferred && ! loadingPaused; }
    void openEditor (const juce::String& id) override;
    void reloadEffect (const juce::String& id) override;
    juce::Result loadFromCatalog (EffectRack& target, const juce::String& id) const;

    /** The live chain with the present settings of its plugins. A running chain pauses for that. */
    std::vector<EffectRecord> currentEffects();

    /** The chains that need no cable. */
    DirectRoutes& directRoutes() noexcept { return *direct; }
    AsioRoute& asioRoute() noexcept { return *asio; }

    const CableStore::List& virtualCables() const noexcept { return cables; }
    CableStore::Status cableFileStatus() const noexcept { return cableFile; }
    const CableEngine::Reading* cableReading (const VirtualCable&) const;
    Status virtualCableStatus() const noexcept;
    unsigned missedCableTicks() const noexcept { return cableTiming.skipped; }
    CableEngine::Timing virtualTiming() const noexcept { return cableTiming; }
    CableOptions cableOptions() const noexcept { return tuning; }
    juce::Result setCableOptions (CableOptions);
    bool muteCables (const juce::String& id, bool mute);
    void resetCableCounters (const juce::String& id);
    void retryCableProfile (const juce::String& id);
    bool cableEngineOffline() const noexcept { return cableOffline; }
    bool hasDefaultCable() const noexcept
    {
        return std::any_of (cableReadings.begin(), cableReadings.end(), [] (const auto& r) { return CableEngine::isDefault (r.state); });
    }
    bool needsCables() const noexcept
    {
        return cableFile == CableStore::Status::loaded && std::ranges::any_of (cables, &VirtualCable::enabled);
    }
    bool simulatesCables() const { return options.testFolder != juce::File() || options.role == Role::local; }
    juce::Result saveCables (CableStore::List, juce::String listenId = {}, juce::String renamedId = {});
    const CableStore::Bindings& cableBindings() const { return bindings; }
    unsigned appOutputRevision() const { return outputRevision; }
    bool routeApplication (appOutputs::Session&, const VirtualCable&, bool reset);

    // --- Profiles ------------------------------------------------------------------------------
    const std::vector<ProfileStore::Entry>& profiles() const noexcept { return profileList; }
    const juce::String& activeProfileId() const noexcept { return settings.activeProfileId; }
    const juce::String& activeProfileName() const noexcept { return profileName; }
    juce::String uniqueProfileName (const juce::String& wanted) const { return store.uniqueName (wanted); }
    bool hasUnsavedChanges() const { return structureChanged || rack.hasUncapturedChanges(); }

    void switchProfile (const juce::String& id);
    enum class ProfileUse { cable, library, asio };
    juce::String createProfile (const juce::String& name, std::vector<EffectRecord> effects = {}, ProfileUse use = ProfileUse::cable);
    bool saveApplicationProfile (const juce::String& id, std::vector<EffectRecord> effects);

    /** Saves now instead of in the next pause, and confirms it. */
    void saveProfile();
    void saveProfileAs (const juce::String& name);
    void renameProfile (const juce::String& id, const juce::String& name);
    void deleteProfile (juce::String id);

    // --- Catalogue -----------------------------------------------------------------------------
    const PluginCatalog& catalog() const noexcept { return pluginCatalog; }
    void scan (PluginScanner::Mode mode);
    void rescanFile (const PluginCandidate& file);
    void cancelScan() { scanner.cancel(); }
    bool isScanning() const noexcept { return scanner.isScanning(); }
    PluginScanner::Progress scanProgress() const { return scanner.progress(); }
    void setFolders (std::vector<PluginFolder> folders);

    // --- Settings ------------------------------------------------------------------------------
    const Settings& appSettings() const noexcept { return settings; }
    const AppPaths& paths() const noexcept { return options.paths; }
    void setLanguage (Language language);
    void setStartMinimised (bool enabled);
    void setStartProcessing (bool enabled);
    void setStartWithWindows (bool enabled);
    const StartupEntry& startupEntry() const noexcept { return startup; }
    void setTrayHintShown();
    void setWindowState (const juce::String& state);
    void setPanelArrangement (const juce::String& arrangement);
    void setDirectPanelArrangement (const juce::String& arrangement);
    void setDirectRowOrder (juce::StringArray order);
    void setVirtualCableArrangement (const juce::String& arrangement);
    updates::Worker& updateWorker() { return updater; }
    bool installUpdate (const updates::Result&);

    // --- After an interrupted run --------------------------------------------------------------
    enum class SafeStartChoice
    {
        withoutPlugins,
        withoutSuspect,
        loadAll
    };

    /** Set while the user still has to choose; no plugin is loaded until then. */
    const std::optional<SessionGuard::Interruption>& safeStartOffer() const noexcept { return safeStart; }
    bool pluginsPaused() const noexcept { return loadingPaused; }
    void resolveSafeStart (SafeStartChoice choice);

private:
    friend class DirectRoutes;
    friend class AsioRoute;
    friend class BackgroundAudio;
    bool prepareFactory (const EffectInstance&, std::function<void()> resume);
    void handleAsyncUpdate() override;
    void timerCallback() override;
    void devicesChanged();
    juce::Result startVoiceCable (VoiceSpeed::Options);
    bool wouldFeedBack (const juce::String& input, const juce::String& output) const;
    void serviceVoiceCable();
    void updateCableLoading();
    void scheduleLoading();
    void continueLoading();
    void finishedLoading();
    void discardSpares();
    void checkUnattendedStart();
    void startNow();
    void confirmStart();
    void audioHasFailed (const juce::String& text);
    void saveWhenQuiet();
    void setLoadingPaused (bool paused);
    void watchForCrash (const char* stage, const EffectInstance* effect);

    bool loadProfile (const juce::String& id);

    /** False if a plugin hangs; the previous chain then stays active. */
    bool activate (const Profile& profile);

    /** Writes everything that has changed since the last save. False if that failed. */
    bool flushProfile();
    bool writeProfile (bool isRetry = false);
    void saveSettings (bool isRetry = false);
    void refreshProfiles();
    bool storeProfile (const Profile& profile, Page page = Page::cable);
    void confirmProfileSaved (const juce::String& name, Page page = Page::cable);
    void chainEdited (bool succeeded);
    bool isLoading() const { return ! loadingPaused && ! cableDeferred && rack.nextToLoad() != nullptr; }

    const Options options;
    updates::Worker updater;
    Log log;
    SessionGuard guard;
    juce::String settingsWarning;
    Settings settings;
    ProfileStore store;
    StartupEntry startup;

    EndpointCatalog endpointCatalog;
    AudioEngine engine;
    AudioEngine voiceEngine;
    double voiceStopAfter = 0;
    EffectRack rack { engine };
    AudioController audio;
    UnattendedStart unattendedStart;

    PluginCatalog pluginCatalog;
    PluginScanner scanner;

    juce::String profileName;
    std::vector<ProfileStore::Entry> profileList;
    bool structureChanged = false;
    bool settingsChanged = false;
    juce::String profileProblem, settingsProblem; // why the last attempt to save failed
    juce::uint32 lastSettingsWriteMs = 0;
    bool loadingPaused = false;
    bool cableDeferred = false;
    bool startAfterLoading = false;
    int loadingTicket = 0; // tells an outdated loading step from the current one
    std::function<void()> factoryTask;
    std::thread factoryThread;
    std::vector<std::function<void()>> afterFactory;
    juce::String factoryId, factoryName, factoryPath, readyFactoryPath;
    juce::uint32 lastCaptureMs = 0;
    juce::uint32 lastWriteMs = 0;
    juce::uint32 lastDeviceCheckMs = 0;
    int lastLatency = 0;

    std::optional<Notice> notices[static_cast<int> (Page::voice) + 1];
    int noticeSerial = 0;
    bool audioFailed = false;
    std::optional<SessionGuard::Interruption> safeStart;
    std::unique_ptr<DirectRoutes> direct;
    std::unique_ptr<AsioRoute> asio;
    CableStore::List cables;
    CableStore::Bindings bindings;
    unsigned outputRevision = 0;
    CableStore::Status cableFile = CableStore::Status::missing;
    CableEngine::Readings cableReadings;
    CableEngine::Timing cableTiming;
    CableOptions tuning;
    bool cableOffline = false;

    JUCE_DECLARE_WEAK_REFERENCEABLE (AppController)
    JUCE_DECLARE_NON_COPYABLE (AppController)
};
