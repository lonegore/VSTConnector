#include "app/DirectRoutes.h"

#include "app/BackgroundAudio.h"
#include "app/Strings.h"
#include "audio/CableService.h"
#include "audio/Wasapi.h"

namespace
{

constexpr int loadingPauseMs = 20; // lets the window paint between two plugins
constexpr auto directPage = AppController::Page::direct;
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
        if (groupId.isNotEmpty() && (! owner.background || ! owner.background->isEngine()) && rack.captureStates())
            owner.syncGroup (*this);
        owner.scheduleSave();
    };
}

DirectRoute::DirectRoute (DirectRoutes& routes, DirectDraft&& saved) : DirectRoute (routes, saved.direction, std::move (saved.device))
{
    profileId = saved.sourceProfile;
    groupId = saved.groupId;
    expanded = saved.expanded;
    effectsOn = saved.effectsOn;
    moveTarget = std::move (saved.moveTarget);
    if (moveTarget.isSet())
        finishMove();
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
    return { direction, choice, profileId, rack.records(), rack.isAllBypassed(), expanded, groupId, effectsOn, moveTarget };
}

bool DirectRoute::effectsStopped() const noexcept
{
    return ! effectsOn || owner.areEffectsStopped();
}

void DirectRoute::setEffectsOn (bool on)
{
    if (effectsOn == on || ! isEnabled() || ! owner.canToggleEffects() || owner.fileState() == DirectRoutes::FileState::unreadable)
        return;

    // The background host reads this switch from the device draft, independently of the shared rack.
    effectsOn = on;
    owner.dirty = true;
    if (! owner.write (false))
        effectsOn = ! on;
    host.setEffectsStopped (effectsStopped());
    owner.changed();
}

