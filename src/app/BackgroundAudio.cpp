#include "app/BackgroundAudio.h"
#include "apo/CaptureSession.h"
#include "audio/AppOutputs.h"
#include "audio/CableService.h"

namespace
{
// The mapping disappears with the last process. Commands only refer to the current user's saved effects.
// Use the spare byte before flush. Older clients expect continuous status updates.
enum class Delivery : unsigned char { legacy, continuous, requested, pending };
struct VoiceCommand
{
    char source[96];
    int options;
    bool reset, changed;
};
using VoiceCommands = std::array<VoiceCommand, 32>;
struct Control
{
    DWORD engine, client;
    bool refresh, muted, closeEditors, stop, statesChanged, resetDropouts, effectsStopped;
    Delivery delivery;
    unsigned flush, completed;
    bool saved;
    char editor[128], retry[128], error[2048];
    // Preserve the offsets and total size of the existing control mapping.
    char status[256 * 1024 - sizeof (VoiceCommands) - 72];
    char resetCable[35]; // 32 hex digits and a terminator
    bool cablesOnly;
    char retryListen[36];
    VoiceCommands voices;
};

struct Lock
{
    explicit Lock (HANDLE mutex, DWORD timeout = 2000) : handle (mutex)
    {
        const auto result = WaitForSingleObject (handle, timeout);
        if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED)
            handle = nullptr;
    }
    ~Lock() { if (handle) ReleaseMutex (handle); }
    explicit operator bool() const { return handle != nullptr; }
    HANDLE handle;
};

bool alive (DWORD pid)
{
    const apo::Handle process (OpenProcess (SYNCHRONIZE, FALSE, pid));
    return process && WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT;
}

juce::String suffix (const juce::File& folder)
{
    return juce::String::toHexString (folder.hashCode64());
}

constexpr auto intervalMs = 50;
constexpr auto statusIntervalMs = 150;
constexpr auto directPage = AppController::Page::direct;
}

DWORD cableService::currentHost()
{
    const auto id = "Local\\VstConnector-APO-1-" + suffix (AppPaths::forCurrentUser().root);
    sar::Handle mapping (OpenFileMappingW (FILE_MAP_READ, FALSE, id.toWideCharPointer()));
    if (! mapping)
        return 0;
    auto* data = static_cast<Control*> (MapViewOfFile (mapping.get(), FILE_MAP_READ, 0, 0, sizeof (Control)));
    if (! data)
        return 0;
    const auto pid = data->engine;
    UnmapViewOfFile (data);
    return pid;
}

struct BackgroundAudio::Channel
{
    explicit Channel (const juce::String& name)
        : mutex (CreateMutexW (nullptr, FALSE, (name + "-lock").toWideCharPointer())),
          mapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Control), name.toWideCharPointer())),
          data (static_cast<Control*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (Control))))
    {
    }
    apo::Handle mutex, mapping;
    std::unique_ptr<Control, apo::ViewCloser> data;
};

AppController::Options BackgroundAudio::testOptions (const juce::File& folder, const juce::File& executable)
{
    const auto root = "Software\\VstcTest-" + suffix (folder);
    CaptureSetup::Places places { HKEY_CURRENT_USER, root + "\\Devices", root + "\\Audio", root + "\\Classes",
                                  root + "\\Own", folder.getChildFile ("Program"), false, {}, root + "\\Outputs" };
    return { { folder.getChildFile ("data") }, folder.getChildFile ("startup"), executable, 60.0, std::move (places),
             "Local\\VstcTest-" + suffix (folder) + "-", nullptr, AppController::Role::interfaceOnly, folder };
}

BackgroundAudio::BackgroundAudio (DirectRoutes& owner)
    : routes (owner), app (owner.controller), engine (app.options.role == AppController::Role::engine),
      startup (app.options.startupFolder, app.options.executable, true, app.options.testFolder),
      channel (std::make_unique<Channel> ("Local\\VstConnector-APO-1-" + suffix (app.paths().root)))
{
    const Lock lock (channel->mutex.get());
    if (! lock || ! channel->data)
        return;
    auto& data = *channel->data;
    routes.effectsStopped = data.effectsStopped;
    if (engine)
    {
        data.engine = GetCurrentProcessId();
        data.voices = {};
        data.status[0] = 0;
        data.error[0] = 0;
        if (! alive (data.client))
        {
            data.client = 0;
            data.muted = app.appSettings().muted;
        }
        app.settings.muted = data.muted;
    }
    else
    {
        if (alive (data.engine))
            for (const auto& cmd : data.voices)
                if (cmd.source[0])
                    app.settings.voices[juce::String::fromUTF8 (cmd.source, sizeof (cmd.source))] = VoiceSpeed::Options::unpack (cmd.options);
        data.client = GetCurrentProcessId();
        data.cablesOnly = false;
        data.delivery = Delivery::legacy;
        data.editor[0] = data.retry[0] = 0;
        data.muted = app.appSettings().muted;
    }
}

BackgroundAudio::~BackgroundAudio()
{
    stopTimer();
    const Lock lock (channel->mutex.get());
    if (lock && channel->data)
        (engine ? channel->data->engine : channel->data->client) = 0;
}

bool BackgroundAudio::running() const
{
    const Lock lock (channel->mutex.get());
    return lock && channel->data && alive (channel->data->engine);
}

