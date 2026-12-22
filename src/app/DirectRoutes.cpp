#include "app/DirectRoutes.h"

#include "app/Strings.h"
#include "audio/Wasapi.h"

namespace
{

constexpr int loadingPauseMs = 20; // lets the window paint between two plugins
constexpr int saveDelayMs = 500;
constexpr auto quietSecondsBeforeCapture = 0.7;
constexpr juce::uint32 captureIntervalMs = 5000;

EndpointDirection directionOf (const juce::String& id)
{
    return id.startsWith ("{0.0.0.") ? EndpointDirection::render : EndpointDirection::capture;
}

bool hasOpenEditor (const EffectRack& rack)
{
    for (int i = 0; i < rack.size(); ++i)
        if (rack[i].editorWindow != nullptr)
            return true;
    return false;
}

} // namespace

// --- One device --------------------------------------------------------------------------------

DirectRoute::DirectRoute (DirectRoutes& routes, EndpointDirection flow, DeviceChoice device)
    : direction (flow), owner (routes), choice (std::move (device)), host (routes.prefix)
{
    host.setHeld (true);
    host.setMuted (direction == EndpointDirection::capture && routes.controller.appSettings().muted);
    host.onPrepare = [this] (double rate, int frames)
    {
        sampleRate = rate;
        maximumFrames = frames;
        rack.prepare (rate, frames);
    };
    host.onChange = [this] { owner.changed(); };
    rack.onRiskyStage = [this] (const char* stage, const EffectInstance* effect)
    {
        if (owner.onRiskyStage)
            owner.onRiskyStage (stage, effect);
    };
    rack.onEditorClosed = [this]
    {
        if (groupId.isNotEmpty() && rack.captureStates())
            owner.syncGroup (*this);
        owner.scheduleSave();
    };
}

DirectRoute::DirectRoute (DirectRoutes& routes, DirectDraft&& saved) : DirectRoute (routes, saved.direction, std::move (saved.device))
{
    profileId = saved.sourceProfile;
    groupId = saved.groupId;
    expanded = saved.expanded;
    rack.setRecords (std::move (saved.effects));
    rack.setAllBypassed (saved.bypassed);
}

DirectRoute::~DirectRoute()
{
    host.onChange = nullptr;
    const auto stopped = host.stop(); // before the plugins go
    jassertquiet (stopped);
}

DirectDraft DirectRoute::snapshot() const
{
    return { direction, choice, profileId, rack.records(), rack.isAllBypassed(), expanded, groupId };
}

void DirectRoute::edited (bool succeeded)
{
    if (! succeeded)
        owner.controller.report (tr (Text::pluginStuck));
    else if (groupId.isNotEmpty())
    {
        rack.captureStates();
        owner.syncGroup (*this);
    }
    owner.scheduleSave();
    owner.changed();
}

void DirectRoute::setExpanded (bool shouldBeExpanded)
{
    expanded = shouldBeExpanded;
    owner.scheduleSave();
}

void DirectRoute::chooseDevice (const Endpoint& endpoint)
{
    if (isEnabled() || owner.isChangingSetup() || endpoint.direction != direction)
        return;
    // An earlier draft must not take over a device from a running chain further down the list.
    if (owner.uses (endpoint.id))
        return owner.controller.report (tr (Text::captureDuplicate));
    choice = { endpoint.id, endpoint.name };
    owner.scheduleSave();
    owner.refresh();
}

void DirectRoute::unlink()
{
    groupId.clear();
    owner.scheduleSave();
    owner.changed();
}

