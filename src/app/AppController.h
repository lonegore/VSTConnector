#pragma once

#include "app/AppPaths.h"
#include "app/AudioController.h"
#include "app/Log.h"
#include "app/StartupEntry.h"
#include "app/UnattendedStart.h"
#include "app/Updates.h"
#include "plugins/PluginScanner.h"
#include "state/ProfileStore.h"
#include "state/SessionGuard.h"

/** The one model behind the window and the tray menu.

    Both call the same commands and are told about every change through the ChangeBroadcaster.
    All members live on the message thread.
*/
class AppController final : public juce::ChangeBroadcaster, private juce::Timer
{
public:
    struct Options
    {
        AppPaths paths;
        juce::File startupFolder;
        juce::File executable;
        double deviceWaitSeconds = 60.0;
    };

    explicit AppController (Options options);
    ~AppController() override;

    /** Loads the last profile and, if the user has allowed it, starts the processing. */
    void launch();

    // --- Status --------------------------------------------------------------------------------
    enum class Status
    {
        stopped,
        running,
        muted,
        waiting,
        error
    };

    enum class NoticeAction
    {
        none,
        start,
        startAnyway,
        loadPlugins
    };

    /** The last thing the user should know about. */
    struct Notice
    {
        juce::String text;
        NoticeAction action = NoticeAction::none;
        bool isError = true;
        bool isConfirmation = false; // disappears by itself
        int serial = 0; // changes with every new notice
    };

    Status status() const;
    const std::optional<Notice>& notice() const noexcept { return currentNotice; }
    void dismissNotice();
    void runNoticeAction();
    void report (const juce::String& text, NoticeAction action = NoticeAction::none, bool isError = true);

    /** The effect being loaded, or empty. */
    juce::String loadingEffect() const;

    // --- Audio ---------------------------------------------------------------------------------
    /** Started by the user. Asks through a notice if an effect is missing. */
    void start();
    void stop();
    void toggleRunning() { status() == Status::waiting || audio.isRunning() ? stop() : start(); }
    void setMuted (bool muted);
    void setListening (bool listening);
    void setMonitorLevel (float decibels);
    void chooseDevice (EndpointDirection direction, const Endpoint& endpoint);
    void chooseMonitor (const Endpoint& endpoint);
    void setBufferFrames (int frames);
    void setChannels (ChannelChoice input, ChannelChoice output);

    const AudioController& audioState() const noexcept { return audio; }
    const EndpointCatalog& endpoints() const noexcept { return endpointCatalog; }
    AudioEngine::Peaks takePeaks() noexcept { return engine.takePeaks(); }
    AudioEngine::Counters counters() const noexcept { return engine.counters(); }
    const AudioEngine& audioEngine() const noexcept { return engine; }

    // --- Chain ---------------------------------------------------------------------------------
    const EffectRack& chain() const noexcept { return rack; }
    void addEffect (const juce::PluginDescription& plugin, int index);
    void removeEffect (const juce::String& id);
    void moveEffect (const juce::String& id, int newIndex);
    void setBypassed (const juce::String& id, bool bypassed);
    void setAllBypassed (bool bypassed);
    void openEditor (const juce::String& id) { rack.openEditor (id); }
    void reloadEffect (const juce::String& id);

    // --- Profiles ------------------------------------------------------------------------------
    const std::vector<ProfileStore::Entry>& profiles() const noexcept { return profileList; }
    const juce::String& activeProfileId() const noexcept { return settings.activeProfileId; }
    const juce::String& activeProfileName() const noexcept { return profileName; }
    juce::String uniqueProfileName (const juce::String& wanted) const { return store.uniqueName (wanted); }
    bool hasUnsavedChanges() const { return structureChanged || rack.hasUncapturedChanges(); }

    void switchProfile (const juce::String& id);
    void createProfile (const juce::String& name, std::vector<EffectRecord> effects = {});

    /** Saves now instead of in the next pause, and confirms it. */
    void saveProfile();
    void saveProfileAs (const juce::String& name);
    void renameProfile (const juce::String& name);
    void deleteActiveProfile();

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
    void resolveSafeStart (SafeStartChoice choice);

private:
    void timerCallback() override;
    void devicesChanged();
    void scheduleLoading();
    void continueLoading();
    void finishedLoading();
    void discardSpares();
    void checkUnattendedStart();
    void startNow();
    void confirmStart();
    void audioHasFailed (const juce::String& text);
    void saveWhenQuiet();

    bool loadProfile (const juce::String& id);

    /** False if a plugin hangs; the previous chain then stays active. */
    bool activate (const Profile& profile);

    /** Writes everything that has changed since the last save. False if that failed. */
    bool flushProfile();
    bool writeProfile();
    void saveSettings();
    void refreshProfiles();
    void chainEdited (bool succeeded);
    bool isLoading() const { return ! loadingPaused && rack.nextToLoad() != nullptr; }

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
    EffectRack rack { engine };
    AudioController audio;
    UnattendedStart unattendedStart;

    PluginCatalog pluginCatalog;
    PluginScanner scanner;

    juce::String profileName;
    std::vector<ProfileStore::Entry> profileList;
    bool structureChanged = false;
    bool settingsChanged = false;
    bool loadingPaused = false;
    bool startAfterLoading = false;
    int loadingTicket = 0; // tells an outdated loading step from the current one
    juce::uint32 lastCaptureMs = 0;
    juce::uint32 lastWriteMs = 0;
    juce::uint32 lastDeviceCheckMs = 0;
    int lastLatency = 0;

    std::optional<Notice> currentNotice;
    int noticeSerial = 0;
    bool audioFailed = false;
    std::optional<SessionGuard::Interruption> safeStart;

    JUCE_DECLARE_WEAK_REFERENCEABLE (AppController)
    JUCE_DECLARE_NON_COPYABLE (AppController)
};