void DirectRoute::edited (bool succeeded)
{
    if (! succeeded)
        owner.controller.report (directPage, tr (Text::pluginStuck));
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
        return owner.controller.report (directPage, tr (Text::captureDuplicate));
    if (choice.id != endpoint.id)
        effectsOn = true;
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
void DirectRoute::setBypassed (const juce::String& id, bool bypassed)
{
    if (! bypassed && rack.setUnloaded (id, false, ! isEnabled()) && isActive())
        owner.scheduleLoading();
    edited (rack.setBypassed (id, bypassed));
}

void DirectRoute::setUnloaded (const juce::String& id, bool unloaded)
{
    if (unloaded && isEnabled() && owner.background && ! owner.background->flush())
        return;
    if (! rack.setUnloaded (id, unloaded, ! isEnabled()))
        return;
    if (! unloaded && isActive())
        owner.scheduleLoading();
    edited();
}

void DirectRoute::setAllBypassed (bool bypassed) { edited (rack.setAllBypassed (bypassed)); }

juce::Result DirectRoute::loadEffect (const juce::String& id)
{
    if (owner.background && ! owner.background->isEngine() && isEnabled())
    {
        owner.background->edit (id, false);
        return juce::Result::ok();
    }
    const auto result = owner.controller.loadFromCatalog (rack, id);
    if (result.wasOk())
    {
        if (owner.background && owner.background->isEngine())
            owner.scheduleSave();
        else
            edited();
    }
    else
        owner.changed();
    return result;
}

void DirectRoute::openEditor (const juce::String& id)
{
    const auto index = rack.indexOf (id);
    if (index < 0 || rack[index].record.suspended || rack[index].record.unloaded)
        return;
    if (owner.background && ! owner.background->isEngine() && isEnabled())
        return owner.background->edit (id, true);
    if (! rack[index].isLoaded())
        loadEffect (id);
    rack.openEditor (id);
}

juce::String DirectRoute::loadingEffect() const
{
    if (owner.background && ! owner.background->isEngine())
        return remoteLoading;
    const auto* next = isActive() && ! owner.paused ? rack.nextToLoad() : nullptr;
    return next != nullptr ? next->record.plugin.name : juce::String();
}

static juce::String problemFor (const CaptureSetup::State& state)
{
    switch (state.obstacle)
    {
        case CaptureSetup::Obstacle::occupied:
            if (state.joinOutput) return tr (Text::joinOutputHint);
            return state.conflictingEffects.isEmpty() ? tr (Text::captureOccupied)
                                                      : tr (Text::occupiedBy, { state.conflictingEffects });
        case CaptureSetup::Obstacle::effectsOff:     return tr (Text::captureEffectsOff);
        case CaptureSetup::Obstacle::unknownDevice:  return {};
        case CaptureSetup::Obstacle::none:           break;
    }
    if (! state.outdated)
        return {};
    return tr (state.installed ? Text::captureOutdated : Text::captureReset);
}

juce::String DirectRoute::setupProblem() const { return problemFor (setupState); }

bool DirectRoute::canMoveApo() const
{
    return isEnabled() && ! effectsOn && setupState.installed && ! setupState.outdated
        && setupState.obstacle == CaptureSetup::Obstacle::none && ! owner.isChangingSetup()
        && owner.fileState() != DirectRoutes::FileState::unreadable;
}

bool DirectRoute::checkMoveTarget (const Endpoint& endpoint) const
{
    if (! canMoveApo() || endpoint.direction != direction || choice.id.equalsIgnoreCase (endpoint.id))
        return false;
    const auto target = owner.setup.state (endpoint.id);
    auto problem = problemFor (target);
    if (! owner.controller.endpoints().find (endpoint.id, direction) || target.obstacle == CaptureSetup::Obstacle::unknownDevice)
        problem = tr (Text::captureUnavailable);
    else if (target.enabled || std::any_of (owner.routes.begin(), owner.routes.end(), [&] (const auto& other)
             { return other->choice.id.equalsIgnoreCase (endpoint.id); }))
        problem = tr (Text::captureDuplicate);
    if (problem.isEmpty())
        return true;
    owner.controller.report (directPage, endpoint.name + ": " + problem);
    return false;
}

void DirectRoute::moveApo (const Endpoint& endpoint)
{
    if (checkMoveTarget (endpoint))
        owner.changeSetup ({ choice.id, endpoint.id }, { choice.label, endpoint.name }, CaptureSetup::Action::move, this);
}

void DirectRoute::finishMove()
{
    // The setup helper can outlive the UI. The registry tells us which side of the transaction survived.
    if (directionOf (moveTarget.id) == direction && ! owner.setup.state (choice.id).enabled
        && owner.setup.state (moveTarget.id).installed)
    {
        if (isActive() && ! host.stop())
            owner.controller.report (directPage, tr (Text::pluginStuck));
        choice = moveTarget;
        remote = {};
        remoteMix.clear();
        remoteLoading.clear();
        sampleRate = maximumFrames = 0;
    }
    moveTarget = {};
}

AppController::Status DirectRoute::status() const
{
    using Status = AppController::Status;
    if (link() == CaptureHost::Link::stuck)
        return Status::error;
    if (! isEnabled() || link() == CaptureHost::Link::off)
        return Status::stopped;

    const auto isMuted = direction == EndpointDirection::capture && owner.controller.appSettings().muted;
    if (effectsStopped())
        return isMuted ? Status::muted : Status::stopped;
    if (link() == CaptureHost::Link::connected)
    {
        if (isMuted)
            return Status::muted;
        const auto frames = isActive() ? host.packetFrames() : remote.frames;
        return frames > 0 ? Status::running : Status::ready;
    }
    if (owner.controller.endpoints().find (liveDevice().id, direction) == nullptr)
        return Status::waiting;
    if (setupState.outdated || setupState.obstacle != CaptureSetup::Obstacle::none)
        return Status::error; // Windows may not load the effect, or an old one that does not understand us
    return isMuted ? Status::muted : Status::ready;
}

// --- All of them -------------------------------------------------------------------------------

DirectRoutes::DirectRoutes (AppController& appController, CaptureSetup::Places places, juce::String sessionPrefix)
    : controller (appController), setup (std::move (places)), prefix (std::move (sessionPrefix))
{
    if (controller.options.role != AppController::Role::local)
        background = std::make_unique<BackgroundAudio> (*this);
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
    checkAudio (false);
}

void DirectRoutes::setPaused (bool shouldBePaused)
{
    paused = shouldBePaused;
    refresh();
}

CaptureHost::Link DirectRoute::link() const noexcept
{
    return owner.background && ! owner.background->isEngine() && ! isActive() ? remote.link : host.link();
}

int DirectRoute::lostPackets() const noexcept
{
    return owner.background && ! owner.background->isEngine() ? remote.lost : host.lostPackets();
}

float DirectRoute::outputPeak() noexcept
{
    if (isActive())
        return host.takePeak();
    // Let the display decay if the engine stops sending status during a slow plugin call.
    return remote.link == CaptureHost::Link::connected && juce::Time::getMillisecondCounter() - remote.peakTime < 150
         ? remote.peak : 0.0f;
}

void DirectRoutes::showMeters (bool visible)
{
    if (metersVisible == visible)
        return;
    metersVisible = visible;
    if (! visible)
        closeMeterInput();
    if (background)
        background->showMeters (visible);
}

void DirectRoutes::closeMeterInput()
{
    meterClient.reset();
    meterId.clear();
    meterStarted = false;
}

void DirectRoutes::updateMeterInput (const DirectRoute* selected)
{
    if (! metersVisible || ! controller.options.openMeter || changingSetup || controller.appSettings().muted)
        return closeMeterInput();

    const auto* input = monitorInput (selected && selected->direction == EndpointDirection::capture
                                      ? selected->device().id : juce::String());
    if (! input || input->id == controller.audioEngine().monitoredInput())
        return closeMeterInput();

    if (meterId != input->id)
        closeMeterInput();

    for (const auto& route : routes)
        if (route->isEnabled() && route->device().id == input->id)
        {
            const auto receiving = route->isActive() ? route->host.receivingPackets() : route->remote.receiving;
            if (receiving)
            {
                // Once our client starts the stream, closing it here would make the meter pulse on and off.
                meterStarted = meterClient != nullptr;
                if (! meterStarted)
                    meterId.clear();
                return;
            }
            if (meterStarted)
                closeMeterInput();
            if (meterId.isEmpty())
            {
                // Attempt once per selection. Never keep asking Windows after a permission or device error.
                meterId = input->id;
                meterClient = controller.options.openMeter (meterId);
            }
            return;
        }
}

DirectRoute::Statistics DirectRoute::statistics() const
{
    if (! effectsStopped() && owner.background && ! owner.background->isEngine())
        return remote;
    Statistics stats { link(), isActive() ? host.packetFrames() : remote.frames, lostPackets() };
    stats.fromCable = isActive() ? host.usingCable() : remote.fromCable;
    if (! effectsStopped())
    {
        stats.latency = rack.latencySamples();
        stats.active = rack.activeCount();
        stats.load = host.loadPercent();
    }
    return stats;
}

juce::String DirectRoute::metrics() const
{
    const auto stats = statistics();
    if (stats.link != CaptureHost::Link::connected || sampleRate <= 0 || ! stats.frames)
        return {};
    const auto plugins = stats.latency * 1000.0 / sampleRate;
    const auto delay = stats.bufferedFrames (maximumFrames) * 1000.0 / sampleRate;
    return tr (stats.fromCable ? Text::cableMetrics : Text::directMetrics,
               { juce::String (sampleRate, 0), juce::String (stats.frames), juce::String (plugins, 1),
                 juce::String (plugins + delay, 1), juce::String (stats.load, 1), juce::String (stats.lost) });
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
        const auto stats = route->statistics();
        result.lost += stats.lost;
        result.activePlugins += stats.active;

        const auto rate = route->sampleRate;
        const auto frames = stats.frames;
        if (rate <= 0 || frames <= 0)
            continue;

        // Independent chains run in parallel. Compare complete paths, never add their delays.
        const auto msPerFrame = 1000.0 / rate;
        const auto pluginMs = stats.latency * msPerFrame;
        result.lowestRate = result.lowestRate == 0 ? rate : std::min (result.lowestRate, rate);
        result.highestRate = std::max (result.highestRate, rate);
        result.longestPacketMs = std::max (result.longestPacketMs, frames * msPerFrame);
        result.maxPluginMs = std::max (result.maxPluginMs, pluginMs);
        result.maxTotalMs = std::max (result.maxTotalMs, pluginMs + stats.bufferedFrames (route->maximumFrames) * msPerFrame);
        result.maxLoadPercent = std::max (result.maxLoadPercent, stats.load);
    }
    return result;
}