juce::Result DirectRoute::copyProfile (const juce::String& id)
{
    if (id.isEmpty())
    {
        owner.setSourceProfile (*this, {});
        return juce::Result::ok();
    }
    Profile profile;
    if (id == owner.controller.activeProfileId())
        profile.effects = owner.controller.currentEffects();
    else
    {
        juce::String warning;
        if (const auto result = ProfileStore (owner.controller.paths().profiles()).load (id, profile, warning); result.failed())
            return result;
    }

    // A crash is traced back to one effect of one chain by its ID.
    for (auto& effect : profile.effects)
        effect.id = EffectRecord().id;

    host.setHeld (true);
    if (! rack.setRecords (std::move (profile.effects)))
        return juce::Result::fail (tr (Text::pluginStuck));

    profileId = id;
    rack.setAllBypassed (false);
    owner.scheduleLoading();
    edited();
    return juce::Result::ok();
}

void DirectRoute::addEffect (const juce::PluginDescription& plugin, int index)
{
    EffectRecord record;
    record.plugin = plugin;
    rack.insertRecord (std::move (record), index);
    owner.scheduleLoading();
    edited();
}

void DirectRoute::removeEffect (const juce::String& id) { edited (rack.remove (id)); }
void DirectRoute::moveEffect (const juce::String& id, int newIndex) { edited (rack.move (id, newIndex)); }
void DirectRoute::setBypassed (const juce::String& id, bool bypassed) { edited (rack.setBypassed (id, bypassed)); }
void DirectRoute::setAllBypassed (bool bypassed) { edited (rack.setAllBypassed (bypassed)); }

juce::Result DirectRoute::loadEffect (const juce::String& id)
{
    const auto result = owner.controller.loadFromCatalog (rack, id);
    if (result.wasOk())
        edited();
    else
        owner.changed();
    return result;
}

void DirectRoute::openEditor (const juce::String& id)
{
    const auto index = rack.indexOf (id);
    if (index < 0 || rack[index].record.suspended)
        return;
    if (! rack[index].isLoaded())
        loadEffect (id);
    rack.openEditor (id);
}

juce::String DirectRoute::loadingEffect() const
{
    const auto* next = isActive() && ! owner.paused ? rack.nextToLoad() : nullptr;
    return next != nullptr ? next->record.plugin.name : juce::String();
}

std::optional<Text> DirectRoute::setupProblem() const
{
    switch (setupState.obstacle)
    {
        case CaptureSetup::Obstacle::protectedAudio: return Text::captureProtected;
        case CaptureSetup::Obstacle::occupied:       return Text::captureOccupied;
        case CaptureSetup::Obstacle::effectsOff:     return Text::captureEffectsOff;
        case CaptureSetup::Obstacle::unknownDevice:  return {};
        case CaptureSetup::Obstacle::none:           break;
    }
    if (! setupState.outdated)
        return {};
    return setupState.installed ? Text::captureOutdated : Text::captureReset;
}

AppController::Status DirectRoute::status() const
{
    using Status = AppController::Status;
    if (link() == CaptureHost::Link::stuck)
        return Status::error;
    if (! isEnabled() || link() == CaptureHost::Link::off)
        return Status::stopped;

    const auto isMuted = direction == EndpointDirection::capture && owner.controller.appSettings().muted;
    if (link() == CaptureHost::Link::connected)
        return isMuted ? Status::muted : Status::running;
    if (owner.controller.endpoints().find (choice.id, direction) == nullptr)
        return Status::waiting;
    if (setupState.outdated || setupState.obstacle != CaptureSetup::Obstacle::none)
        return Status::error; // Windows may not load the effect, or an old one that does not understand us
    return isMuted ? Status::muted : Status::ready;
}

// --- All of them -------------------------------------------------------------------------------

DirectRoutes::DirectRoutes (AppController& appController, CaptureSetup::Places places, juce::String sessionPrefix)
    : controller (appController), setup (std::move (places)), prefix (std::move (sessionPrefix))
{
}

DirectRoutes::~DirectRoutes()
{
    stopTimer();
    onChange = nullptr;
    save();
}

void DirectRoutes::open (bool startPaused)
{
    std::vector<DirectDraft> drafts;
    paused = startPaused;
    fileStatus = DirectDrafts::load (controller.paths().directDrafts(), drafts);
    for (auto& draft : drafts)
        routes.push_back (std::make_unique<DirectRoute> (*this, std::move (draft)));
    addMissingRoutes();
    refresh();
}

