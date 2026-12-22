#include "app/AppController.h"

#include "app/Strings.h"
#include "state/LightHostImport.h"

#include <algorithm>

#include <windows.h>

namespace
{

constexpr int pollIntervalMs = 250;
constexpr int confirmationMs = 3000;
constexpr int loadingPauseMs = 20; // lets the window paint between two plugins
constexpr auto quietSecondsBeforeCapture = 0.7;
constexpr juce::uint32 captureIntervalMs = 5000;
constexpr juce::uint32 writeIntervalMs = 1000;
constexpr juce::uint32 deviceCheckIntervalMs = 1000;

Settings loadSettings (const juce::File& file, juce::String& warning)
{
    auto settings = Settings::load (file, warning);
    setCurrentLanguage (settings.language);
    return settings;
}

juce::String joined (const std::vector<juce::String>& names)
{
    juce::StringArray list;

    for (const auto& name : names)
        list.add (name);

    return list.joinIntoString (", ");
}

double nowSeconds()
{
    return juce::Time::getMillisecondCounterHiRes() * 0.001;
}

} // namespace

AppController::AppController (Options appOptions)
    : options (std::move (appOptions)), log (options.paths.log()), guard (options.paths.session()),
      settings (loadSettings (options.paths.settings(), settingsWarning)), store (options.paths.profiles()),
      startup (options.startupFolder, options.executable), audio (settings, engine, endpointCatalog, rack),
      unattendedStart (options.deviceWaitSeconds), pluginCatalog (PluginCatalog::load (options.paths.catalog())),
      scanner (options.executable)
{
    endpointCatalog.onChange = [this] { devicesChanged(); };

    rack.onEditorClosed = [this]
    {
        flushProfile();
        sendChangeMessage();
    };
    rack.onRiskyStage = [this] (const char* stage, const EffectInstance* effect)
    {
        if (effect != nullptr)
            guard.enter (stage, effect->record.id, effect->record.plugin.name);
        else
            guard.settled();
    };

    scanner.onProgress = [this]
    {
        pluginCatalog = scanner.catalogSoFar();
        sendChangeMessage();
    };
    scanner.onFinished = [this] (PluginCatalog result)
    {
        pluginCatalog = std::move (result);

        if (const auto saved = pluginCatalog.save (options.paths.catalog()); saved.failed())
            report (tr (Text::saveFailed, { saved.getErrorMessage() }));

        sendChangeMessage();
    };

    if (settingsWarning.isNotEmpty())
        report (settingsWarning);
}

AppController::~AppController()
{
    stopTimer();
    ++loadingTicket;
    const auto hasStopped = audio.stop();
    flushProfile();

    if (settingsChanged)
        saveSettings();

    if (! hasStopped)
    {
        // The audio thread is caught inside a plugin and can never be joined. The session stays
        // marked as interrupted, so the next start offers to leave plugins out.
        log.write ("A plugin does not return; ending the process");
        TerminateProcess (GetCurrentProcess(), 1);
    }

    rack.setRecords ({});
    guard.finishedCleanly();
    log.write ("Exit");
}

void AppController::launch()
{
    log.write ("Start " + juce::String (VSTC_VERSION));
    refreshProfiles();

    if (settings.activeProfileId.isNotEmpty() && ! loadProfile (settings.activeProfileId))
        settings.activeProfileId.clear();

    if (guard.previousInterruption().has_value() && rack.size() > 0)
    {
        safeStart = guard.previousInterruption();
        loadingPaused = true;
        log.write ("The previous run was interrupted: " + safeStart->stage + " " + safeStart->effectName);
    }
    else
    {
        guard.settled();
    }

    if (settings.startProcessing)
    {
        if (safeStart.has_value())
            report (tr (Text::startAfterCrash));
        else if (settings.confirmedStart != settings.startSignature())
            report (tr (Text::startNotConfirmed), NoticeAction::none, false);
        else
        {
            unattendedStart.begin (nowSeconds());
            log.write ("Waiting for the chain and the devices");
        }
    }

    startTimer (pollIntervalMs);
    sendChangeMessage();
}

// --- Status ------------------------------------------------------------------------------------

AppController::Status AppController::status() const
{
    if (audio.isRunning())
        return settings.muted ? Status::muted : Status::running;

    if (unattendedStart.isPending() || startAfterLoading)
        return Status::waiting;

    return audioFailed ? Status::error : Status::stopped;
}

void AppController::report (const juce::String& text, NoticeAction action, bool isError)
{
    log.write (text);
    currentNotice = Notice { text, action, isError, false, ++noticeSerial };
    sendChangeMessage();
}