void BackgroundAudio::refresh (const juce::String& retryListen)
{
    if (engine)
    {
        if (cables)
            bindOutputs();
        if (! channel->data)
            juce::JUCEApplicationBase::quit();
        else if (! isTimerRunning())
            startTimer (intervalMs);
        return;
    }

    if (routes.changingSetup)
        return;

    const bool apoNeeded = routes.hasDevices();
    const bool needed = apoNeeded || app.needsCables();
    if (needed && routes.paused && ! running())
        return;
    const bool logon = apoNeeded || (needed && ! app.simulatesCables() && cableService::installed());
    if (app.options.startupFolder != juce::File() && startup.isEnabled() != logon)
        if (const auto result = startup.setEnabled (logon); result.failed())
            app.report (directPage, result.getErrorMessage());

    if (! needed && ! requested && ! running())
        return;
    if (! channel->data)
        return failed();

    {
        const Lock lock (channel->mutex.get());
        if (! lock)
            return failed();
        auto& data = *channel->data;
        data.refresh = true;
        if (retryListen.isNotEmpty())
            retryListen.copyToUTF8 (data.retryListen, sizeof (data.retryListen));
        data.muted = app.appSettings().muted;
        data.stop = ! needed;
    }
    if (! needed)
    {
        requested = false;
        stopTimer();
        return;
    }

    if (! requested)
    {
        const SessionGuard guard (app.paths().engineSession());
        if (! running())
        {
            if (guard.previousInterruption() || ! startup.start())
                return failed();
            requestedAt = juce::Time::getMillisecondCounter();
        }
    }
    requested = true;
    app.cableOffline = false;
    if (! isTimerRunning())
        startTimer (meters ? intervalMs : statusIntervalMs);
}

void BackgroundAudio::showMeters (bool visible)
{
    meters = visible;
    if (meters && ! engine && channel->data)
    {
        // Request the first peak now; a short burst can end before the first UI timer tick.
        const Lock lock (channel->mutex.get(), 5);
        if (lock && channel->data->delivery == Delivery::continuous)
            channel->data->delivery = Delivery::requested;
    }
    if (isTimerRunning() && ! engine)
        startTimer (meters ? intervalMs : statusIntervalMs);
}

bool BackgroundAudio::setVoice (const juce::String& id, VoiceSpeed::Options value, bool reset)
{
    const Lock lock (channel->mutex.get());
    if (! lock || ! channel->data || ! alive (channel->data->engine))
        return false;
    for (auto& cmd : channel->data->voices)
        if (! cmd.source[0] || id == juce::String::fromUTF8 (cmd.source, sizeof (cmd.source)))
        {
            id.copyToUTF8 (cmd.source, sizeof (cmd.source));
            cmd.options = value.pack();
            cmd.reset |= reset;
            cmd.changed = true;
            return true;
        }
    return false;
}

void BackgroundAudio::resetCableCounters (const juce::String& id)
{
    if (channel && channel->data && ! engine)
        if (const Lock lock (channel->mutex.get()); lock)
            (id.isEmpty() ? juce::String ("*") : id).copyToUTF8 (channel->data->resetCable, sizeof (Control::resetCable));
}

void BackgroundAudio::updateControls (bool resetDropouts)
{
    const Lock lock (channel->mutex.get());
    if (lock && channel->data)
    {
        channel->data->muted = app.appSettings().muted;
        channel->data->effectsStopped = routes.effectsStopped;
        channel->data->resetDropouts |= resetDropouts;
    }
    else if (routes.hasDevices())
        failed();
}

void BackgroundAudio::failed()
{
    stopTimer();
    requested = false;
    app.cableOffline = true;
    if (! engine && ! app.simulatesCables() && cableService::installed())
        startTimer (1000);
    app.cableReadings.clear();
    for (auto& route : routes.routes)
    {
        route->remote = {};
        route->remoteMix.clear();
        route->remoteLoading.clear();
        for (auto& effect : route->rack.effects)
            effect->loadedInEngine = false;
    }
    app.report (directPage, tr (Text::engineFailed));
}

void BackgroundAudio::edit (const juce::String& id, bool open)
{
    if (! routes.save() || ! channel->data)
        return;
    const Lock lock (channel->mutex.get());
    if (! lock)
        return failed();
    auto& data = *channel->data;
    if (open && data.engine && data.engine != ASFW_ANY)
        AllowSetForegroundWindow (data.engine);
    id.copyToUTF8 (open ? data.editor : data.retry, sizeof (data.editor));
}

bool BackgroundAudio::flush (bool closeEditors, bool stop, bool cablesOnly)
{
    if (engine || ! channel->data)
        return true;
    // Exit-all and updates may arrive before the child has attached to the mapping.
    if ((stop || cablesOnly) && requested && requestedAt)
    {
        for (int i = 0; i < 300 && ! running(); ++i)
            juce::Thread::sleep (10);
        if (! running())
        {
            app.report (directPage, tr (Text::engineFailed));
            return false;
        }
    }
    unsigned ticket;
    apo::Handle process;
    {
        const Lock lock (channel->mutex.get());
        if (! lock)
            return false;
        auto& data = *channel->data;
        process.reset (OpenProcess (SYNCHRONIZE, FALSE, data.engine));
        if (! process || WaitForSingleObject (process.get(), 0) != WAIT_TIMEOUT)
            return true;
        ticket = ++data.flush;
        data.closeEditors |= closeEditors;
        data.stop |= stop;
        data.cablesOnly |= cablesOnly;
    }
    // Never wait on the audio thread or hold the file lock while asking a plugin for its state.
    for (int i = 0; i < 300; ++i)
    {
        const auto ended = WaitForSingleObject (process.get(), 10) == WAIT_OBJECT_0;
        const Lock lock (channel->mutex.get(), 0);
        if (lock && (ended || (! stop && channel->data->completed == ticket)))
        {
            if (stop)
            {
                stopTimer();
                requested = false;
            }
            if (channel->data->completed == ticket && channel->data->saved && readStates())
                return true;
            break;
        }
    }
    app.report (directPage, tr (Text::engineFailed));
    return false;
}