void DirectRoutes::setPaused (bool shouldBePaused)
{
    paused = shouldBePaused;
    refresh();
}

juce::String DirectRoute::metrics() const
{
    if (link() != CaptureHost::Link::connected || sampleRate <= 0 || ! host.packetFrames())
        return {};
    const auto plugins = rack.latencySamples() * 1000.0 / sampleRate;
    return tr (Text::directMetrics, { juce::String (sampleRate, 0), juce::String (host.packetFrames()),
                                     juce::String (plugins, 1), juce::String (plugins + maximumFrames * 1000.0 / sampleRate, 1),
                                     juce::String (host.loadPercent(), 1), juce::String (lostPackets()) });
}

DirectRoutes::Summary DirectRoutes::summary() const
{
    Summary result;
    for (const auto& route : routes)
    {
        if (! route->isEnabled())
            continue;
        ++result.enabled;
        if (route->link() != CaptureHost::Link::connected)
            continue;

        if (route->direction == EndpointDirection::capture)
            ++result.inputs;
        else
            ++result.outputs;
        result.lost += route->lostPackets();
        result.activePlugins += route->rack.activeCount();

        const auto rate = route->sampleRate;
        const auto frames = route->host.packetFrames();
        if (rate <= 0 || frames <= 0)
            continue;

        // Independent chains run in parallel. Compare complete paths, never add their delays.
        const auto msPerFrame = 1000.0 / rate;
        const auto pluginMs = route->rack.latencySamples() * msPerFrame;
        result.lowestRate = result.lowestRate == 0 ? rate : std::min (result.lowestRate, rate);
        result.highestRate = std::max (result.highestRate, rate);
        result.longestPacketMs = std::max (result.longestPacketMs, frames * msPerFrame);
        result.maxPluginMs = std::max (result.maxPluginMs, pluginMs);
        result.maxTotalMs = std::max (result.maxTotalMs, pluginMs + route->maximumFrames * msPerFrame);
        result.maxLoadPercent = std::max<double> (result.maxLoadPercent, route->host.loadPercent());
    }
    return result;
}

bool DirectRoutes::uses (const juce::String& id) const
{
    return id.isNotEmpty() && std::any_of (routes.begin(), routes.end(), [&] (const auto& route)
        { return route->isEnabled() && route->device().id.equalsIgnoreCase (id); });
}

bool DirectRoutes::hasEnabled() const
{
    return std::any_of (routes.begin(), routes.end(), [] (const auto& route) { return route->isEnabled() && route->rack.size() > 0; });
}

AppController::Status DirectRoutes::status() const
{
    auto result = AppController::Status::stopped;
    for (const auto& route : routes)
        result = std::max (result, route->status());
    return result;
}

void DirectRoutes::applyMute()
{
    for (const auto& route : routes)
        route->host.setMuted (route->direction == EndpointDirection::capture && controller.appSettings().muted);
    refresh();
}

void DirectRoutes::suspendEffect (const juce::String& id)
{
    for (const auto& route : routes)
        if (route->rack.indexOf (id) >= 0)
        {
            route->rack.suspend (id);
            dirty = true;
        }
    write (false);
}

bool DirectRoutes::stop()
{
    paused = true;
    ++loadingTicket;
    auto stopped = true;
    for (const auto& route : routes)
        stopped = route->host.stop() && stopped;
    return stopped;
}

DirectRoute& DirectRoutes::add (EndpointDirection direction, DeviceChoice device)
{
    routes.push_back (std::make_unique<DirectRoute> (*this, direction, std::move (device)));
    auto& route = *routes.back();
    if (direction == EndpointDirection::capture)
        if (const auto result = route.copyProfile (controller.activeProfileId()); result.failed())
            controller.report (result.getErrorMessage());
    if (fileStatus == DirectDrafts::Status::missing)
        fileStatus = DirectDrafts::Status::loaded;
    scheduleSave();
    refresh();
    return route;
}