void AppController::dismissNotice()
{
    currentNotice.reset();
    audioFailed = false;
    sendChangeMessage();
}

void AppController::runNoticeAction()
{
    if (! currentNotice.has_value())
        return;

    const auto action = currentNotice->action;
    dismissNotice();

    switch (action)
    {
        case NoticeAction::none:        break;
        case NoticeAction::start:       start(); break;
        case NoticeAction::startAnyway: startNow(); break;
        case NoticeAction::loadPlugins:
            loadingPaused = false;
            scheduleLoading();
            break;
    }
}

juce::String AppController::loadingEffect() const
{
    return isLoading() ? rack.nextToLoad()->record.plugin.name : juce::String();
}

// --- Audio -------------------------------------------------------------------------------------

void AppController::start()
{
    unattendedStart.cancel();

    if (isLoading())
    {
        startAfterLoading = true;
        sendChangeMessage();
        return;
    }

    if (const auto missing = rack.namesNotLoaded(); ! missing.empty())
    {
        report (tr (Text::incompleteChainText, { joined (missing) }), NoticeAction::startAnyway, false);
        return;
    }

    startNow();
}

void AppController::startNow()
{
    startAfterLoading = false;
    audio.refreshRoute();

    if (const auto result = audio.start(); result.failed())
    {
        audioHasFailed (result.getErrorMessage());
        return;
    }

    currentNotice.reset();
    audioFailed = false;
    log.write ("Processing started: " + formatRate (engine.sampleRateHz()) + ", " + juce::String (engine.blockFrames()));
    confirmStart();
    sendChangeMessage();
}

void AppController::confirmStart()
{
    if (rack.namesNotLoaded().empty() && settings.confirmedStart != settings.startSignature())
    {
        settings.confirmedStart = settings.startSignature();
        saveSettings();
    }
}

void AppController::stop()
{
    unattendedStart.cancel();
    startAfterLoading = false;
    audioFailed = false;

    if (audio.isRunning())
    {
        if (! audio.stop())
        {
            report (tr (Text::pluginStuck));
            return;
        }

        log.write ("Processing stopped");
    }

    flushProfile();
    sendChangeMessage();
}

void AppController::audioHasFailed (const juce::String& text)
{
    audioFailed = true;
    settings.confirmedStart.clear();
    saveSettings();
    report (text);
}

void AppController::setMuted (bool muted)
{
    audio.setMuted (muted);
    saveSettings();
    sendChangeMessage();
}

void AppController::setListening (bool listening)
{
    if (! listening)
        audio.stopListening();
    else if (const auto result = audio.startListening(); result.failed())
        report (result.getErrorMessage());

    sendChangeMessage();
}

void AppController::setMonitorLevel (float decibels)
{
    // A slider sends many values; the timer writes the last one.
    audio.setMonitorLevel (decibels);
    settingsChanged = true;
}

void AppController::chooseDevice (EndpointDirection direction, const Endpoint& endpoint)
{
    if (const auto result = direction == EndpointDirection::capture ? audio.chooseInput (endpoint) : audio.chooseOutput (endpoint);
        result.failed())
        report (result.getErrorMessage());

    unattendedStart.cancel();
    saveSettings();
    sendChangeMessage();
}

void AppController::chooseMonitor (const Endpoint& endpoint)
{
    audio.chooseMonitor (endpoint);
    saveSettings();
    sendChangeMessage();
}

void AppController::setBufferFrames (int frames)
{
    if (const auto result = audio.setBufferFrames (frames); result.failed())
        report (result.getErrorMessage());
    else if (audio.isRunning())
        confirmStart();

    saveSettings();
    sendChangeMessage();
}

void AppController::setChannels (ChannelChoice input, ChannelChoice output)
{
    if (const auto result = audio.setChannels (input, output); result.failed())
        report (result.getErrorMessage());
    else if (audio.isRunning())
        confirmStart();

    saveSettings();
    sendChangeMessage();
}

void AppController::devicesChanged()
{
    audio.refreshRoute();

    if (audioFailed && audio.devicesAreReady())
    {
        audioFailed = false;
        report (tr (Text::deviceReturned), NoticeAction::start, false);
    }

    checkUnattendedStart();
    sendChangeMessage();
}