void BackgroundAudio::timerCallback()
{
    if (engine)
        return runEngine();
    if (running())
    {
        if (app.cableOffline)
            refresh();
        requestedAt = 0;
        receive();
    }
    else if (app.cableOffline)
        return;
    else if (! requestedAt || juce::Time::getMillisecondCounter() - requestedAt > 10000)
        failed();
}

void BackgroundAudio::runEngine()
{
    if (! app.simulatesCables())
        cableService::ensureAgent();
    auto& data = *channel->data;
    bool refreshRequested, close, stop, muted, reset, effectsStopped, pending, cablesOnly;
    unsigned ticket;
    juce::String editor, retry, retryListen, resetCable;
    VoiceCommands voices;
    size_t voiceCount = 0;
    DWORD client;
    {
        const Lock lock (channel->mutex.get(), 0);
        if (! lock)
            return;
        client = data.client;
        pending = data.delivery == Delivery::pending;
        refreshRequested = std::exchange (data.refresh, false);
        if (refreshRequested && data.retryListen[0])
        {
            retryListen = juce::String::fromUTF8 (data.retryListen, sizeof (data.retryListen));
            data.retryListen[0] = 0;
        }
        reset = std::exchange (data.resetDropouts, false);
        if (data.resetCable[0])
        {
            resetCable = juce::String::fromUTF8 (data.resetCable, sizeof (data.resetCable));
            data.resetCable[0] = 0;
        }
        close = std::exchange (data.closeEditors, false);
        if (client && ! alive (client))
        {
            client = data.client = 0;
            close = true;
        }
        muted = data.muted;
        effectsStopped = data.effectsStopped;
        cablesOnly = data.cablesOnly;
        stop = data.stop;
        ticket = data.flush != data.completed ? data.flush : 0;
        editor = juce::String::fromUTF8 (data.editor, sizeof (data.editor));
        retry = juce::String::fromUTF8 (data.retry, sizeof (data.retry));
        data.editor[0] = data.retry[0] = 0;
        for (auto& cmd : data.voices)
            if (cmd.changed || (refreshRequested && cmd.source[0]))
            {
                voices[voiceCount++] = cmd;
                cmd.reset = cmd.changed = false;
            }
    }
    if (reset)
        routes.resetDropouts();
    if (cables && resetCable.startsWithChar ('!'))
        cables->retryProfile (resetCable.substring (1));
    else if (cables && resetCable.isNotEmpty())
        cables->resetCounters (resetCable == "*" ? juce::String() : resetCable);
    if (effectsStopped)
        routes.setEffectsStopped (true);
    if (muted != app.settings.muted)
    {
        app.settings.muted = muted;
        routes.applyMute();
    }
    if (! stop && (refreshRequested || pendingCableSync || (! cables && app.needsCables())))
    {
        if (retryListen.isEmpty() && pendingCableSync)
            retryListen = *pendingCableSync;
        syncCables (retryListen);
    }
    if (routes.cablesOnly && ! cablesOnly)
    {
        routes.cablesOnly = false;
        refreshRequested = true;
    }
    if (refreshRequested)
        reload();
    for (size_t i = 0; i < voiceCount; ++i)
    {
        const auto& cmd = voices[i];
        routes.setVoice (juce::String::fromUTF8 (cmd.source, sizeof (cmd.source)),
                         VoiceSpeed::Options::unpack (cmd.options), cmd.reset);
    }
    // Windows can report the old endpoint gone before the UI sends the new assignment.
    if (! client && ! routes.hasDevices() && ! app.needsCables())
        stop = true;
    // Apply pending device switches before a simultaneous master Start can pass a processed block.
    if (! effectsStopped)
        routes.setEffectsStopped (false);
    if (cables)
        cables->bypassProfiles (cablesOnly || effectsStopped || app.loadingPaused);
    if (editor.isNotEmpty() || retry.isNotEmpty())
        for (auto& route : routes.routes)
            if (route->isEnabled())
            {
                if (retry.isNotEmpty() && route->rack.indexOf (retry) >= 0)
                {
                    app.pluginCatalog = PluginCatalog::load (app.paths().catalog());
                    if (const auto result = route->loadEffect (retry); result.failed())
                        app.report (directPage, result.getErrorMessage());
                    else if (auto* effect = route->rack.find (retry))
                        effect->stateEdited = true;
                }
                if (editor.isNotEmpty())
                    route->openEditor (editor);
            }

    if (ticket || stop || close)
    {
        if (close || stop)
            for (auto& route : routes.routes)
                for (auto& effect : route->rack.effects)
                    if (effect->editorWindow)
                    {
                        effect->editorWindow.reset();
                        effect->markChanged();
                    }
        auto saved = routes.save();
        if (saved && cablesOnly && ! routes.cablesOnly)
        {
            routes.cablesOnly = true;
            routes.refresh();
            saved = std::ranges::none_of (routes.routes, [] (const auto& route) { return route->isActive(); });
        }
        const Lock lock (channel->mutex.get());
        if (lock)
        {
            if (! saved && cablesOnly)
                data.cablesOnly = false;
            data.saved = saved;
            if (ticket)
                data.completed = ticket;
            if (stop && saved)
            {
                stopTimer();
                juce::JUCEApplicationBase::quit();
                return;
            }
            data.stop = false;
        }
    }
    // Keep accumulating short peaks until the interface has read the preceding interval.
    if (client && ! pending)
        publish();
    else if (client && cables)
        cables->superviseProfiles(); // A pending UI snapshot must not suspend the watchdog.
    else if (! client)
    {
        if (cables)
            logCables (cables->readings());
        for (auto& route : routes.routes)
            route->host.takePeak();
    }
    if (! stop && ! app.simulatesCables())
        restoreAppOutputs();
    const auto interval = client ? intervalMs : 500;
    if (getTimerInterval() != interval)
        startTimer (interval);
}