DirectRoute& DirectRoutes::linkDevice (DirectRoute& source)
{
    source.rack.captureStates();
    if (source.groupId.isEmpty())
        source.groupId = juce::Uuid().toString();
    auto draft = source.snapshot();
    draft.device = {};
    for (auto& effect : draft.effects)
        effect.id = EffectRecord().id;
    routes.push_back (std::make_unique<DirectRoute> (*this, std::move (draft)));
    scheduleSave();
    refresh();
    return *routes.back();
}

bool DirectRoutes::appendDrafts (std::vector<DirectDraft> drafts)
{
    if (isChangingSetup() || fileState() == FileState::unreadable || drafts.empty())
        return false;
    // Imported chains must never start processing an already configured device.
    for (const auto& draft : drafts)
        if (setup.state (draft.device.id).enabled)
            return false;
    const auto before = routes.size();
    for (auto& draft : drafts)
        routes.push_back (std::make_unique<DirectRoute> (*this, std::move (draft)));
    dirty = true;
    if (! save())
    {
        routes.resize (before);
        return false;
    }
    fileStatus = DirectDrafts::Status::loaded;
    refresh();
    return true;
}

void DirectRoutes::syncGroup (DirectRoute& source)
{
    // Each endpoint has its own sample clock and plugin instances.
    for (auto& peer : routes)
    {
        if (peer.get() == &source || peer->groupId != source.groupId || peer->direction != source.direction)
            continue;
        auto& target = peer->rack;
        auto same = target.size() == source.rack.size();
        for (int i = 0; same && i < target.size(); ++i)
        {
            const auto& a = target[i].record;
            const auto& b = source.rack[i].record;
            same = a.plugin.isDuplicateOf (b.plugin) && a.state == b.state && a.suspended == b.suspended;
        }
        bool ok = true;
        if (same)
        {
            for (int i = 0; i < target.size(); ++i)
                ok = target.setBypassed (target[i].record.id, source.rack[i].record.bypassed) && ok;
        }
        else
        {
            auto records = source.rack.records();
            for (auto& effect : records)
                effect.id = EffectRecord().id;
            peer->host.setHeld (true);
            ok = target.setRecords (std::move (records));
            scheduleLoading();
        }
        if (! ok || ! target.setAllBypassed (source.rack.isAllBypassed()))
            controller.report (tr (Text::pluginStuck));
        else
            peer->profileId = source.profileId;
    }
}

void DirectRoutes::remove (const DirectRoute& route)
{
    if (route.isEnabled())
        return;
    std::erase_if (routes, [&route] (const auto& candidate) { return candidate.get() == &route; });
    scheduleSave();
    refresh();
}

bool DirectRoutes::move (int from, int to)
{
    const auto size = static_cast<int> (routes.size());
    if (from == to || ! juce::isPositiveAndBelow (from, size) || ! juce::isPositiveAndBelow (to, size)
        || isChangingSetup() || fileState() == FileState::unreadable)
        return false;

    const auto first = routes.begin() + std::min (from, to);
    const auto last = routes.begin() + std::max (from, to) + 1;
    // The first occurrence owns the endpoint. Moving a row must never change its processing chain.
    const auto& source = routes[static_cast<size_t> (from)];
    const auto& id = source->device().id;
    if (id.isNotEmpty() && std::any_of (first, last, [&] (const auto& other)
        { return other != source && id.equalsIgnoreCase (other->device().id); }))
        return false;

    std::rotate (first, from < to ? first + 1 : last - 1, last);
    scheduleSave();
    changed();
    return true;
}