void AppController::checkUnattendedStart()
{
    using Decision = UnattendedStart::Decision;

    switch (unattendedStart.check (nowSeconds(), { isLoading(), rack.namesNotLoaded().empty(), audio.devicesAreReady() }))
    {
        case Decision::nothing:
        case Decision::wait:
            return;

        case Decision::start:
            startNow();
            return;

        case Decision::giveUpDevices:
            report (tr (Text::waitExpired, { audio.missingDevices() }), NoticeAction::start);
            return;

        case Decision::giveUpIncomplete:
            report (tr (Text::startIncomplete) + " " + joined (rack.namesNotLoaded()));
            return;
    }
}

void AppController::timerCallback()
{
    const auto problems = audio.collectProblems();

    if (problems.main.failed())
    {
        const auto missing = audio.missingDevices();
        audioHasFailed (missing.isEmpty() ? problems.main.getErrorMessage() : tr (Text::deviceGone, { missing }));
    }

    if (problems.monitor.failed())
        report (tr (Text::monitorGone, { problems.monitor.getErrorMessage() }));

    const auto now = juce::Time::getMillisecondCounter();

    if (unattendedStart.isPending() && now - lastDeviceCheckMs >= deviceCheckIntervalMs)
    {
        lastDeviceCheckMs = now;

        if (! audio.devicesAreReady())
        {
            endpointCatalog.refresh();
            audio.refreshRoute();
        }

        checkUnattendedStart();
    }

    if (const auto latency = rack.latencySamples(); latency != lastLatency)
    {
        lastLatency = latency;
        sendChangeMessage();
    }

    if (settingsChanged)
        saveSettings();

    saveWhenQuiet();
}

// --- Chain -------------------------------------------------------------------------------------

void AppController::chainEdited (bool succeeded)
{
    if (! succeeded)
    {
        report (tr (Text::pluginStuck));
        return;
    }

    if (settings.activeProfileId.isEmpty())
    {
        settings.activeProfileId = Profile().id;
        profileName = store.uniqueName (tr (Text::defaultProfileName));
        saveSettings();
    }

    structureChanged = true;
    sendChangeMessage();
}

void AppController::addEffect (const juce::PluginDescription& plugin, int index)
{
    juce::String error;

    if (rack.insert (plugin, index, error))
        chainEdited (true);
    else
        report (tr (Text::pluginLoadFailed, { plugin.name, error }));
}

void AppController::removeEffect (const juce::String& id)
{
    chainEdited (rack.remove (id));
}

void AppController::moveEffect (const juce::String& id, int newIndex)
{
    chainEdited (rack.move (id, newIndex));
}

void AppController::setBypassed (const juce::String& id, bool bypassed)
{
    chainEdited (rack.setBypassed (id, bypassed));
}

void AppController::setAllBypassed (bool bypassed)
{
    if (! rack.setAllBypassed (bypassed))
        report (tr (Text::pluginStuck));

    sendChangeMessage();
}

void AppController::reloadEffect (const juce::String& id)
{
    const auto index = rack.indexOf (id);

    if (index < 0)
        return;

    const auto& effect = rack[index];
    const auto original = effect.record.plugin;

    // An imported profile can name any file. Only what a scan has found may be loaded.
    const auto match = lighthost::match ({ .original = original }, pluginCatalog);
    const auto isInstalled = ! match.candidates.empty()
                          && (match.status == lighthost::MatchStatus::found
                              || match.candidates.front().fileOrIdentifier.equalsIgnoreCase (original.fileOrIdentifier));

    if (isInstalled)
        rack.reload (id, match.candidates.front());

    if (! effect.isLoaded())
        report (tr (Text::pluginLoadFailed, { original.name, isInstalled ? effect.problem : tr (Text::pluginNotScanned) }));

    chainEdited (true);
}

void AppController::scheduleLoading()
{
    juce::Timer::callAfterDelay (loadingPauseMs, [self = juce::WeakReference<AppController> (this), ticket = ++loadingTicket]
    {
        if (self != nullptr && self->loadingTicket == ticket)
            self->continueLoading();
    });
    sendChangeMessage();
}

void AppController::continueLoading()
{
    if (loadingPaused)
        return;

    if (rack.nextToLoad() == nullptr)
    {
        finishedLoading();
        return;
    }

    // Plugins taken over from the previous profile need no pause between them.
    while (rack.nextIsSpare())
        rack.loadNext();

    if (rack.nextToLoad() != nullptr)
        rack.loadNext();

    scheduleLoading();
}

void AppController::discardSpares()
{
    juce::Timer::callAfterDelay (loadingPauseMs, [self = juce::WeakReference<AppController> (this)]
    {
        // While another profile is loading it may still need them.
        if (self != nullptr && ! self->isLoading() && self->rack.discardSpare())
            self->discardSpares();
    });
}