void BackgroundAudio::updateOwnership (DirectRoute& route)
{
    auto& rack = route.rack;
    if (! route.isEnabled())
        for (auto& effect : rack.effects)
            effect->loadedInEngine = false;
    else if (std::any_of (rack.effects.begin(), rack.effects.end(), [] (const auto& effect) { return effect->isLoaded(); }))
    {
        // Detach processors from the draft's audio chain before destroying them.
        if (! rack.setRecords (rack.records()))
            return app.report (directPage, tr (Text::pluginStuck));
        routes.scheduleLoading();
    }
}

// Only the interface edits the list. The engine merges plugin parameters into the latest
// version by position ID, so a delayed save cannot undo a removal, move or bypass.
juce::Result BackgroundAudio::write()
{
    const Lock lock (channel->mutex.get());
    const auto file = app.paths().directDrafts();
    const auto failure = juce::Result::fail (tr (Text::engineFailed));
    if (! lock || ! channel->data)
        return failure;
    auto& data = *channel->data;
    if (! engine)
    {
        if (! readStates())
            return failure;
        auto result = routes.saveDrafts();
        if (result.wasOk())
            data.refresh = true;
        return result;
    }

    std::vector<DirectDraft> drafts;
    const auto status = DirectDrafts::load (file, drafts);
    if (status != DirectDrafts::Status::loaded && status != DirectDrafts::Status::recovered)
        return status == DirectDrafts::Status::missing ? juce::Result::ok() : failure;

    bool changed = false;
    for (auto& draft : drafts)
        for (auto& route : routes.routes)
        {
            if (! route->isEnabled() || draft.device.id != route->choice.id || draft.direction != route->direction)
                continue;
            for (size_t i = 0; i < draft.effects.size(); ++i)
            {
                auto& target = draft.effects[i];
                const auto* source = route->rack.find (target.id);
                if (! source || ! source->stateEdited)
                    continue;
                const auto apply = [&] (EffectRecord& record)
                {
                    record.state = source->record.state;
                    record.plugin = source->record.plugin;
                    record.suspended = source->record.suspended;
                };
                apply (target);
                changed = true;
                if (draft.groupId.isNotEmpty())
                    for (auto& peer : drafts)
                        if (&peer != &draft && peer.groupId == draft.groupId && peer.direction == draft.direction
                            && i < peer.effects.size() && peer.effects[i].plugin.isDuplicateOf (target.plugin))
                            apply (peer.effects[i]);
            }
        }
    if (! changed)
        return juce::Result::ok();
    auto result = DirectDrafts::save (file, drafts, status == DirectDrafts::Status::recovered);
    if (result.wasOk())
    {
        for (auto& route : routes.routes)
            for (auto& effect : route->rack.effects)
                effect->stateEdited = false;
        data.statesChanged = data.refresh = true;
    }
    return result;
}

bool BackgroundAudio::readStates()
{
    if (! channel->data->statesChanged)
        return true;
    std::vector<DirectDraft> drafts;
    if (DirectDrafts::load (app.paths().directDrafts(), drafts) != DirectDrafts::Status::loaded)
        return false;
    for (auto& draft : drafts)
        for (auto& route : routes.routes)
        {
            if (draft.device.id != route->choice.id || draft.direction != route->direction)
                continue;
            for (auto& record : draft.effects)
                if (auto* effect = route->rack.find (record.id); effect && ! effect->isLoaded())
                {
                    record.bypassed = effect->record.bypassed;
                    record.unloaded = effect->record.unloaded;
                    effect->record = std::move (record);
                }
        }
    channel->data->statesChanged = false;
    return true;
}