void DirectRoutes::refresh()
{
    juce::StringArray served;
    for (const auto& route : routes)
    {
        const auto& id = route->choice.id;
        const auto valid = id.isNotEmpty() && route->direction == directionOf (id);
        route->setupState = valid ? setup.state (id) : CaptureSetup::State();
        route->duplicate = valid && ! served.addIfNotAlreadyThere (id, true);

        if (route->isEnabled() && (! paused || (route->direction == EndpointDirection::capture && controller.appSettings().muted)))
        {
            if (! route->isActive())
            {
                route->host.setHeld (true);
                route->host.start (id);
                scheduleLoading();
            }
        }
        else if (! route->host.stop())
            controller.report (tr (Text::pluginStuck));
    }
    reportSetupProblems();
    changed();
}

void DirectRoutes::changed()
{
    if (onChange)
        onChange();
}

// --- Loading -----------------------------------------------------------------------------------

void DirectRoutes::scheduleLoading()
{
    ++loadingTicket;
    juce::Timer::callAfterDelay (loadingPauseMs, loadingStep());
}

std::function<void()> DirectRoutes::loadingStep()
{
    return [self = juce::WeakReference<DirectRoutes> (this), ticket = loadingTicket]
    {
        if (self != nullptr && self->loadingTicket == ticket && ! self->paused && self->loadNext())
            self->scheduleLoading();
    };
}

/** False when there is nothing left to do. A chain is heard once every effect has been tried. */
bool DirectRoutes::loadNext()
{
    for (const auto& route : routes)
    {
        if (! route->isActive())
        {
            if (route->rack.discardSpare())
                return true;
            continue;
        }

        if (auto* next = route->rack.nextToLoad())
        {
            if (! route->rack.nextIsSpare() && ! controller.prepareFactory (*next, loadingStep()))
                return false;
            route->rack.loadNext();
            changed();
            return true;
        }

        if (route->host.isHeld())
        {
            route->host.setHeld (false);
            juce::StringArray names;
            for (const auto& name : route->rack.namesNotLoaded())
                names.add (name);
            if (! names.isEmpty())
                controller.report (route->choice.label + ": " + tr (Text::effectsNotLoaded, { names.joinIntoString (", ") }));
            changed();
        }

        if (route->rack.discardSpare())
            return true;
    }

    return false;
}

// --- File --------------------------------------------------------------------------------------

DirectRoutes::FileState DirectRoutes::fileState() const noexcept
{
    if (fileStatus == DirectDrafts::Status::unreadable || fileStatus == DirectDrafts::Status::unsupported)
        return FileState::unreadable;
    if (lastSaveError.isNotEmpty())
        return FileState::saveFailed;
    if (fileStatus == DirectDrafts::Status::recovered)
        return FileState::recovered;
    return fileStatus == DirectDrafts::Status::missing ? FileState::fresh : FileState::ready;
}

void DirectRoutes::scheduleSave()
{
    dirty = true;
    startTimer (saveDelayMs);
}

void DirectRoutes::timerCallback()
{
    stopTimer();
    captureStates (false);
    write (true);
}

/** Only a chain that is being heard has to wait for a pause in speech. */
bool DirectRoutes::captureStates (bool alsoWhileTalking)
{
    for (const auto& route : routes)
    {
        const auto isHeard = (route->direction == EndpointDirection::render || ! controller.appSettings().muted)
                          && route->host.link() == CaptureHost::Link::connected && route->host.quietSeconds() < quietSecondsBeforeCapture;
        if ((alsoWhileTalking || ! isHeard) && (route->rack.hasUncapturedChanges() || hasOpenEditor (route->rack)))
            if (route->rack.captureStates())
            {
                dirty = true;
                if (route->groupId.isNotEmpty() && hasOpenEditor (route->rack))
                    syncGroup (*route);
            }
    }
    return dirty;
}

bool DirectRoutes::save()
{
    captureStates (true);
    const auto isSaved = write (false);
    changed();
    return isSaved;
}