void AppController::finishedLoading()
{
    discardSpares();
    const auto missing = rack.namesNotLoaded();
    std::vector<juce::String> failed;
    juce::String reason;

    for (int index = 0; index < rack.size(); ++index)
        if (rack[index].problem.isNotEmpty())
        {
            failed.push_back (rack[index].record.plugin.name);
            reason = rack[index].problem;
            log.write (failed.back() + ": " + reason);
        }

    if (failed.size() == 1)
        report (tr (Text::pluginLoadFailed, { failed.front(), reason }));
    else if (! failed.empty())
        report (tr (Text::effectsNotLoaded, { joined (failed) }));

    if (audio.isRunning() && ! missing.empty())
    {
        if (! audio.stop())
        {
            report (tr (Text::pluginStuck));
            return; // still held, so an incomplete chain is not heard
        }

        report (tr (Text::incompleteChainText, { joined (missing) }), NoticeAction::startAnyway, false);
    }

    audio.setHeld (false);

    if (audio.isRunning())
        confirmStart();
    else if (std::exchange (startAfterLoading, false))
        start();

    checkUnattendedStart();
    sendChangeMessage();
}

// --- Profiles ----------------------------------------------------------------------------------

void AppController::saveWhenQuiet()
{
    const auto now = juce::Time::getMillisecondCounter();
    const auto isGoodMoment = ! audio.isRunning() || settings.muted || engine.quietSeconds() > quietSecondsBeforeCapture;

    if (rack.hasUncapturedChanges() && isGoodMoment && now - lastCaptureMs > captureIntervalMs)
    {
        lastCaptureMs = now;
        flushProfile();
        sendChangeMessage();
    }
    else if (structureChanged && now - lastWriteMs > writeIntervalMs)
    {
        // Order and bypass are known without asking the plugins.
        writeProfile();
        sendChangeMessage();
    }
}

bool AppController::flushProfile()
{
    if (settings.activeProfileId.isEmpty())
        return true;

    if (rack.hasUncapturedChanges() && rack.captureStates())
        structureChanged = true;

    return ! structureChanged || writeProfile();
}

bool AppController::writeProfile()
{
    lastWriteMs = juce::Time::getMillisecondCounter();

    if (const auto result = store.save ({ settings.activeProfileId, profileName, rack.records() }); result.failed())
    {
        report (tr (Text::saveFailed, { result.getErrorMessage() }));
        return false;
    }

    structureChanged = false;

    // Reading the list opens every profile, so only a new name is a reason for it.
    if (std::none_of (profileList.begin(), profileList.end(), [this] (const auto& entry)
                      { return entry.id == settings.activeProfileId && entry.name == profileName; }))
        refreshProfiles();

    return true;
}

void AppController::refreshProfiles()
{
    profileList = store.list();
}

bool AppController::loadProfile (const juce::String& id)
{
    Profile profile;
    juce::String warning;

    if (const auto result = store.load (id, profile, warning); result.failed())
    {
        report (result.getErrorMessage());
        return false;
    }

    if (! activate (profile))
        return false;

    if (warning.isNotEmpty())
        report (warning);

    return true;
}

bool AppController::activate (const Profile& profile)
{
    // The outputs stay silent until the new chain is complete.
    audio.setHeld (true);

    if (! rack.setRecords (profile.effects))
    {
        audio.setHeld (false);
        report (tr (Text::pluginStuck));
        return false;
    }

    rack.setAllBypassed (false);
    settings.activeProfileId = profile.id;
    profileName = profile.name;
    structureChanged = false;
    loadingPaused = false;
    safeStart.reset();
    saveSettings();
    scheduleLoading();
    return true;
}

void AppController::switchProfile (const juce::String& id)
{
    if (id != settings.activeProfileId && flushProfile())
    {
        unattendedStart.cancel();
        loadProfile (id);
    }

    sendChangeMessage();
}

void AppController::createProfile (const juce::String& name, std::vector<EffectRecord> effects)
{
    if (! flushProfile())
        return;

    // Imported settings have to be checked by the user before anyone hears them.
    if (! effects.empty())
    {
        stop();

        if (audio.isRunning())
            return;
    }

    Profile profile;
    profile.name = store.uniqueName (name);
    profile.effects = std::move (effects);

    if (const auto result = store.save (profile); result.failed())
    {
        report (tr (Text::saveFailed, { result.getErrorMessage() }));
        return;
    }

    activate (profile);
    refreshProfiles();
}