void BackgroundAudio::reload()
{
    std::vector<DirectDraft> drafts;
    const auto status = DirectDrafts::load (app.paths().directDrafts(), drafts);
    if (status != DirectDrafts::Status::loaded && status != DirectDrafts::Status::recovered)
        return routes.refresh();

    // Keep the host, editor and plugin instances alive across reconnects and unrelated edits.
    juce::StringArray seen;
    for (auto& draft : drafts)
    {
        const auto& id = draft.device.id;
        if (id.isEmpty() || ! seen.addIfNotAlreadyThere (id, true) || ! routes.setup.state (id).enabled)
            continue;
        const auto it = std::find_if (routes.routes.begin(), routes.routes.end(), [&] (const auto& route)
            { return route->choice.id == id && route->direction == draft.direction; });
        if (it == routes.routes.end())
        {
            routes.routes.push_back (std::make_unique<DirectRoute> (routes, std::move (draft)));
            continue;
        }
        auto& route = **it;
        route.groupId = draft.groupId;
        route.effectsOn = draft.effectsOn;
        auto& rack = route.rack;
        for (int i = rack.size(); --i >= 0;)
        {
            const auto& old = rack[i].record;
            const auto same = [&] (const auto& record)
            {
                return record.id == old.id && record.state == old.state && record.suspended == old.suspended
                    && record.plugin.isDuplicateOf (old.plugin);
            };
            if (std::none_of (draft.effects.begin(), draft.effects.end(), same))
            {
                // Never pass raw audio between removing a chain and loading its replacement.
                if (! draft.effects.empty() && ! route.host.isHeld())
                {
                    route.host.setHeld (true);
                    routes.scheduleLoading();
                }
                if (! rack.remove (old.id))
                    return app.report (directPage, tr (Text::pluginStuck));
            }
        }
        int index = 0;
        for (auto& record : draft.effects)
        {
            const auto previous = rack.indexOf (record.id);
            if (previous < 0)
                rack.insertRecord (std::move (record), index);
            else if ((previous != index && ! rack.move (record.id, index)) || ! rack.setBypassed (record.id, record.bypassed))
                return app.report (directPage, tr (Text::pluginStuck));
            else if (rack.setUnloaded (record.id, record.unloaded) && record.unloaded && rack[index].stateEdited)
            {
                // Closing an editor can commit parameters that were absent at the last flush.
                routes.dirty = true;
                routes.write (false);
            }
            ++index;
        }
        if (! rack.setAllBypassed (draft.bypassed))
            return app.report (directPage, tr (Text::pluginStuck));
        if (rack.nextToLoad())
            routes.scheduleLoading();
    }
    routes.refresh();
    std::erase_if (routes.routes, [] (const auto& route) { return ! route->isEnabled() && ! route->isActive(); });
}

void BackgroundAudio::syncCables (const juce::String& retryListen)
{
    CableStore::List list;
    CableOptions tuning;
    const auto status = CableStore::loadWhenIdle (app.paths().cables(), list, &tuning, &app.bindings);
    if (! status)
    {
        pendingCableSync = retryListen;
        return;
    }
    pendingCableSync.reset();
    app.cableFile = *status;
    if (app.cableFile != CableStore::Status::loaded)
        list.clear();
    std::erase_if (list, [] (const VirtualCable& cable) { return ! cable.enabled; });
    if (cables && list == app.cables && retryListen.isEmpty() && tuning == app.tuning)
        return;
    app.tuning = tuning;
    app.cables = std::move (list);
    if (app.cables.empty())
    {
        if (cables)
            logCables ({});
        return cables.reset();
    }
    if (! cables)
    {
        if (! app.simulatesCables() && cableService::installed())
            cables = std::make_unique<CableEngine> (CableEngine::Mode::client, juce::String());
        else
            cables = std::make_unique<CableEngine> (app.simulatesCables() ? std::optional (app.options.capturePrefix) : std::nullopt);
        bindOutputs();
    }
    cables->apply (app.cables, retryListen, tuning);
}

void BackgroundAudio::restoreAppOutputs()
{
    if (restoring.valid())
    {
        if (restoring.wait_for (std::chrono::seconds (0)) != std::future_status::ready)
            return;
        const auto events = restoring.get();
        if (! events.isEmpty())
        {
            ++app.outputRevision;
            Log journal (app.paths().root.getChildFile ("cables.log.txt"));
            for (const auto& event : events)
                if (! app.tuning.logLevel || event.contains (": failed to restore "))
                    journal.write (event);
        }
    }
    const auto now = juce::Time::getMillisecondCounter();
    if (! cables || app.bindings.empty() || (scannedAt && now - scannedAt < 4000))
        return;
    CableStore::Bindings ready;
    for (const auto& binding : app.bindings)
        if (std::ranges::any_of (lastReadings, [&] (const auto& r)
            { return r.state == CableEngine::State::ready && r.cable.id == binding.id
                  && std::ranges::find (app.cables, r.cable) != app.cables.end(); }))
            ready.push_back (binding);
    scannedAt = now;
    if (ready.empty())
        return;
    // Enumerating every Windows audio session must not block IPC or audio processing.
    restoring = std::async (std::launch::async, [file = app.paths().cables(), ready = std::move (ready)]
    {
        juce::StringArray events;
        for (bool capture : { false, true })
            if (std::ranges::any_of (ready, [capture] (const auto& b) { return b.capture == capture; }))
                if (const auto sessions = appOutputs::list (capture))
                    events.addArray (appOutputs::restore (file, ready, *sessions, appOutputs::assign));
        return events;
    });
}

