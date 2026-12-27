#include "app/BackgroundAudio.h"
#include "apo/CaptureSession.h"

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
    char status[256 * 1024 - sizeof (VoiceCommands)];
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

void BackgroundAudio::refresh()
{
    if (engine)
    {
        if (! channel->data)
            juce::JUCEApplicationBase::quit();
        else if (! isTimerRunning())
            startTimer (intervalMs);
        return;
    }

    if (routes.changingSetup)
        return;

    const bool needed = routes.hasDevices();
    if (needed && routes.paused && ! running())
        return;
    if (app.options.startupFolder != juce::File() && startup.isEnabled() != needed)
        if (const auto result = startup.setEnabled (needed); result.failed())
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
    id.copyToUTF8 (open ? data.editor : data.retry, sizeof (data.editor));
}

bool BackgroundAudio::flush (bool closeEditors, bool stop)
{
    if (engine || ! channel->data)
        return true;
    // Exit-all and updates may arrive before the child has attached to the mapping.
    if (stop && requested && requestedAt)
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
        requestedAt = 0;
        receive();
    }
    else if (! requestedAt || juce::Time::getMillisecondCounter() - requestedAt > 10000)
        failed();
}

void BackgroundAudio::runEngine()
{
    auto& data = *channel->data;
    bool refreshRequested, close, stop, muted, reset, effectsStopped, pending;
    unsigned ticket;
    juce::String editor, retry;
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
        reset = std::exchange (data.resetDropouts, false);
        close = std::exchange (data.closeEditors, false);
        if (client && ! alive (client))
        {
            client = data.client = 0;
            close = true;
        }
        muted = data.muted;
        effectsStopped = data.effectsStopped;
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
    if (effectsStopped)
        routes.setEffectsStopped (true);
    if (muted != app.settings.muted)
    {
        app.settings.muted = muted;
        routes.applyMute();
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
    if (! client && ! routes.hasDevices())
        stop = true;
    // Apply pending device switches before a simultaneous master Start can pass a processed block.
    if (! effectsStopped)
        routes.setEffectsStopped (false);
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
        const auto saved = routes.save();
        const Lock lock (channel->mutex.get());
        if (lock)
        {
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
    else if (! client)
        for (auto& route : routes.routes)
            route->host.takePeak();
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

void BackgroundAudio::publish()
{
    // Leave the accumulated peaks untouched if the UI is still reading the channel.
    const Lock lock (channel->mutex.get(), 0);
    if (! lock)
        return;
    juce::var list (juce::Array<juce::var> {});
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
        values.setProperty ("lost", stats.lost);
        values.setProperty ("latency", stats.latency);
        values.setProperty ("active", stats.active);
        values.setProperty ("load", stats.load);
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
            if (stats.frames > 0 && stats.link == CaptureHost::Link::connected && link == CaptureHost::Link::waiting)
                disconnected.add (route->choice.id);
            changed |= stats.link != link || route->remoteLoading != loading || (stats.frames == 0) != (frames == 0);
            changed |= stats.preparing != preparing;
            stats = { link, frames, row["lost"], row["latency"], row["active"], row["load"], preparing,
                       row["peak"], juce::Time::getMillisecondCounter(), row["receiving"],
                       VoiceSpeed::Status::unpack (row["voice"]) };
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