void DirectRoutes::saveProfile (DirectRoute& route, const juce::String& newName)
{
    if (fileState() == FileState::unreadable)
        return;

    Profile profile;
    if (newName.isNotEmpty())
        profile.name = controller.uniqueProfileName (newName);
    else
    {
        const auto& profiles = controller.profiles();
        const auto found = std::find_if (profiles.begin(), profiles.end(), [&] (const auto& entry) { return entry.id == route.profileId; });
        if (found == profiles.end() || found->id == controller.activeProfileId())
            return;
        profile.id = found->id;
        profile.name = found->name;
    }

    route.rack.markAllChanged();
    if (! save())
        return;
    if (route.rack.hasUncapturedChanges())
        return controller.report (tr (Text::pluginStuck));

    profile.effects = route.rack.records();
    for (auto& effect : profile.effects)
        effect.id = EffectRecord().id;
    if (! controller.storeProfile (profile))
        return;

    setSourceProfile (route, profile.id);
    if (! write (false))
        return;
    controller.confirmProfileSaved (profile.name);
}

void DirectRoutes::setSourceProfile (DirectRoute& route, const juce::String& id)
{
    if (route.profileId == id)
        return;
    for (auto& peer : routes)
        if (peer.get() == &route || (route.groupId.isNotEmpty() && peer->groupId == route.groupId && peer->direction == route.direction))
            peer->profileId = id;
    scheduleSave();
    changed();
}

void DirectRoutes::forgetProfile (const juce::String& id)
{
    for (auto& route : routes)
        if (route->profileId == id)
        {
            route->profileId.clear();
            scheduleSave();
        }
}

void DirectRoutes::saveWhenQuiet()
{
    const auto now = juce::Time::getMillisecondCounter();
    if (lastSaveError.isEmpty() && now - lastCaptureMs > captureIntervalMs
        && std::any_of (routes.begin(), routes.end(), [] (const auto& route) { return route->rack.hasUncapturedChanges(); }))
    {
        lastCaptureMs = now;
        if (captureStates (false))
            write (true);
    }
    else if (dirty && lastSaveError.isNotEmpty() && ! isTimerRunning() && now - lastWriteMs > AppController::saveRetryMs)
        write (true);
}

bool DirectRoutes::write (bool isRetry)
{
    if (! dirty || fileState() == FileState::unreadable)
        return true;

    std::vector<DirectDraft> drafts;
    for (const auto& route : routes)
        drafts.push_back (route->snapshot());
    const auto before = fileState();
    const auto result = DirectDrafts::save (controller.paths().directDrafts(), drafts, fileStatus == DirectDrafts::Status::recovered);
    lastWriteMs = juce::Time::getMillisecondCounter();
    const auto isSaved = controller.noteSaved (result, lastSaveError, isRetry);
    if (isSaved)
    {
        dirty = false;
        if (fileStatus == DirectDrafts::Status::recovered)
            fileStatus = DirectDrafts::Status::loaded;
    }
    if (fileState() != before)
        changed();
    return isSaved;
}

// --- Setup -------------------------------------------------------------------------------------

juce::String DirectRoutes::nameOf (const CaptureSetup::Microphone& microphone) const
{
    const auto* endpoint = controller.endpoints().find (microphone.id, directionOf (microphone.id));
    return endpoint != nullptr ? endpoint->name : microphone.name;
}

/** The file of the chains may be lost, or belong to another folder. Such a microphone must not work unseen. */
void DirectRoutes::addMissingRoutes()
{
    juce::StringArray names;
    for (const auto& microphone : setup.enabled())
        if (microphone.isOurs && std::none_of (routes.begin(), routes.end(), [&microphone] (const auto& route)
                                               { return route->choice.id.equalsIgnoreCase (microphone.id) && route->direction == directionOf (microphone.id); }))
        {
            names.add (nameOf (microphone));
            routes.push_back (std::make_unique<DirectRoute> (*this, directionOf (microphone.id), DeviceChoice { microphone.id, names[names.size() - 1] }));
        }

    if (names.isEmpty())
        return;
    if (fileStatus == DirectDrafts::Status::missing)
        fileStatus = DirectDrafts::Status::loaded;
    controller.report (tr (Text::captureFound, { names.joinIntoString (", ") }), AppController::NoticeAction::none, false);
    scheduleSave();
}