void BackgroundAudio::logCables (const CableEngine::Readings& current)
{
    const auto now = juce::Time::getMillisecondCounter();
    if (! current.empty() && ! lastReadings.empty() && now - loggedAt < 500)
        return;
    loggedAt = now;
    Log journal (app.paths().root.getChildFile ("cables.log.txt"));
    const bool sample = ! app.tuning.logLevel && ! current.empty() && (! sampledAt || now - sampledAt >= 60000);
    if (sample) sampledAt = now;
    const auto skipped = cables->skipped();
    if (skipped != lastSkipped && app.tuning.logLevel <= 1)
        journal.write ("SAR skipped: " + juce::String (skipped));
    lastSkipped = skipped;
    for (const auto& prev : lastReadings)
        if (! app.tuning.logLevel && std::ranges::none_of (current, [&] (const auto& r) { return r.cable.id == prev.cable.id; }))
            journal.write (prev.cable.name + ": closed");
    for (const auto& r : current)
    {
        const auto old = std::ranges::find_if (lastReadings, [&] (const auto& prev)
            { return prev.instance == r.instance && prev.cable.id == r.cable.id; });
        const auto& d = r.stats;
        if (! sample && old != lastReadings.end() && old->state == r.state && old->playback == r.playback && old->recording == r.recording
            && old->stats.vst == d.vst && old->stats.breaks == d.breaks && old->stats.busy == d.busy
            && old->stats.repeats == d.repeats && old->stats.profileStatus == d.profileStatus
            && old->profileAttempts == r.profileAttempts && old->profileRecoveries == r.profileRecoveries
            && old->stats.late == d.late && old->listenFailed == r.listenFailed && old->cable == r.cable)
            continue;
        constexpr const char* states[] { "starting", "ready", "blocked", "failed", "test", "default output", "default input", "default both" };
        const auto previous = old != lastReadings.end() ? old->stats : CableEngine::Diagnostics {};
        const auto failure = r.state == CableEngine::State::failed || r.listenFailed || d.profileStatus < 0;
        const auto warning = CableEngine::isDefault (r.state) || r.state == CableEngine::State::blocked
            || d.busy > previous.busy || d.late > previous.late || d.repeats > previous.repeats;
        if (! failure && app.tuning.logLevel > (warning ? 1 : 0)) continue;
        journal.write (r.cable.name + ": " + states[static_cast<int> (r.state)]
            + (r.playback ? " render" : "") + (r.recording ? " capture" : "") + (d.vst ? " VST" : "")
            + (r.listenFailed ? " listen failed" : "") + " breaks=" + juce::String (d.breaks)
            + " busy=" + juce::String (d.busy) + " late=" + juce::String (d.late)
            + (d.repeats > previous.repeats ? " possible repeat=" + juce::String (d.repeats) : juce::String())
            + (d.profileStatus < 0 ? " profile failed=" + juce::String (-d.profileStatus) : juce::String())
            + (r.retrySeconds ? " retry_s=" + juce::String (r.retrySeconds) : juce::String())
            + (r.profileAttempts ? " attempt=" + juce::String (r.profileAttempts) : juce::String())
            + (r.profileRecoveries ? " recovered=" + juce::String (r.profileRecoveries) : juce::String())
            + (sample ? " sample skipped=" + juce::String (skipped) + " work_us=" + juce::String (cables->timing().workUs)
                         + " vst_pct=" + juce::String (d.load, 1) + " max_pct=" + juce::String (d.maxLoad, 1)
                         + " clip=" + juce::String (d.clipped) + " repeats=" + juce::String (d.repeats) : juce::String())
            + (d.busy > previous.busy ? " queue busy" : "") + (d.late > previous.late ? " late reply" : ""));
    }
    lastReadings = current;
}

void BackgroundAudio::bindOutputs()
{
    CableEngine::Outputs outputs;
    const bool useService = ! app.simulatesCables() && cableService::installed();
    for (const auto& route : routes.routes)
        if (route->isEnabled() && route->setup().installed && route->direction == EndpointDirection::render
            && route->isActive() && route->host.cableInsert() && route->chain().size() > 0)
        {
            auto id = route->liveDevice().id;
            if (useService)
            {
                const auto* device = app.endpoints().find (id, EndpointDirection::render);
                if (! device || ! device->sarId.startsWithIgnoreCase ("VstcOut"))
                    continue;
                id = device->sarId.substring (7);
            }
            outputs.emplace_back (id, route->host.cableInsert());
        }
    cables->setOutputs (std::move (outputs));
}