void DirectRoutes::resetDropouts()
{
    if (background && ! background->isEngine() && ! paused)
        return background->updateControls (true);
    for (const auto& route : routes)
        route->host.resetDropouts();
}

const Endpoint* DirectRoutes::monitorInput (const juce::String& preferredId) const
{
    if (paused)
        return nullptr;
    const Endpoint* input = nullptr;
    for (const auto& route : routes)
    {
        const auto& id = route->device().id;
        if (route->direction != EndpointDirection::capture || ! route->isEnabled()
            || (preferredId.isNotEmpty() && preferredId != id))
            continue;
        // Never guess which of several microphones the user meant.
        if (input || ! route->setup().installed || route->setup().outdated || route->setup().obstacle != CaptureSetup::Obstacle::none
            || route->link() == CaptureHost::Link::off || route->link() == CaptureHost::Link::stuck)
            return nullptr;
        input = controller.endpoints().find (id, EndpointDirection::capture);
        if (! input)
            return nullptr;
    }
    return input;
}

bool DirectRoutes::uses (const juce::String& id) const
{
    return id.isNotEmpty() && std::any_of (routes.begin(), routes.end(), [&] (const auto& route)
        { return route->isEnabled() && route->liveDevice().id.equalsIgnoreCase (id); });
}

bool DirectRoutes::hasEnabled() const
{
    return std::any_of (routes.begin(), routes.end(), [] (const auto& route) { return route->isEnabled() && route->rack.size() > 0; });
}