void DirectRoutes::reportSetupProblems()
{
    if (changingSetup)
        return;

    juce::StringArray lines;
    for (const auto& route : routes)
        if (const auto problem = route->setupProblem(); route->isEnabled() && problem.has_value())
            lines.add (route->choice.label + ": " + tr (*problem));

    const auto previous = std::exchange (reportedProblem, lines.joinIntoString ("\n"));
    if (reportedProblem.isEmpty())
    {
        if (const auto& notice = controller.notice(); previous.isNotEmpty() && notice.has_value() && notice->text == previous)
            controller.dismissNotice();
    }
    else if (reportedProblem != previous)
        controller.report (reportedProblem, namesToRepair().isEmpty() ? AppController::NoticeAction::none : AppController::NoticeAction::repairMicrophones);
}

void DirectRoutes::setEnabled (const DirectRoute& route, bool shouldBeEnabled)
{
    if (route.choice.id.isNotEmpty() && ! route.duplicate && directionOf (route.choice.id) == route.direction)
        changeSetup (juce::StringArray (route.choice.id), juce::StringArray (route.choice.label), shouldBeEnabled);
}

juce::StringArray DirectRoutes::namesToRepair() const
{
    juce::StringArray names;
    for (const auto& route : routes)
        if (route->needsRepair())
            names.add (route->choice.label);
    return names;
}

void DirectRoutes::repair()
{
    juce::StringArray ids;
    for (const auto& route : routes)
        if (route->needsRepair())
            ids.add (route->choice.id);
    changeSetup (ids, namesToRepair(), true);
}

juce::StringArray DirectRoutes::namesEnabled() const
{
    juce::StringArray names;
    for (const auto& microphone : setup.enabled())
        names.add (nameOf (microphone));
    return names;
}

void DirectRoutes::disableAll()
{
    juce::StringArray ids;
    for (const auto& microphone : setup.enabled())
        ids.add (microphone.id);
    changeSetup (ids, namesEnabled(), false);
}

void DirectRoutes::changeSetup (const juce::StringArray& ids, const juce::StringArray& names, bool shouldBeEnabled)
{
    if (changingSetup || ids.isEmpty())
        return;
    if (shouldBeEnabled && controller.cableActive()
        && (ids.contains (controller.appSettings().input.id, true) || ids.contains (controller.appSettings().output.id, true)))
    {
        controller.report (tr (Text::captureTwice));
        return;
    }

    changingSetup = true;
    setupDevices = names.joinIntoString (", ");

    // Nobody can close the question of Windows for the user, so the thread must not hold up the end of the program.
    std::thread ([self = juce::WeakReference<DirectRoutes> (this), task = setup.changeTask (ids, shouldBeEnabled)]
    {
        const wasapi::ComScope com (COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); // for ShellExecuteEx
        juce::MessageManager::callAsync ([self, outcome = task()]
        {
            if (self != nullptr)
                self->setupFinished (outcome);
        });
    }).detach();
    changed();
}

void DirectRoutes::setupFinished (CaptureSetup::Outcome outcome)
{
    changingSetup = false;
    refresh();
    if (const auto text = describe (outcome); text.isNotEmpty())
        controller.report (text, AppController::NoticeAction::none, outcome.kind == CaptureSetup::Outcome::Kind::failed);
}

juce::String DirectRoutes::describe (CaptureSetup::Outcome outcome) const
{
    using Kind = CaptureSetup::Outcome::Kind;
    switch (outcome.kind)
    {
        case Kind::reconnect: return tr (Text::captureReconnect, { setupDevices });
        case Kind::failed:    return tr (Text::captureSetupFailed, { setupDevices, juce::String (outcome.code) });
        case Kind::blocked:   return tr (Text::captureSetupFailed, { setupDevices, "-" });
        case Kind::cancelled:
        case Kind::done:      break;
    }
    return {};
}
