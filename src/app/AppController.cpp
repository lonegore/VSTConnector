#include "app/AppController.h"
#include "app/AsioRoute.h"

#include "app/DirectRoutes.h"
#include "app/BackgroundAudio.h"
#include "app/Strings.h"
#include "audio/AppOutputs.h"
#include "audio/Wasapi.h"
#include "plugins/Vst3Factory.h"
#include "plugins/BuiltinEffect.h"
#include "state/LightHostImport.h"

#include <algorithm>

#include <windows.h>

namespace
{

constexpr int pollIntervalMs = 250;
constexpr int confirmationMs = 3000;
constexpr int loadingPauseMs = 20; // lets the window paint between two plugins
constexpr DWORD factoryExitTimeoutMs = 60000; // a cold factory can take tens of seconds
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
    : options (std::move (appOptions)), log (options.role == Role::engine ? options.paths.root.getChildFile ("apo-log.txt") : options.paths.log()),
      guard (options.role == Role::engine ? options.paths.engineSession() : options.paths.session()),
      settings (loadSettings (options.paths.settings(), settingsWarning)), store (options.paths.profiles()),
      startup (options.startupFolder, options.executable), endpointCatalog (options.devices), audio (settings, engine, endpointCatalog, rack),
      unattendedStart (options.deviceWaitSeconds), pluginCatalog (PluginCatalog::load (options.paths.catalog())),
      scanner (options.executable)
{
    endpointCatalog.onChange = [this] { devicesChanged(); };

    rack.onEditorClosed = [this]
    {
        flushProfile();
        sendChangeMessage();
    };
    rack.onRiskyStage = [this] (const char* stage, const EffectInstance* effect) { watchForCrash (stage, effect); };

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

    direct = std::make_unique<DirectRoutes> (*this, options.captureSetup, options.capturePrefix);
    direct->onChange = [this] { sendChangeMessage(); };
    direct->onRiskyStage = rack.onRiskyStage;
    if (options.role != Role::engine)
        asio = std::make_unique<AsioRoute> (*this);
}

AppController::~AppController()
{
    stopTimer();
    ++loadingTicket;
    const auto directHasStopped = direct->stop();
    if (asio)
        asio->stop();
    const auto voiceStopped = voiceEngine.stop();
    const auto hasStopped = audio.stop() && directHasStopped && voiceStopped;
    flushProfile();
    direct->save();

    if (settingsChanged)
        saveSettings();

    if (! hasStopped || (factoryThread.joinable() && WaitForSingleObject (factoryThread.native_handle(), factoryExitTimeoutMs) != WAIT_OBJECT_0))
    {
        // A worker is caught inside a plugin. Keep any pending plugin marker.
        log.write ("A plugin does not return; ending the process");
        TerminateProcess (GetCurrentProcess(), 1);
    }

    if (factoryThread.joinable())
        factoryThread.join();
    cancelPendingUpdate();
    factoryTask = {};
    asio.reset();
    direct.reset();
    rack.setRecords ({});
    guard.settled();
    log.write ("Exit");
}

const CableEngine::Reading* AppController::cableReading (const VirtualCable& cable) const
{
    for (const auto& reading : cableReadings)
        if (cable.acceptsReading (reading.cable))
            return &reading;
    return nullptr;
}

AppController::Status AppController::virtualCableStatus() const noexcept
{
    using State = CableEngine::State;
    if (! needsCables())
        return Status::stopped;
    if (cableOffline)
        return Status::error;
    const auto enabled = static_cast<size_t> (std::ranges::count_if (cables, &VirtualCable::enabled));
    auto result = cableReadings.size() == enabled ? Status::ready : Status::waiting;
    for (const auto& pair : cableReadings)
    {
        if (pair.state == State::failed)
            return Status::error;
        if (pair.state != State::ready && pair.state != State::simulated)
            result = Status::waiting;
        else if (pair.playback && pair.recording)
            result = std::max (result, Status::running);
    }
    return result;
}

void AppController::retryCableProfile (const juce::String& id)
{
    if (direct->background && id.length() == 32)
        direct->background->resetCableCounters ("!" + id);
}

void AppController::resetCableCounters (const juce::String& id)
{
    if (direct->background && needsCables())
        direct->background->resetCableCounters (id);
}

bool AppController::routeApplication (appOutputs::Session& session, const VirtualCable& cable, bool reset)
{
    if (options.role == Role::engine || cableFile != CableStore::Status::loaded || (! cable.enabled && (! reset || session.pid))
        || std::ranges::find (cables, cable) == cables.end())
        return false;
    auto next = bindings;
    std::erase_if (next, [&] (const auto& b) { return b.capture == session.capture && session.path.equalsIgnoreCase (b.path) && (! reset || b.id == cable.id); });
    if (! reset)
        next.push_back ({ session.path, cable.id, {}, session.capture });
    const auto file = paths().cables();
    juce::InterProcessLock lock (CableStore::lockName (file));
    if (! lock.enter (1500))
        return false;
    if (next != bindings && CableStore::save (file, cables, tuning, next).failed())
        return false;
    if (simulatesCables())
        session.output = session.console = session.cableId = reset ? juce::String() : cable.id;
    else if (session.pid && ! appOutputs::assign (session, cable, reset))
    {
        if (next != bindings && CableStore::save (file, cables, tuning, bindings).failed())
        {
            bindings = std::move (next);
            log.write ("Could not roll back application output preference");
        }
        return false;
    }
    bindings = std::move (next);
    if (direct->background)
        direct->background->refresh();
    return true;
}

juce::Result AppController::saveCables (CableStore::List list, juce::String listenId, juce::String renamedId)
{
    if (options.role == Role::engine || ! CableStore::valid (list))
        return juce::Result::fail (tr (Text::cableInvalid));
    // The Windows checkbox can change independently of the saved preference.
    if (listenId.isNotEmpty() && list == cables && cableFile == CableStore::Status::loaded)
    {
        if (direct->background)
            direct->background->refresh (listenId);
        return juce::Result::ok();
    }
    auto next = bindings;
    if (renamedId.isNotEmpty() && list.size() == cables.size())
        for (size_t i = 0; i < cables.size(); ++i)
            if (cables[i].id == renamedId)
                for (auto& b : next)
                    if (b.id == renamedId)
                    {
                        b.previousId = renamedId;
                        b.id = list[i].id;
                    }
    std::erase_if (next, [&] (const auto& b) { return std::ranges::find (list, b.id, &VirtualCable::id) == list.end(); });
    juce::InterProcessLock lock (CableStore::lockName (paths().cables()));
    if (! lock.enter (1500))
        return juce::Result::fail (tr (Text::cableAppError));
    if (const auto saved = CableStore::save (paths().cables(), list, tuning, next); saved.failed())
        return saved;
    bindings = std::move (next);
    cables = std::move (list);
    cableFile = CableStore::Status::loaded;
    std::erase_if (cableReadings, [this] (const auto& r)
    {
        return std::ranges::none_of (cables, [&] (const auto& cable) { return cable.acceptsReading (r.cable); });
    });
    if (! needsCables())
        cableTiming = {};
    if (direct->background)
        direct->background->refresh (listenId);
    sendChangeMessage();
    return juce::Result::ok();
}

bool AppController::muteCables (const juce::String& id, bool mute)
{
    auto list = cables;
    for (auto& cable : list)
        if (cable.enabled && (id.isEmpty() || id == cable.id))
            cable.mix.muted = mute;
    if (list == cables)
        return false;
    const auto saved = saveCables (std::move (list));
    if (saved.failed())
        report (Page::virtualCable, saved.getErrorMessage());
    return saved.wasOk();
}

juce::Result AppController::setCableOptions (CableOptions next)
{
    const auto old = std::exchange (tuning, next);
    auto result = saveCables (cables);
    if (result.failed())
        tuning = old;
    return result;
}

void AppController::launch()
{
    log.write ("Start " + juce::String (VSTC_RELEASE));
    cableFile = CableStore::load (paths().cables(), cables, &tuning, &bindings);
    if (options.role != Role::engine)
        refreshProfiles();

    if (options.role != Role::engine && settings.activeProfileId.isNotEmpty() && ! loadProfile (settings.activeProfileId))
        settings.activeProfileId.clear();

    direct->open (true);

    auto interruption = guard.previousInterruption();
    if (options.role == Role::interfaceOnly)
    {
        // Windows may launch both shortcuts together. Check the engine after reading its marker
        // so an in-progress plugin load cannot be mistaken for an interrupted one.
        const auto previous = SessionGuard (options.paths.engineSession()).previousInterruption();
        if (previous && ! direct->background->running())
        {
            if (direct->hasEnabled())
                interruption = previous;
            else
                options.paths.engineSession().deleteFile();
        }
    }

    if (interruption && (rack.size() > 0 || direct->hasEnabled() || (asio && asio->chain().size() > 0)))
    {
        safeStart = interruption;
        loadingPaused = true;
        direct->refresh();
        log.write ("The previous run was interrupted: " + safeStart->stage + " " + safeStart->effectName);
    }
    else
    {
        guard.settled();
        direct->setPaused (false);
    }

    if (options.role != Role::engine && settings.startProcessing && ! cableDeferred)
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
    report (Page::cable, text, action, isError);
}

void AppController::report (Page page, const juce::String& text, NoticeAction action, bool isError, DeviceChoice restartTarget)
{
    log.write (text);
    notices[static_cast<int> (page)] = Notice { text, action, isError, false, ++noticeSerial, std::move (restartTarget) };
    sendChangeMessage();
}

bool AppController::noteSaved (const juce::Result& result, juce::String& problem, bool isRetry, Page page)
{
    const auto previous = std::exchange (problem, result.getErrorMessage());

    if (result.failed())
    {
        if (! isRetry || previous != problem)
            report (page, tr (Text::saveFailed, { problem }));
        return false;
    }

    if (previous.isNotEmpty())
    {
        log.write ("Saved after a failure");
        if (notice (page) && notice (page)->text == tr (Text::saveFailed, { previous }))
            dismissNotice (page);
    }
    return true;
}

void AppController::dismissNotice (Page page)
{
    notices[static_cast<int> (page)].reset();
    if (page == Page::cable)
        audioFailed = false;
    sendChangeMessage();
}

void AppController::runNoticeAction (Page page)
{
    if (! notice (page))
        return;

    const auto action = notice (page)->action;
    if (action == NoticeAction::recoverAudio)
        return; // DirectPage must ask before interrupting all applications.
    const auto target = notice (page)->restartTarget;
    dismissNotice (page);

    switch (action)
    {
        case NoticeAction::none:        break;
        case NoticeAction::recoverAudio: break;
        case NoticeAction::start:       start(); break;
        case NoticeAction::startAnyway: startNow(); break;
        case NoticeAction::loadPlugins:
            setLoadingPaused (false);
            scheduleLoading();
            break;
        case NoticeAction::repairMicrophones: direct->repair(); break;
        case NoticeAction::restartDevice:
            if (target.isSet())
                direct->changeSetup ({ target.id }, { target.label }, CaptureSetup::Action::restartEndpoint);
            break;
    }
}

juce::String AppController::loadingEffect() const
{
    return isLoading() ? rack.nextToLoad()->record.plugin.name : juce::String();
}

// --- Audio -------------------------------------------------------------------------------------

bool AppController::cableInUseByApo() const
{
    return direct->uses (settings.input.id) || direct->uses (settings.output.id);
}

void AppController::updateCableLoading()
{
    const auto defer = cableInUseByApo();
    if (cableDeferred == defer || cableActive())
        return;

    cableDeferred = defer;
    if (! defer)
        return scheduleLoading();

    ++loadingTicket;
    // Close idle cable editors when APO takes over, including edits the plugin never reported.
    for (int i = 0; i < rack.size(); ++i)
        if (rack[i].isLoaded())
        {
            auto records = currentEffects();
            if (! flushProfile())
                return;
            if (! rack.setRecords (std::move (records)))
                return report (tr (Text::pluginStuck));
            discardSpares();
            return;
        }
}

void AppController::start()
{
    unattendedStart.cancel();
    if (cableInUseByApo())
        return report (tr (Text::captureTwice));
    if (std::exchange (cableDeferred, false))
        scheduleLoading();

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

bool AppController::wouldFeedBack (const juce::String& input, const juce::String& output) const
{
    const auto& monitored = engine.monitoredInput().isEmpty() ? settings.input.id : engine.monitoredInput();
    return endpointCatalog.wouldFeedBack (input, output, {
        { settings.input.id, audio.isRunning() ? settings.output.id : juce::String() },
        { settings.voiceInput.id, voiceEngine.isOpen() ? settings.voiceOutput.id : juce::String() },
        { monitored, audio.isListening() ? settings.monitor.id : juce::String() },
        { settings.voiceInput.id, voiceEngine.isMonitorOpen() ? settings.monitor.id : juce::String() }
    });
}

void AppController::startNow()
{
    startAfterLoading = false;
    if (voiceEngine.isOpen() && settings.output.id == settings.voiceOutput.id)
        return report (tr (Text::voiceOutputBusy));
    if (wouldFeedBack (settings.input.id, settings.output.id))
        return report (tr (Text::cableLoop));
    audio.refreshRoute();
    if (direct->isChangingSetup() || cableInUseByApo())
    {
        report (tr (Text::captureTwice));
        return;
    }

    if (const auto result = audio.start(); result.failed())
    {
        audioHasFailed (result.getErrorMessage());
        return;
    }

    dismissNotice();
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
    voiceEngine.setMuted (muted, muted);
    direct->applyMute();
    saveSettings();
    sendChangeMessage();
}

void AppController::setListening (bool listening, const juce::String& directInput, Page page)
{
    if (page == Page::cable && directInput.isNotEmpty())
        page = Page::direct;
    if (! listening)
    {
        audio.stopListening();
        voiceEngine.stopMonitor();
    }
    else if (wouldFeedBack (directInput.isNotEmpty() ? directInput : page == Page::voice ? settings.voiceInput.id : settings.input.id,
                            settings.monitor.id))
        report (page, tr (Text::cableLoop));
    else if (voiceEngine.isOpen() && settings.monitor.id == settings.voiceOutput.id)
        report (page, tr (Text::sameAsOutput));
    else if (page == Page::voice && directInput.isEmpty())
    {
        if (! settings.monitor.isSet())
            return report (page, tr (Text::chooseMonitorFirst));
        if (audio.isRunning() && settings.output.id == settings.monitor.id)
            return report (page, tr (Text::sameAsOutput));
        voiceEngine.setMonitorLevel (juce::Decibels::decibelsToGain (settings.monitorLevelDb, -60.0f));
        if (const auto result = voiceEngine.startMonitor (settings.monitor.id); result.failed())
            report (page, result.getErrorMessage());
    }
    else if (directInput.isNotEmpty() && asio && asio->audio().isOpen() && asio->sendId() == directInput)
        report (page, tr (Text::asioListen));
    else if (directInput.isNotEmpty() && ! direct->monitorInput (directInput))
        report (page, tr (Text::monitorInputHint));
    else if (const auto result = audio.startListening (directInput); result.failed())
        report (page, result.getErrorMessage());

    sendChangeMessage();
}

void AppController::setMonitorLevel (float decibels)
{
    // A slider sends many values; the timer writes the last one.
    audio.setMonitorLevel (decibels);
    voiceEngine.setMonitorLevel (juce::Decibels::decibelsToGain (decibels, -60.0f));
    settingsChanged = true;
}

void AppController::saveVoiceLayout (const juce::String& source, const juce::String& arrangement)
{
    settings.voiceSource = source.isEmpty() ? "cable" : source;
    settings.voicePanelArrangement = arrangement;
    settingsChanged = true;
}

void AppController::chooseVoiceDevice (const Endpoint& device)
{
    if (voiceEngine.isOpen())
        return;
    auto& choice = device.direction == EndpointDirection::capture ? settings.voiceInput : settings.voiceOutput;
    choice = { device.id, device.name };
    settingsChanged = true;
    dismissNotice (Page::voice);
    sendChangeMessage();
}

juce::Result AppController::startVoiceCable (VoiceSpeed::Options value)
{
    const auto& input = settings.voiceInput.id;
    const auto& output = settings.voiceOutput.id;
    if (! endpointCatalog.find (input, EndpointDirection::capture) || ! endpointCatalog.find (output, EndpointDirection::render))
        return juce::Result::fail (tr (Text::voiceStartCable));
    if ((audio.isRunning() && settings.output.id == output) || (isListening() && settings.monitor.id == output))
        return juce::Result::fail (tr (Text::voiceOutputBusy));
    if (wouldFeedBack (input, output))
        return juce::Result::fail (tr (Text::cableLoop));
    if (settings.voice (input).enabled)
        return juce::Result::fail (tr (Text::voiceTwice));

    AudioRoute route { input, output };
    route.voiceOnly = true;
    if (const auto result = voiceEngine.open (route); result.failed())
        return result;
    voiceEngine.setMuted (settings.muted, settings.muted);
    voiceEngine.voiceSpeed().configure (value);
    return voiceEngine.start();
}

void AppController::serviceVoiceCable()
{
    if (! voiceEngine.isOpen())
        return;
    if (voiceEngine.isRunning())
    {
        if (voiceEngine.isMonitorOpen())
            if (const auto problem = voiceEngine.monitorFailure(); problem.failed())
            {
                voiceEngine.stopMonitor();
                report (Page::voice, tr (Text::monitorGone, { problem.getErrorMessage() }));
            }
        if (settings.voice ({}).enabled || nowSeconds() < voiceStopAfter || voiceEngine.voiceSpeed().status().draining)
            return;
    }
    else
    {
        settings.voices[{}].enabled = false;
        report (Page::voice, voiceEngine.failure().getErrorMessage());
    }
    if (! voiceEngine.stop())
        report (Page::voice, tr (Text::pluginStuck));
    sendChangeMessage();
}

void AppController::setVoice (const juce::String& source, VoiceSpeed::Options value, bool reset)
{
    const auto previous = settings.voice (source);
    value = VoiceSpeed::Options::unpack (value.pack());
    if (source.isEmpty())
    {
        if (value.enabled && ! voiceEngine.isOpen())
        {
            if (const auto result = startVoiceCable (value); result.failed())
                return report (Page::voice, result.getErrorMessage());
            dismissNotice (Page::voice);
        }
        if (previous.enabled && ! value.enabled)
            voiceStopAfter = nowSeconds() + 0.1; // Allow a capture callback to report the remaining speech.
        voiceEngine.voiceSpeed().configure (value);
        if (reset)
            voiceEngine.voiceSpeed().reset();
    }
    else if (value.enabled && voiceEngine.isOpen() && settings.voiceInput.id == source)
        return report (Page::voice, tr (Text::voiceTwice));
    else if (! direct->setVoice (source, value, reset))
        return report (Page::voice, tr (Text::engineFailed));

    settings.voices[source] = value;
    settingsChanged = true;
    if (previous.enabled != value.enabled)
        sendChangeMessage();
}

void AppController::chooseDevice (EndpointDirection direction, const Endpoint& endpoint)
{
    if (audio.isRunning() && (direct->isChangingSetup() || direct->uses (endpoint.id)))
    {
        report (tr (Text::captureTwice));
        return;
    }
    if (const auto result = direction == EndpointDirection::capture ? audio.chooseInput (endpoint) : audio.chooseOutput (endpoint);
        result.failed())
        report (result.getErrorMessage());

    unattendedStart.cancel();
    saveSettings();
    sendChangeMessage();
}

void AppController::chooseMonitor (const Endpoint& endpoint)
{
    if (settings.monitor.id != endpoint.id)
        voiceEngine.stopMonitor();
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
    // Windows can publish the SAR identity after the stream opens. Break a new loop at
    // the monitor first, then recheck the remaining routes before stopping anything else.
    if (audio.isListening())
    {
        const auto directInput = engine.monitoredInput();
        if (wouldFeedBack (directInput.isEmpty() ? settings.input.id : directInput, settings.monitor.id))
        {
            audio.stopListening();
            report (directInput.isEmpty() ? Page::cable : Page::direct, tr (Text::cableLoop));
        }
    }
    if (voiceEngine.isMonitorOpen() && wouldFeedBack (settings.voiceInput.id, settings.monitor.id))
    {
        voiceEngine.stopMonitor();
        report (Page::voice, tr (Text::cableLoop));
    }
    if (voiceEngine.isOpen() && wouldFeedBack (settings.voiceInput.id, settings.voiceOutput.id))
    {
        settings.voices[{}].enabled = false;
        settingsChanged = true;
        report (Page::voice, tr (voiceEngine.stop() ? Text::cableLoop : Text::pluginStuck));
    }
    if (audio.isRunning() && wouldFeedBack (settings.input.id, settings.output.id))
    {
        stop();
        if (! audio.isRunning())
            report (tr (Text::cableLoop));
    }
    audio.refreshRoute();
    direct->refresh();
    if (audio.isRunning() && cableInUseByApo())
    {
        stop();
        report (tr (Text::captureTwice));
    }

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
    serviceVoiceCable();
    const auto input = engine.monitoredInput();
    const auto problems = audio.collectProblems();

    if (problems.main.failed())
    {
        const auto missing = audio.missingDevices();
        audioHasFailed (missing.isEmpty() ? problems.main.getErrorMessage() : tr (Text::deviceGone, { missing }));
    }

    if (problems.monitor.failed())
        report (input.isEmpty() ? Page::cable : Page::direct, tr (Text::monitorGone, { problems.monitor.getErrorMessage() }));
    else if (input.isNotEmpty() && ! direct->monitorInput (input))
        setListening (false);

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

    if (settingsChanged && (settingsProblem.isEmpty() || now - lastSettingsWriteMs > saveRetryMs))
        saveSettings (true);

    saveWhenQuiet();
    direct->saveWhenQuiet();
    if (asio)
        asio->service();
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
    if (cableDeferred || (factoryTask && plugin.pluginFormatName == PluginHost::vst3FormatName))
    {
        EffectRecord record;
        record.plugin = plugin;
        rack.insertRecord (std::move (record), index);
        if (! cableDeferred)
            scheduleLoading();
        return chainEdited (true);
    }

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
    if (! bypassed && rack.setUnloaded (id, false, loadsOnDemand()) && ! loadsOnDemand())
        scheduleLoading();
    chainEdited (rack.setBypassed (id, bypassed));
}

void AppController::setUnloaded (const juce::String& id, bool unloaded)
{
    if (! rack.setUnloaded (id, unloaded, loadsOnDemand()))
        return;
    if (! unloaded && ! loadsOnDemand())
        scheduleLoading();
    chainEdited (true);
}

void AppController::setAllBypassed (bool bypassed)
{
    if (! rack.setAllBypassed (bypassed))
        report (tr (Text::pluginStuck));

    sendChangeMessage();
}

void AppController::openEditor (const juce::String& id)
{
    const auto index = rack.indexOf (id);
    if (index < 0 || ! canOpen (rack[index]))
        return;

    if (! rack[index].isLoaded())
    {
        if (! prepareFactory (rack[index], [this, id, ticket = loadingTicket]
            {
                if (ticket == loadingTicket)
                    openEditor (id);
            }))
            return;

        // Use the same saved position as Start, leaving the rest of the cable chain asleep.
        rack.reload (id, rack[index].record.plugin);
        if (! rack[index].isLoaded())
            report (tr (Text::pluginLoadFailed, { rack[index].record.plugin.name, rack[index].problem }));
        sendChangeMessage();
    }
    rack.openEditor (id);
}

void AppController::reloadEffect (const juce::String& id)
{
    if (rack.indexOf (id) < 0)
        return;

    if (const auto result = loadFromCatalog (rack, id); result.failed())
        report (result.getErrorMessage());

    chainEdited (true);
}

juce::Result AppController::loadFromCatalog (EffectRack& target, const juce::String& id) const
{
    const auto index = target.indexOf (id);

    if (index < 0)
        return juce::Result::fail (tr (Text::pluginNotScanned));

    const auto& effect = target[index];
    const auto original = effect.record.plugin;
    if (factoryTask && original.pluginFormatName == PluginHost::vst3FormatName)
        return juce::Result::fail (tr (Text::loadingEffect, { factoryName }));

    // Built-ins have no module on disk and must match a factory identifier.
    if (const auto* builtin = BuiltinEffect::resolve (original))
    {
        target.reload (id, *builtin);
        return effect.isLoaded() ? juce::Result::ok() : juce::Result::fail (effect.problem);
    }
    // An imported profile can name any file. Only what a scan has found may be loaded.
    const auto match = lighthost::match ({ .original = original }, pluginCatalog);
    const auto isInstalled = ! match.candidates.empty()
                          && (match.status == lighthost::MatchStatus::found
                              || match.candidates.front().fileOrIdentifier.equalsIgnoreCase (original.fileOrIdentifier));

    if (isInstalled)
        target.reload (id, match.candidates.front());

    if (! effect.isLoaded())
        return juce::Result::fail (tr (Text::pluginLoadFailed, { original.name, isInstalled ? effect.problem : tr (Text::pluginNotScanned) }));

    return juce::Result::ok();
}

void AppController::setLoadingPaused (bool paused)
{
    if (! paused && options.role == Role::interfaceOnly && ! direct->background->running())
        options.paths.engineSession().deleteFile();
    loadingPaused = paused;
    direct->setPaused (paused);
}

/** Loading a plugin or opening its window may end the process. The next start then names it. */
void AppController::watchForCrash (const char* stage, const EffectInstance* effect)
{
    if (effect != nullptr)
        guard.enter (stage, effect->record.id, effect->record.plugin.name);
    else if (factoryTask)
        guard.enter ("loading", factoryId, factoryName);
    else
        guard.settled();
}

// Only GetPluginFactory runs on the worker. JUCE owns the DLL cache, instances, editors
// and state on the message thread. Both chains must wait before accessing a pending factory.
bool AppController::prepareFactory (const EffectInstance& effect, std::function<void()> resume)
{
    if (effect.record.plugin.pluginFormatName != PluginHost::vst3FormatName
        || effect.record.plugin.fileOrIdentifier == readyFactoryPath)
        return true;

    if (! factoryTask)
    {
        watchForCrash ("loading", &effect);
        factoryTask = prepareVst3Factory (effect.record.plugin.fileOrIdentifier);
        if (! factoryTask)
            return true;

        factoryId = effect.record.id;
        factoryName = effect.record.plugin.name;
        factoryPath = effect.record.plugin.fileOrIdentifier;
        factoryThread = std::thread ([this]
        {
            {
                const wasapi::ComScope com (COINIT_APARTMENTTHREADED);
                factoryTask();
            }
            triggerAsyncUpdate();
        });
        sendChangeMessage();
    }

    afterFactory.push_back (std::move (resume));
    return false;
}

void AppController::handleAsyncUpdate()
{
    factoryThread.join();
    auto keepModuleLoaded = std::exchange (factoryTask, {});
    const juce::ScopedValueSetter<juce::String> ready (readyFactoryPath, factoryPath);
    guard.settled();
    for (auto& resume : std::exchange (afterFactory, {}))
        resume();
    sendChangeMessage();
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
    if (loadingPaused || cableDeferred)
        return;

    if (rack.nextToLoad() == nullptr)
    {
        finishedLoading();
        return;
    }

    // Plugins taken over from the previous profile need no pause between them.
    while (rack.nextIsSpare())
        rack.loadNext();

    if (auto* next = rack.nextToLoad())
    {
        if (! prepareFactory (*next, [this, ticket = loadingTicket]
            {
                if (ticket == loadingTicket)
                    continueLoading();
            }))
            return;
        rack.loadNext();
    }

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

    if (profileProblem.isEmpty() && rack.hasUncapturedChanges() && isGoodMoment && now - lastCaptureMs > captureIntervalMs)
    {
        lastCaptureMs = now;
        flushProfile();
        sendChangeMessage();
    }
    else if (structureChanged && now - lastWriteMs > (profileProblem.isEmpty() ? writeIntervalMs : saveRetryMs))
    {
        // Order and bypass are known without asking the plugins.
        writeProfile (true);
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

std::vector<EffectRecord> AppController::currentEffects()
{
    if (rack.captureStates())
        structureChanged = true;

    return rack.records();
}

bool AppController::writeProfile (bool isRetry)
{
    const auto result = store.save ({ settings.activeProfileId, profileName, rack.records() });
    lastWriteMs = juce::Time::getMillisecondCounter();

    if (! noteSaved (result, profileProblem, isRetry))
        return false;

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
    profileProblem.clear();
    loadingPaused = false;
    cableDeferred = cableInUseByApo();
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

juce::String AppController::createProfile (const juce::String& name, std::vector<EffectRecord> effects, ProfileUse use)
{
    if (use == ProfileUse::cable && ! flushProfile())
        return {};

    // Imported settings have to be checked by the user before anyone hears them.
    if (use == ProfileUse::cable && ! effects.empty())
    {
        stop();

        if (audio.isRunning())
            return {};
    }

    Profile profile;
    profile.name = store.uniqueName (name);
    profile.effects = std::move (effects);

    if (! storeProfile (profile, use == ProfileUse::cable ? Page::cable : use == ProfileUse::asio ? Page::asio : Page::direct)
        || (use == ProfileUse::cable && ! activate (profile)))
        return {};
    return profile.id;
}

bool AppController::saveApplicationProfile (const juce::String& id, std::vector<EffectRecord> effects)
{
    const auto entry = std::ranges::find (profileList, id, &ProfileStore::Entry::id);
    if (entry == profileList.end()) return false;
    if (id != activeProfileId())
        return storeProfile ({ id, entry->name, std::move (effects) }, Page::direct);

    // Keep the cable rack's next autosave from restoring its old version of this profile.
    if (hasUnsavedChanges() || ! rack.setRecords (std::move (effects))) return false;
    structureChanged = true;
    scheduleLoading();
    return writeProfile();
}

bool AppController::storeProfile (const Profile& profile, Page page)
{
    // The cable rack owns its active file and autosaves to it.
    if (profile.id == activeProfileId())
        return false;
    if (const auto result = store.save (profile); result.failed())
    {
        report (page, tr (Text::saveFailed, { result.getErrorMessage() }));
        return false;
    }

    refreshProfiles();
    sendChangeMessage();
    return true;
}

void AppController::saveProfile()
{
    if (settings.activeProfileId.isEmpty())
        return;

    rack.markAllChanged();
    structureChanged = true;

    if (! flushProfile())
        return; // the reason has been reported

    confirmProfileSaved (profileName);
}

void AppController::confirmProfileSaved (const juce::String& name, Page page)
{
    reportTemporary (page, tr (Text::profileSaved, { name }), confirmationMs);
}

void AppController::reportTemporary (Page page, const juce::String& text, int durationMs, bool success)
{
    // The confirmation goes away by itself and gives way to a question that is still open.
    const auto previous = notice (page);
    report (page, text, NoticeAction::none, ! success);
    notices[static_cast<int> (page)]->isConfirmation = success;
    juce::Timer::callAfterDelay (durationMs, [self = juce::WeakReference<AppController> (this), page, previous, serial = noticeSerial]
    {
        if (self == nullptr || ! self->notice (page) || self->notice (page)->serial != serial)
            return;

        self->notices[static_cast<int> (page)] = previous && previous->action != NoticeAction::none ? previous : std::nullopt;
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

void AppController::renameProfile (const juce::String& id, const juce::String& name)
{
    if (id.isEmpty())
        return;
    if (id != activeProfileId())
    {
        Profile profile;
        juce::String warning;
        if (const auto result = store.load (id, profile, warning); result.failed())
            return report (result.getErrorMessage());
        if (warning.isNotEmpty())
            return report (warning);
        profile.name = name.equalsIgnoreCase (profile.name) ? name : store.uniqueName (name);
        storeProfile (profile);
        return;
    }

    // Its own name is not taken, also when only the case changes.
    profileName = name.equalsIgnoreCase (profileName) ? name : store.uniqueName (name);
    chainEdited (true);
    flushProfile();
}

void AppController::deleteProfile (juce::String id)
{
    if (id.isEmpty())
        return;
    const auto active = id == activeProfileId();
    if (active)
    {
        stop();
        if (audio.isRunning())
            return;
    }

    if (const auto result = store.remove (id); result.failed())
    {
        report (result.getErrorMessage());
        return;
    }

    refreshProfiles();
    direct->forgetProfile (id);
    if (asio && asio->sourceProfile() == id)
        asio->chooseProfile ({});

    if (active && (profileList.empty() || ! loadProfile (profileList.front().id)))
        activate ({ {}, {}, {} });

    sendChangeMessage();
}

void AppController::resolveSafeStart (SafeStartChoice choice)
{
    if (! safeStart.has_value())
        return;

    const auto suspect = safeStart->effectId;
    safeStart.reset();
    dismissNotice();

    if (choice == SafeStartChoice::withoutPlugins)
    {
        report (tr (Text::safeStartNotice), NoticeAction::loadPlugins, false);
        return;
    }

    if (choice == SafeStartChoice::withoutSuspect)
    {
        // On the disk before the next plugin is loaded: that one may end the program too.
        direct->suspendEffect (suspect);
        if (asio)
            asio->suspend (suspect);

        if (rack.indexOf (suspect) >= 0)
        {
            rack.suspend (suspect);
            chainEdited (true);
            flushProfile();
        }
    }

    setLoadingPaused (false);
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
    if (isScanning() || isLoading() || factoryTask || direct->isChangingSetup())
        return false;
    rack.markAllChanged();
    if (! direct->save() || ! flushProfile() || hasUnsavedChanges() || settings.save (options.paths.settings()).failed())
        return false;

    const auto testFolder = options.paths.root == AppPaths::forCurrentUser().root ? juce::File() : options.paths.root.getParentDirectory();
    if (! direct->stopBackground())
        return false;
    if (updates::install (result, options.executable, testFolder))
        return true;
    direct->refresh();
    return false;
}

void AppController::saveSettings (bool isRetry)
{
    settingsChanged = ! noteSaved (settings.save (options.paths.settings()), settingsProblem, isRetry);
    lastSettingsWriteMs = juce::Time::getMillisecondCounter();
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

void AppController::setDirectRowOrder (juce::StringArray order)
{
    if (settings.directRowOrder == order) return;
    settings.directRowOrder = std::move (order);
    saveSettings();
}

void AppController::setDirectPanelArrangement (const juce::String& arrangement)
{
    settings.directPanelArrangement = arrangement;
    saveSettings();
}

void AppController::setVirtualCableArrangement (const juce::String& arrangement)
{
    settings.virtualCableArrangement = arrangement;
    saveSettings();
}