bool DirectRoutes::hasDevices() const
{
    return std::any_of (routes.begin(), routes.end(), [] (const auto& route) { return route->isEnabled(); });
}

bool DirectRoutes::stopBackground()
{
    return ! background || background->flush (true, true);
}

bool DirectRoutes::stopForExit (bool stopCables)
{
    const bool service = ! controller.simulatesCables() && cableService::installed();
    // Without a service, the background process itself owns the active SAR pairs.
    if (! stopCables && controller.needsCables() && ! service)
        return ! background || background->flush (true, false, true);
    if (! stopBackground())
        return false;
    if (stopCables && service && ! cableService::pauseCables (true))
    {
        controller.report (AppController::Page::virtualCable, tr (Text::cablePauseFailed));
        refresh();
        return false;
    }
    return true;
}

AppController::Status DirectRoutes::status() const
{
    if (const auto& notice = controller.notice (directPage); notice && notice->action == AppController::NoticeAction::recoverAudio)
        return AppController::Status::error;
    auto result = AppController::Status::stopped;
    for (const auto& route : routes)
        result = std::max (result, route->status());
    return result;
}

void DirectRoutes::setEffectsStopped (bool stopped)
{
    if (effectsStopped == stopped)
        return;
    effectsStopped = stopped;
    if (background && ! background->isEngine())
        background->updateControls();
    else
        for (const auto& route : routes)
            route->host.setEffectsStopped (route->effectsStopped());
    changed();
}

void DirectRoutes::applyMute()
{
    if (controller.appSettings().muted)
        closeMeterInput();
    if (background && ! background->isEngine() && ! paused)
        return background->updateControls();
    for (const auto& route : routes)
        route->host.setMuted (route->direction == EndpointDirection::capture && controller.appSettings().muted);
    if (paused || ! background)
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
    closeMeterInput();
    if (background && ! background->isEngine())
        background->flush (true);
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
            controller.report (directPage, result.getErrorMessage());
    if (fileStatus == DirectDrafts::Status::missing)
        fileStatus = DirectDrafts::Status::loaded;
    scheduleSave();
    refresh();
    return route;
}

DirectRoute& DirectRoutes::linkDevice (DirectRoute& source)
{
    if (background)
        background->flush();
    source.rack.captureStates();
    if (source.groupId.isEmpty())
        source.groupId = juce::Uuid().toString();
    auto draft = source.snapshot();
    draft.device = {};
    draft.effectsOn = true;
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
            {
                const auto& id = target[i].record.id;
                const auto& record = source.rack[i].record;
                ok = target.setBypassed (id, record.bypassed) && ok;
                target.setUnloaded (id, record.unloaded);
            }
            if (peer->isActive() && target.nextToLoad())
                scheduleLoading();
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
            controller.report (directPage, tr (Text::pluginStuck));
        else
            peer->profileId = source.profileId;
    }
}