void BackgroundAudio::publish()
{
    // Leave the accumulated peaks untouched if the UI is still reading the channel.
    const Lock lock (channel->mutex.get(), 0);
    if (! lock)
        return;
    const auto snapshot = cables ? cables->readings() : CableEngine::Readings {};
    if (cables)
        logCables (snapshot);
    juce::var list (juce::Array<juce::var> {});
    if (cables)
    {
        juce::var row (new juce::DynamicObject());
        juce::var readings (juce::Array<juce::var> {});
        for (const auto& reading : snapshot)
        {
            const auto& d = reading.stats;
            readings.append (juce::Array<juce::var> { reading.cable.id, reading.cable.name, static_cast<int> (reading.state),
                                                       reading.instance, reading.peak, reading.playback, reading.recording,
                                                       reading.cable.listen ? static_cast<int> (*reading.cable.listen) : -1,
                                                       reading.listening, reading.listenFailed, reading.nameMismatch, reading.inputPeak,
                                                       reading.cable.formatValues(), reading.cable.processingValues(), reading.cable.mixValues(),
                                                       juce::Array<juce::var> { d.clipped, d.breaks, d.busy, d.late, d.left, d.right,
                                                           static_cast<int> (d.sourceFrames), static_cast<int> (d.sinkFrames),
                                                           static_cast<int> (d.sourceChannels), static_cast<int> (d.sinkChannels), d.vst,
                                                           d.native, d.processed, d.correction, d.tracking, d.load, d.maxLoad, d.ageMs, d.hostMs,
                                                           juce::Array<juce::var> { d.levels[0], d.levels[1], d.levels[2], d.levels[3],
                                                                                   d.levels[4], d.levels[5], d.levels[6], d.levels[7] },
                                                            d.profileStatus, d.latency, d.repeats,
                                                            static_cast<int> (reading.profileAttempts), static_cast<int> (reading.retrySeconds),
                                                             static_cast<int> (reading.profileRecoveries), reading.lastProfileError,
                                                             reading.profileUsage.cpu, reading.profileUsage.residentMiB,
                                                             static_cast<int> (reading.profileUsage.pid) },
                                                       reading.cable.ppm, reading.leftPeak, reading.rightPeak, reading.clippedChannels,
                                                       reading.cable.requireEffects, reading.cable.options() });
        }
        row.getDynamicObject()->setProperty ("sar", readings);
        row.getDynamicObject()->setProperty ("outputRevision", static_cast<juce::int64> (app.outputRevision));
        const auto timing = cables->timing();
        row.getDynamicObject()->setProperty ("missed", static_cast<juce::int64> (timing.skipped));
        row.getDynamicObject()->setProperty ("intervalUs", static_cast<juce::int64> (timing.longestUs));
        row.getDynamicObject()->setProperty ("workUs", static_cast<juce::int64> (timing.workUs));
        row.getDynamicObject()->setProperty ("catchUps", static_cast<juce::int64> (timing.catchUps));
        row.getDynamicObject()->setProperty ("timer", timing.timerRequested);
        row.getDynamicObject()->setProperty ("priorityFailed", timing.priorityFailed);
        row.getDynamicObject()->setProperty ("workers", static_cast<int> (timing.workers));
        row.getDynamicObject()->setProperty ("service", static_cast<int> (timing.servicePid));
        row.getDynamicObject()->setProperty ("startup", static_cast<int> (timing.startupMs));
        row.getDynamicObject()->setProperty ("uptime", timing.uptimeMs);
        row.getDynamicObject()->setProperty ("recoveries", static_cast<int> (timing.recoveries));
        list.append (row);
    }
    const auto host = hostSampler.read (GetCurrentProcess());
    for (const auto& route : routes.routes)
    {
        if (! route->isEnabled())
            continue;
        const auto stats = route->statistics();
        juce::var row (new juce::DynamicObject());
        auto& values = *row.getDynamicObject();
        values.setProperty ("id", route->choice.id);
        if (route->direction == EndpointDirection::capture)
        {
            values.setProperty ("mix", route->host.mixToken());
            values.setProperty ("receiving", route->host.receivingPackets());
            values.setProperty ("voice", route->host.voiceSpeed().status().pack());
        }
        values.setProperty ("link", static_cast<int> (stats.link));
        values.setProperty ("frames", stats.frames);
        if (stats.fromCable)
            values.setProperty ("fromCable", true);
        values.setProperty ("lost", stats.lost);
        values.setProperty ("latency", stats.latency);
        values.setProperty ("active", stats.active);
        values.setProperty ("load", stats.load);
        values.setProperty ("cpu", route->workerSampler.read (route->host.workerHandle(), true).cpu);
        values.setProperty ("hostCpu", host.cpu);
        values.setProperty ("hostMiB", host.residentMiB);
        values.setProperty ("hostPid", static_cast<int> (host.pid));
        values.setProperty ("peak", route->host.takePeak());
        values.setProperty ("rate", route->sampleRate);
        values.setProperty ("maximum", route->maximumFrames);
        const auto preparing = app.factoryTask && route->rack.indexOf (app.factoryId) >= 0;
        if (preparing)
            values.setProperty ("preparing", true);
        values.setProperty ("loading", preparing ? app.preparingPlugin() : route->loadingEffect());
        juce::var effects (juce::Array<juce::var> {});
        for (const auto& effect : route->rack.effects)
            effects.append (juce::Array<juce::var> { effect->record.id, effect->isLoaded(), effect->problem, static_cast<int> (effect->stateTransfer) });
        values.setProperty ("effects", effects);
        list.append (row);
    }
    const auto text = juce::JSON::toString (list, true);
    text.copyToUTF8 (channel->data->status, sizeof (Control::status));
    auto& delivery = channel->data->delivery;
    delivery = delivery == Delivery::requested ? Delivery::pending : Delivery::continuous;
    if (const auto& notice = app.notice (directPage); notice && notice->isError && notice->action == AppController::NoticeAction::none)
    {
        notice->text.copyToUTF8 (channel->data->error, sizeof (Control::error));
        app.dismissNotice (directPage);
    }
}