void AppController::saveProfile()
{
    if (settings.activeProfileId.isEmpty())
        return;

    rack.markAllChanged();
    structureChanged = true;

    if (! flushProfile())
        return; // the reason has been reported

    // The confirmation goes away by itself and gives way to a question that is still open.
    const auto previous = currentNotice;
    report (tr (Text::profileSaved, { profileName }), NoticeAction::none, false);
    currentNotice->isConfirmation = true;
    juce::Timer::callAfterDelay (confirmationMs, [self = juce::WeakReference<AppController> (this), previous, serial = noticeSerial]
    {
        if (self == nullptr || ! self->currentNotice.has_value() || self->currentNotice->serial != serial)
            return;

        self->currentNotice = previous.has_value() && previous->action != NoticeAction::none ? previous : std::nullopt;
        self->sendChangeMessage();
    });
}

void AppController::saveProfileAs (const juce::String& name)
{
    if (! flushProfile())
        return;

    settings.activeProfileId = Profile().id;
    profileName = store.uniqueName (name);
    structureChanged = true;
    flushProfile();
    saveSettings();
    sendChangeMessage();
}

void AppController::renameProfile (const juce::String& name)
{
    // Its own name is not taken, also when only the case changes.
    profileName = name.equalsIgnoreCase (profileName) ? name : store.uniqueName (name);
    chainEdited (true);
    flushProfile();
}

void AppController::deleteActiveProfile()
{
    stop();

    if (audio.isRunning())
        return;

    if (const auto result = store.remove (settings.activeProfileId); result.failed())
    {
        report (result.getErrorMessage());
        return;
    }

    refreshProfiles();

    if (profileList.empty() || ! loadProfile (profileList.front().id))
        activate ({ {}, {}, {} });

    sendChangeMessage();
}

void AppController::resolveSafeStart (SafeStartChoice choice)
{
    if (! safeStart.has_value())
        return;

    const auto suspect = safeStart->effectId;
    safeStart.reset();
    currentNotice.reset();

    if (choice == SafeStartChoice::withoutPlugins)
    {
        report (tr (Text::safeStartNotice), NoticeAction::loadPlugins, false);
        return;
    }

    if (choice == SafeStartChoice::withoutSuspect)
    {
        rack.suspend (suspect);
        chainEdited (true);
    }

    loadingPaused = false;
    scheduleLoading();
}

// --- Catalogue ---------------------------------------------------------------------------------

void AppController::scan (PluginScanner::Mode mode)
{
    scanner.start (pluginCatalog, settings.folders, mode);
    sendChangeMessage();
}

void AppController::rescanFile (const PluginCandidate& file)
{
    scanner.startSingle (pluginCatalog, file);
    sendChangeMessage();
}

void AppController::setFolders (std::vector<PluginFolder> folders)
{
    settings.folders = std::move (folders);
    saveSettings();
    sendChangeMessage();
}

// --- Settings ----------------------------------------------------------------------------------

bool AppController::installUpdate (const updates::Result& result)
{
    if (isScanning() || isLoading())
        return false;
    rack.markAllChanged();
    if (! flushProfile() || hasUnsavedChanges() || settings.save (options.paths.settings()).failed())
        return false;

    const auto testFolder = options.paths.root == AppPaths::forCurrentUser().root ? juce::File() : options.paths.root.getParentDirectory();
    return updates::install (result, options.executable, testFolder);
}

void AppController::saveSettings()
{
    settingsChanged = false;

    if (const auto result = settings.save (options.paths.settings()); result.failed())
        report (tr (Text::saveFailed, { result.getErrorMessage() }));
}

void AppController::setLanguage (Language language)
{
    settings.language = language;
    setCurrentLanguage (language);
    saveSettings();
    sendChangeMessage();
}

void AppController::setStartMinimised (bool enabled)
{
    settings.startMinimised = enabled;
    saveSettings();
    sendChangeMessage();
}

void AppController::setStartProcessing (bool enabled)
{
    settings.startProcessing = enabled;
    saveSettings();
    sendChangeMessage();
}

void AppController::setStartWithWindows (bool enabled)
{
    if (const auto result = startup.setEnabled (enabled); result.failed())
        report (result.getErrorMessage());

    sendChangeMessage();
}

void AppController::setTrayHintShown()
{
    settings.trayHintShown = true;
    saveSettings();
}

void AppController::setWindowState (const juce::String& state)
{
    settings.windowState = state;
    saveSettings();
}

void AppController::setPanelArrangement (const juce::String& arrangement)
{
    settings.panelArrangement = arrangement;
    saveSettings();
}