void DirectRoutes::remove (const DirectRoute& route)
{
    if (route.isEnabled() || changingSetup)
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
    const bool remote = background && ! background->isEngine();
    // Safe start can silence the microphone even when the crashed engine must stay off.
    const bool muteLocally = remote && controller.loadingPaused && controller.appSettings().muted && ! background->running();
    for (const auto& route : routes)
    {
        const auto& id = route->choice.id;
        const auto valid = id.isNotEmpty() && route->direction == directionOf (id);
        route->setupState = valid ? setup.state (id) : CaptureSetup::State();
        route->duplicate = valid && ! served.addIfNotAlreadyThere (id, true);
        // Keep APO ownership and the saved chain on the original ID. Only the cable insert follows SAR.
        const auto previous = route->replacement.id;
        route->replacement = {};
        route->alternate = false;
        const auto& catalog = controller.endpoints();
        if (route->isEnabled() && route->direction == EndpointDirection::render && ! catalog.find (id, route->direction)
            && ! controller.simulatesCables())
        {
            const auto identity = EndpointCatalog::savedOutputIdentity (id);
            if (const auto* target = catalog.replacementOutput (id, identity))
            {
                route->alternate = true;
                const auto allowed = std::ranges::any_of (controller.virtualCables(), [&] (const auto& c)
                {
                    return c.enabled && identity.equalsIgnoreCase ("VstcOut" + c.id) && c.range.selected().count <= 2;
                });
                if (allowed && route->setupState.installed && ! route->setupState.outdated
                    && ! setup.state (target->id).enabled && ! std::ranges::any_of (routes, [&] (const auto& other)
                    {
                        return other->choice.id.equalsIgnoreCase (target->id)
                            || (other != route && other->direction == route->direction
                                && EndpointCatalog::savedOutputIdentity (other->choice.id).equalsIgnoreCase (identity));
                    }))
                    route->replacement = { target->id, target->name };
            }
        }
        if (previous != route->replacement.id && route->followsCable())
            controller.log.write ("SAR: " + id + " -> " + route->replacement.id + " (cable insert)");

        if (remote)
        {
            if (! route->isEnabled())
            {
                route->remote = {};
                route->remoteMix.clear();
                route->remoteLoading.clear();
            }
            background->updateOwnership (*route);
            if (! muteLocally)
            {
                if (route->isActive())
                    route->host.stop();
                continue;
            }
        }
        if (! cablesOnly && route->isEnabled() && (! paused || (route->direction == EndpointDirection::capture && controller.appSettings().muted)))
        {
            route->host.setEffectsStopped (route->effectsStopped());
            if (! route->isActive())
            {
                route->host.beginStartup();
                route->host.start (id);
                scheduleLoading();
            }
        }
        else if (! route->host.stop())
            controller.report (directPage, tr (Text::pluginStuck));
    }
    if (! changingSetup && (! background || remote))
        controller.updateCableLoading();
    if (background)
        background->refresh();
    reportSetupProblems();
    changed();
}

void DirectRoutes::changed()
{
    if (onChange)
        onChange();
}

// --- Loading -----------------------------------------------------------------------------------

juce::String DirectRoutes::loadingEffect() const
{
    juce::String pending;
    for (const auto& route : routes)
    {
        if (route->remote.preparing)
            return route->remoteLoading;
        if (pending.isEmpty())
            pending = route->loadingEffect();
    }
    return pending;
}

bool DirectRoutes::setVoice (const juce::String& id, VoiceSpeed::Options value, bool reset)
{
    for (auto& route : routes)
        if (route->direction == EndpointDirection::capture && route->device().id == id && route->isEnabled())
        {
            if (background && ! background->isEngine())
                return background->setVoice (id, value, reset);
            route->host.voiceSpeed().configure (value);
            if (reset)
                route->host.voiceSpeed().reset();
            return true;
        }
    return false;
}