void BackgroundAudio::receiveCables (const juce::Array<juce::var>& rows)
{
    CableEngine::Readings readings;
    CableEngine::Timing timing;
    for (const auto& row : rows)
        if (const auto* items = row["sar"].getArray())
        {
            const auto number = [] (const juce::var& value) { return static_cast<unsigned> (static_cast<juce::int64> (value)); };
            app.outputRevision = number (row["outputRevision"]);
            timing = { number (row["missed"]), number (row["intervalUs"]), number (row["workUs"]),
                       number (row["catchUps"]), static_cast<bool> (row["timer"]),
                       static_cast<bool> (row["priorityFailed"]), number (row["workers"]),
                       number (row["service"]), number (row["startup"]), number (row["recoveries"]), row["uptime"] };
            for (const auto& item : *items)
            {
                // Older background processes omit the trailing fields.
                if (! item.isArray() || item.size() < 11 || (item.size() > 16 && (item.size() < 19 || item.size() > 22)))
                    continue;
                VirtualCable cable { item[1].toString(), item[0].toString() };
                if (item.size() >= 13 && ! cable.readFormat (item[12]))
                    continue;
                if (item.size() >= 14 && ! item[13].isVoid() && ! cable.readProcessing (item[13]))
                    continue;
                if (item.size() >= 15 && ! cable.readMix (item[14]))
                    continue;
                if (item.size() >= 19)
                    cable.ppm = item[16];
                if (item.size() >= 21)
                    cable.requireEffects = item[20];
                if (item.size() >= 22 && ! cable.readOptions (item[21]))
                    continue;
                const int listen = item[7];
                if (listen >= 0)
                    cable.listen = listen != 0;
                const int state = item[2];
                if (state < 0 || state > static_cast<int> (CableEngine::State::defaultBoth)
                    || std::ranges::none_of (app.cables, [&] (const auto& current) { return current.acceptsReading (cable); }))
                    continue;
                readings.push_back ({ cable, static_cast<CableEngine::State> (state), item[3], item[4], item[5], item[6],
                                      item[8], item[9], item[10], item.size() >= 12 ? static_cast<float> (item[11]) : -1.0f });
                if (item.size() >= 19)
                {
                    readings.back().leftPeak = item[17];
                    readings.back().rightPeak = item[18];
                    if (item.size() >= 20)
                        readings.back().clippedChannels = item[19];
                }
                if (item.size() >= 16 && item[15].isArray() && (item[15].size() == 11 || item[15].size() >= 20))
                {
                    const auto& d = item[15];
                    readings.back().stats = { d[0], d[1], d[2], d[3], d[4], d[5], number (d[6]), number (d[7]),
                                              number (d[8]), number (d[9]), d[10] };
                    if (d.size() >= 20)
                    {
                        auto& stats = readings.back().stats;
                        stats.native = d[11];
                        stats.processed = d[12];
                        stats.correction = d[13];
                        stats.tracking = d[14];
                        stats.load = d[15];
                        stats.maxLoad = d[16];
                        stats.ageMs = d[17];
                        stats.hostMs = d[18];
                        if (d.size() >= 22)
                        {
                            stats.profileStatus = d[20];
                            stats.latency = d[21];
                            if (d.size() >= 23) stats.repeats = number (d[22]);
                            if (d.size() >= 27)
                            {
                                auto& result = readings.back();
                                result.profileAttempts = number (d[23]);
                                result.retrySeconds = number (d[24]);
                                result.profileRecoveries = number (d[25]);
                                result.lastProfileError = d[26];
                                if (d.size() >= 30) result.profileUsage = { d[27], d[28], number (d[29]) };
                            }
                        }
                        if (d[19].isArray() && d[19].size() == 8)
                            for (int i = 0; i < 8; ++i)
                                stats.levels[static_cast<size_t> (i)] = d[19][i];
                    }
                }
            }
            break;
        }
    const bool wasDefault = app.hasDefaultCable();
    const auto previous = app.virtualCableStatus();
    app.cableReadings = std::move (readings);
    app.cableTiming = timing;
    if (wasDefault != app.hasDefaultCable() || previous != app.virtualCableStatus())
        app.sendChangeMessage();
}

void BackgroundAudio::receive()
{
    juce::String text;
    {
        const Lock lock (channel->mutex.get(), 0);
        if (! lock)
            return;
        if (! readStates())
            return failed();
        if (channel->data->error[0])
        {
            app.report (directPage, juce::String::fromUTF8 (channel->data->error, sizeof (Control::error)));
            channel->data->error[0] = 0;
        }
        auto& delivery = channel->data->delivery;
        if (delivery == Delivery::requested)
            return;
        if (delivery != Delivery::legacy)
            delivery = Delivery::requested;
        text = juce::String::fromUTF8 (channel->data->status, sizeof (Control::status));
    }
    const auto list = juce::JSON::parse (text);
    if (! list.isArray())
        return;
    if (! app.cables.empty())
        receiveCables (*list.getArray());
    bool changed = false;
    juce::StringArray disconnected;
    for (const auto& row : *list.getArray())
        for (auto& route : routes.routes)
        {
            if (! route->isEnabled() || route->choice.id != row["id"].toString())
                continue;
            auto& stats = route->remote;
            const auto link = static_cast<CaptureHost::Link> (static_cast<int> (row["link"]));
            const auto loading = row["loading"].toString();
            const bool preparing = row["preparing"];
            const int frames = row["frames"];
            const bool fromCable = row["fromCable"];
            if (! stats.fromCable && stats.frames > 0 && stats.link == CaptureHost::Link::connected && link == CaptureHost::Link::waiting)
                disconnected.add (route->choice.id);
            changed |= stats.fromCable != fromCable;
            changed |= stats.link != link || route->remoteLoading != loading || (stats.frames == 0) != (frames == 0);
            changed |= stats.preparing != preparing;
            stats = { link, frames, row["lost"], row["latency"], row["active"], row["load"], preparing,
                       row["peak"], juce::Time::getMillisecondCounter(), row["receiving"],
                       VoiceSpeed::Status::unpack (row["voice"]), fromCable };
            if (row.hasProperty ("cpu"))
            {
                stats.cpu = row["cpu"];
                stats.usage = { row["hostCpu"], row["hostMiB"], static_cast<unsigned> (static_cast<int> (row["hostPid"])) };
            }
            route->sampleRate = row["rate"];
            route->maximumFrames = row["maximum"];
            route->remoteLoading = loading;
            route->remoteMix = row["mix"].toString();
            if (const auto* effects = row["effects"].getArray())
                for (const auto& item : *effects)
                    if (item.size() == 4)
                        if (auto* effect = route->rack.find (item[0].toString()))
                        {
                            const bool loaded = item[1];
                            const auto problem = item[2].toString();
                            const auto transfer = static_cast<EffectInstance::StateTransfer> (static_cast<int> (item[3]));
                            changed |= effect->loadedInEngine != loaded || effect->problem != problem || effect->stateTransfer != transfer;
                            effect->stateTransfer = transfer;
                            effect->loadedInEngine = loaded;
                            effect->problem = problem;
                        }
        }
    if (changed)
        routes.changed();
    if (! disconnected.isEmpty())
        routes.checkAudio (false, disconnected);
}