void DirectRoutes::scheduleLoading()
{
    ++loadingTicket;
    // The engine has no main window to repaint. Yield between instances without a fixed pause.
    if (background && background->isEngine())
        juce::MessageManager::callAsync (loadingStep());
    else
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

/** Take one plugin per device per round. Keep JUCE instantiation on the message thread. */
bool DirectRoutes::loadNext()
{
    size_t selected = routes.size();
    int priority = -1;
    for (size_t step = 0; step < routes.size(); ++step)
    {
        const auto index = (nextRoute + step) % routes.size();
        const auto& route = routes[index];
        if (! route->isActive())
            continue;

        if (const auto* next = route->rack.nextToLoad())
        {
            const auto audible = ! route->effectsStopped() && ! route->rack.isAllBypassed() && ! next->record.bypassed;
            // Finish a primed factory even if a switch changed while its worker was running.
            const auto primed = controller.readyFactoryPath.isNotEmpty() && next->record.id == controller.factoryId;
            const int rank = primed ? 2 : audible ? 1 : 0;
            if (rank > priority)
            {
                selected = index;
                priority = rank;
            }
            continue;
        }

        if (route->host.isHeld() || route->host.isStartingChain())
        {
            route->host.setHeld (false);
            juce::StringArray names;
            for (const auto& name : route->rack.namesNotLoaded())
                names.add (name);
            if (! names.isEmpty())
                controller.report (directPage, route->choice.label + ": " + tr (Text::effectsNotLoaded, { names.joinIntoString (", ") }));
            changed();
        }
    }

    if (selected == routes.size())
    {
        for (const auto& route : routes)
            if (route->rack.discardSpare())
                return true;
        return false;
    }

    auto& rack = routes[selected]->rack;
    if (! rack.nextIsSpare() && ! controller.prepareFactory (*rack.nextToLoad(), loadingStep()))
        return false;
    nextRoute = selected + 1;
    rack.loadNext();
    changed();
    return true;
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
    startTimer (background && ! background->isEngine() && hasDevices() ? 50 : saveDelayMs);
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
        const auto isHeard = ! route->effectsStopped() && (route->direction == EndpointDirection::render || ! controller.appSettings().muted)
                          && route->host.link() == CaptureHost::Link::connected && route->host.quietSeconds() < quietSecondsBeforeCapture;
        if ((alsoWhileTalking || ! isHeard) && (route->rack.hasUncapturedChanges() || hasOpenEditor (route->rack)))
            if (route->rack.captureStates())
            {
                dirty = true;
                if (route->groupId.isNotEmpty() && hasOpenEditor (route->rack) && (! background || ! background->isEngine()))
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
    if (background && ! background->flush())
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
        return controller.report (directPage, tr (Text::pluginStuck));

    profile.effects = route.rack.records();
    for (auto& effect : profile.effects)
        effect.id = EffectRecord().id;
    if (! controller.storeProfile (profile, directPage))
        return;

    setSourceProfile (route, profile.id);
    if (! write (false))
        return;
    controller.confirmProfileSaved (profile.name, directPage);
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

juce::Result DirectRoutes::saveDrafts() const
{
    std::vector<DirectDraft> drafts;
    for (const auto& route : routes)
        drafts.push_back (route->snapshot());
    return DirectDrafts::save (controller.paths().directDrafts(), drafts, fileStatus == DirectDrafts::Status::recovered);
}

bool DirectRoutes::write (bool isRetry)
{
    if (! dirty || fileState() == FileState::unreadable)
        return true;

    const auto before = fileState();
    const auto result = background ? background->write() : saveDrafts();
    lastWriteMs = juce::Time::getMillisecondCounter();
    const auto isSaved = controller.noteSaved (result, lastSaveError, isRetry, directPage);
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
    controller.report (directPage, tr (Text::captureFound, { names.joinIntoString (", ") }), AppController::NoticeAction::none, false);
    scheduleSave();
}

void DirectRoutes::reportSetupProblems()
{
    if (changingSetup)
        return;

    juce::StringArray lines;
    for (const auto& route : routes)
        if (const auto problem = route->setupProblem(); route->isEnabled() && problem.isNotEmpty())
            lines.add (route->choice.label + ": " + problem);

    const auto previous = std::exchange (reportedProblem, lines.joinIntoString ("\n"));
    if (reportedProblem.isEmpty())
    {
        if (const auto& notice = controller.notice (directPage); previous.isNotEmpty() && notice && notice->text == previous)
            controller.dismissNotice (directPage);
    }
    else if (reportedProblem != previous)
        controller.report (directPage, reportedProblem, namesToRepair().isEmpty() ? AppController::NoticeAction::none : AppController::NoticeAction::repairMicrophones);
}

void DirectRoutes::changeDevice (const DirectRoute& route, CaptureSetup::Action action)
{
    if (route.choice.id.isNotEmpty() && ! route.duplicate && directionOf (route.choice.id) == route.direction)
        changeSetup (juce::StringArray (route.choice.id), juce::StringArray (route.choice.label), action);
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
    changeSetup (ids, namesToRepair(), CaptureSetup::Action::install);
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
    changeSetup (ids, namesEnabled(), CaptureSetup::Action::uninstall);
}

bool DirectRoutes::canCheckAudio() const
{
    return ! changingSetup && ! checkingAudio && controller.options.role != AppController::Role::engine
        && controller.options.captureSetup.checkStream
        && std::any_of (routes.begin(), routes.end(), [] (const auto& route) { return route->isEnabled() && route->setupState.installed; });
}

void DirectRoutes::checkAudio (bool manual, const juce::StringArray& disconnected)
{
    if (! canCheckAudio())
        return;
    std::vector<DeviceChoice> devices;
    for (const auto& route : routes)
        if (route->isEnabled() && route->setupState.installed && (disconnected.isEmpty() || disconnected.contains (route->choice.id)))
            devices.push_back (route->choice);
    if (devices.empty())
        return;

    checkingAudio = true;
    using NoticeAction = AppController::NoticeAction;
    if (manual)
        controller.report (directPage, tr (Text::checkingAudio), NoticeAction::none, false);
    const auto& notice = controller.notice (directPage);
    const auto serial = notice ? notice->serial : 0;
    std::thread ([self = juce::WeakReference<DirectRoutes> (this), probe = setup, devices = std::move (devices),
                  generation = ++checkGeneration, manual, serial]
    {
        const wasapi::ComScope com (COINIT_MULTITHREADED);
        DeviceChoice problem;
        juce::uint32 error = 0;
        int opened = 0;
        for (const auto& device : devices)
        {
            auto code = probe.checkStream (device.id);
            if (code == CaptureSetup::graphFailure)
            {
                juce::Thread::sleep (500); // a graph may still be rebuilding after setup
                code = probe.checkStream (device.id);
            }
            if (! code)
                ++opened;
            else if (! error || (error != CaptureSetup::graphFailure && code == CaptureSetup::graphFailure))
            {
                error = code;
                problem = device;
            }
        }
        juce::MessageManager::callAsync ([self, generation, manual, serial, opened, problem, error]
        {
            if (! self || generation != self->checkGeneration)
                return;
            self->checkingAudio = false;
            auto& app = self->controller;
            const auto& current = app.notice (directPage);
            if (current && current->serial != serial)
                return;
            if (error == CaptureSetup::graphFailure && self->uses (problem.id))
                app.report (directPage, tr (Text::graphFailed, { problem.label }), NoticeAction::recoverAudio, true, problem);
            else if (manual && current)
            {
                if (error)
                    app.report (directPage, tr (Text::audioCheckFailed, { problem.label, "0x" + juce::String::toHexString (error).toUpperCase() }));
                else
                    app.report (directPage, tr (Text::audioChecked, { juce::String (opened) }), NoticeAction::none, false);
            }
        });
    }).detach();
}

void DirectRoutes::recoverAudio (int serial)
{
    const auto& notice = controller.notice (directPage);
    if (! notice || notice->serial != serial || notice->action != AppController::NoticeAction::recoverAudio)
        return;
    const auto target = notice->restartTarget;
    if (target.isSet() && uses (target.id))
        changeSetup ({ target.id }, { target.label }, CaptureSetup::Action::restartAudio);
}

void DirectRoutes::changeSetup (const juce::StringArray& ids, const juce::StringArray& names, CaptureSetup::Action action, DirectRoute* moving)
{
    if (changingSetup || ids.isEmpty() || (action == CaptureSetup::Action::move) != (moving != nullptr))
        return;
    if (action != CaptureSetup::Action::uninstall && controller.cableActive()
        && (ids.contains (controller.appSettings().input.id, true) || ids.contains (controller.appSettings().output.id, true)))
    {
        controller.report (directPage, tr (Text::captureTwice));
        return;
    }

    const auto restarting = action == CaptureSetup::Action::restartEndpoint || action == CaptureSetup::Action::restartAudio;
    if (! restarting && background && ! background->flush (true))
        return;
    if (moving)
    {
        moving->moveTarget = { ids[1], names[1] };
        dirty = true;
    }
    if (! restarting && (background || moving) && ! save())
    {
        if (moving)
            moving->moveTarget = {};
        return;
    }
    ++checkGeneration;
    checkingAudio = false;
    if (const auto& notice = controller.notice (directPage); notice && (notice->action == AppController::NoticeAction::restartDevice
        || notice->action == AppController::NoticeAction::recoverAudio || notice->text == tr (Text::checkingAudio)))
        controller.dismissNotice (directPage);
    if (const auto& input = controller.audioEngine().monitoredInput(); input.isNotEmpty() && (ids.contains (input, true) || action == CaptureSetup::Action::restartAudio))
        controller.setListening (false);
    changingSetup = true;
    closeMeterInput();
    const DeviceChoice target { ids.size() == 1 ? ids[0] : juce::String(), names.joinIntoString (", ") };

    // Nobody can close the question of Windows for the user, so the thread must not hold up the end of the program.
    std::thread ([self = juce::WeakReference<DirectRoutes> (this), task = setup.changeTask (ids, action), target, action]
    {
        const wasapi::ComScope com (COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); // for ShellExecuteEx
        juce::MessageManager::callAsync ([self, outcome = task(), target, action]
        {
            if (self != nullptr)
                self->setupFinished (outcome, target, action);
        });
    }).detach();
    changed();
}

void DirectRoutes::setupFinished (CaptureSetup::Outcome outcome, DeviceChoice target, CaptureSetup::Action action)
{
    using Kind = CaptureSetup::Outcome::Kind;
    if (action == CaptureSetup::Action::move)
        for (auto& route : routes)
            if (route->moveTarget.isSet())
            {
                if (outcome.kind == Kind::reconnect && (outcome.code == 1 || outcome.code == 2))
                    target = outcome.code == 1 ? route->choice : route->moveTarget;
                route->finishMove();
                dirty = true;
                write (false);
                break;
            }
    changingSetup = false;
    refresh();

    using NoticeAction = AppController::NoticeAction;
    const auto endpointName = [&]
    {
        return tr (directionOf (target.id) == EndpointDirection::capture ? Text::input : Text::output) + " · " + target.label;
    };
    switch (outcome.kind)
    {
        case Kind::reconnect:
            if (target.isSet())
                controller.report (directPage, tr (Text::restartPrompt, { endpointName() }), NoticeAction::restartDevice, false, target);
            else
                controller.report (directPage, tr (Text::captureReconnect, { target.label }), NoticeAction::none, false);
            checkAudio (false);
            break;
        case Kind::failed:
        case Kind::blocked:
            if (action == CaptureSetup::Action::restartAudio)
                controller.report (directPage, tr (Text::restartAudioFailed, { juce::String (outcome.code) }));
            else if (action == CaptureSetup::Action::restartEndpoint)
                controller.report (directPage, tr (Text::restartFailed, { endpointName() }));
            else
                controller.report (directPage, tr (Text::captureSetupFailed, { target.label, outcome.kind == Kind::failed ? juce::String (outcome.code) : "-" }),
                                   NoticeAction::none, outcome.kind == Kind::failed);
            break;
        case Kind::cancelled:
            if (action == CaptureSetup::Action::restartAudio)
                checkAudio (false);
            break;
        case Kind::done:
            checkAudio (action == CaptureSetup::Action::restartAudio);
            break;
    }
}
