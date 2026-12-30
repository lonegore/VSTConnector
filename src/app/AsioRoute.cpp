#include "app/AsioRoute.h"
#include "app/DirectRoutes.h"
#include "app/Strings.h"
#include "state/AtomicFile.h"

#include <windows.h>

namespace
{
constexpr auto page = AppController::Page::asio;

juce::String driverVersion (const juce::String& name)
{
    HKEY drivers = nullptr;
    if (RegOpenKeyExW (HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_ENUMERATE_SUB_KEYS, &drivers) != ERROR_SUCCESS)
        return {};
    const juce::ScopeGuard close ([&] { RegCloseKey (drivers); });
    wchar_t key[256] {};
    for (DWORD i = 0; RegEnumKeyW (drivers, i, key, 256) == ERROR_SUCCESS; ++i)
    {
        const auto base = "HKEY_LOCAL_MACHINE\\SOFTWARE\\ASIO\\" + juce::String (key) + "\\";
        if (juce::WindowsRegistry::getValue (base + "Description", juce::String (key)) != name)
            continue;
        const auto id = juce::WindowsRegistry::getValue (base + "CLSID");
        const auto path = juce::WindowsRegistry::getValue ("HKEY_CLASSES_ROOT\\CLSID\\" + id + "\\InprocServer32\\").unquoted();
        if (juce::File::isAbsolutePath (path) && ! path.startsWith ("\\\\"))
            return juce::File (path).getVersion();
    }
    return {};
}
}

AsioRoute::AsioRoute (AppController& owner) : app (owner), file (app.paths().root.getChildFile ("asio.json"))
{
    stream.rack.onRiskyStage = app.rack.onRiskyStage;
    stream.rack.onEditorClosed = [this] { changed(); };
    if ((file.existsAsFile() || backupOf (file).existsAsFile()) && ! read (file))
    {
        recovered = read (backupOf (file));
        unreadable = ! recovered;
        app.report (page, tr (recovered ? Text::profileFromBackup : Text::asioDamaged));
    }
}

AsioRoute::~AsioRoute()
{
    stop();
    stream.rack.markAllChanged();
    if (stream.rack.captureStates())
        dirty = true;
    save();
}

bool AsioRoute::read (const juce::File& source)
{
    if (source.getSize() > 256 * 1024 * 1024)
        return false;
    const auto json = juce::JSON::parse (source);
    std::vector<EffectRecord> effects;
    if (static_cast<int> (json["schema"]) != 1 || ProfileStore::decodeEffects (json["effects"], effects).failed())
        return false;
    selected = json["driver"].toString();
    // beta.1's "send" was a playback device. Never infer consent to mix into a recording device.
    destination = json["microphone"].toString();
    requested = { static_cast<int> (json["input"]), static_cast<int> (json["output"]),
                  static_cast<double> (json["rate"]), static_cast<int> (json["frames"]) };
    profileId = json["profile"].toString();
    stream.setMuted (static_cast<bool> (json["mute"]));
    if (! stream.rack.setRecords (std::move (effects)))
        return false;
    setSendLevelDb (static_cast<int> (json["microphoneLevelDb"]));
    dirty = false;
    return true;
}

void AsioRoute::save()
{
    if (! dirty || unreadable)
        return;
    juce::var json (new juce::DynamicObject());
    auto& data = *json.getDynamicObject();
    data.setProperty ("schema", 1);
    data.setProperty ("driver", selected);
    data.setProperty ("input", requested.input);
    data.setProperty ("output", requested.output);
    data.setProperty ("rate", requested.rate);
    data.setProperty ("frames", requested.frames);
    data.setProperty ("microphone", destination);
    data.setProperty ("microphoneLevelDb", sendDb);
    data.setProperty ("mute", stream.isMuted());
    data.setProperty ("profile", profileId);
    data.setProperty ("effects", ProfileStore::encodeEffects (chain().records()));
    lastWrite = juce::Time::getMillisecondCounter();
    if (app.noteSaved (writeFileAtomically (file, juce::JSON::toString (json, true), recovered), saveProblem, true, page))
        dirty = recovered = false;
}

void AsioRoute::changed (bool success)
{
    if (! success)
        return app.report (page, tr (Text::pluginStuck));
    dirty = true;
    app.sendChangeMessage();
}

void AsioRoute::visit()
{
    if (type)
        return;
    refreshDrivers();
    loadNext();
}

void AsioRoute::refreshDrivers (std::unique_ptr<juce::AudioIODeviceType> source)
{
    if (stream.isOpen())
        return;
    if (source)
        type = std::move (source);
    if (! type)
        type.reset (juce::AudioIODeviceType::createAudioIODeviceType_ASIO());
    type->scanForDevices();
    driverNames = type->getDeviceNames (false);
    app.sendChangeMessage();
}

std::unique_ptr<juce::AudioIODevice> AsioRoute::createDevice()
{
    if (type && selected.isNotEmpty() && driverNames.contains (selected))
        return std::unique_ptr<juce::AudioIODevice> (type->createDevice (selected, selected));
    return {};
}

void AsioRoute::selectDriver (const juce::String& name, bool showPanel)
{
    if (stream.isOpen() || ! type)
        return;
    const bool different = name != selected;
    if (different)
    {
        requested = {};
        stream.clearStatistics();
    }
    selected = name;
    hasPanel = false;
    inputNames.clear();
    outputNames.clear();
    sampleRates.clear();
    bufferSizes.clear();
    version = driverVersion (selected);
    changed();
    auto device = createDevice();
    if (! device)
        return fail (tr (Text::asioUnavailable), "driver");
    hasPanel = device->hasControlPanel();
    if (showPanel && hasPanel)
    {
        device->showControlPanel();
        device.reset();
        device = createDevice();
        if (! device)
            return fail (tr (Text::asioUnavailable), "panel");
    }
    inputNames = device->getInputChannelNames();
    outputNames = device->getOutputChannelNames();
    for (const auto hz : device->getAvailableSampleRates())
        if (hz >= 8000 && hz <= 768000)
            sampleRates.addIfNotAlreadyThere (hz);
    for (const auto size : device->getAvailableBufferSizes())
        if (size >= 8 && size <= 32768)
            bufferSizes.addIfNotAlreadyThere (size);
    if (inputNames.isEmpty() || outputNames.isEmpty() || sampleRates.isEmpty() || bufferSizes.isEmpty())
        return fail (tr (Text::asioUnavailable), "probe");
    if (different || requested.input < 0)
    {
        requested.input = juce::jmin (1, inputNames.size() - 1);
        requested.output = 0;
    }
    if (! sampleRates.contains (requested.rate))
        requested.rate = sampleRates.contains (48000.0) ? 48000.0 : sampleRates[0];
    if (! bufferSizes.contains (requested.frames))
    {
        const auto preferred = device->getDefaultBufferSize();
        requested.frames = bufferSizes.contains (128) ? 128 : bufferSizes.contains (preferred) ? preferred : bufferSizes[0];
    }
    errorStage.clear();
    app.dismissNotice (page);
    if (! validFormat())
        fail (tr (Text::asioChanged), "channels");
}

void AsioRoute::configure (AsioStream::Format format, const juce::String& send)
{
    if (stream.isOpen())
        return;
    requested = format;
    destination = send;
    if (errorStage == "send" || (validFormat() && (errorStage == "channels" || errorStage == "open")))
    {
        errorStage.clear();
        app.dismissNotice (page);
    }
    changed();
    if (destination.isNotEmpty() && ! app.directRoutes().uses (destination))
        fail (tr (Text::asioMicSetup), "send");
}

void AsioRoute::setSendLevelDb (int db)
{
    db = juce::jlimit (minSendDb, maxSendDb, db);
    if (sendDb == db)
        return;
    sendDb = db;
    stream.setSendLevel (juce::Decibels::decibelsToGain (static_cast<float> (db)));
    dirty = true;
}

juce::String AsioRoute::microphoneToken() const
{
    for (const auto& route : app.directRoutes().all())
        if (route->isEnabled() && route->direction == EndpointDirection::capture && route->device().id == destination)
            return route->mixToken();
    return {};
}

bool AsioRoute::validFormat() const
{
    return driverNames.contains (selected) && juce::isPositiveAndBelow (requested.input, inputNames.size())
        && juce::isPositiveAndBelow (requested.output, outputNames.size()) && sampleRates.contains (requested.rate)
        && bufferSizes.contains (requested.frames);
}

void AsioRoute::fail (const juce::String& message, const char* stage)
{
    errorStage = stage;
    app.report (page, message);
}

void AsioRoute::start()
{
    if (stream.isOpen() || ! ready())
        return;
    if (const auto missing = chain().namesNotLoaded(); ! missing.empty())
    {
        juce::StringArray names;
        for (const auto& name : missing)
            names.add (name);
        return fail (tr (Text::effectsNotLoaded, { names.joinIntoString (", ") }), "plugins");
    }
    juce::String token;
    if (destination.isNotEmpty())
    {
        if (! app.endpoints().find (destination, EndpointDirection::capture))
            return fail (tr (Text::deviceMissing, { tr (Text::input) }), "send");
        if (! app.directRoutes().uses (destination))
            return fail (tr (Text::asioMicSetup), "send");
        if (app.audioEngine().monitoredInput() == destination)
            return fail (tr (Text::asioListen), "send");
        token = microphoneToken();
        if (token.isEmpty())
            return fail (tr (Text::asioEngine), "send");
        if (! app.directRoutes().monitorInput (destination))
            return fail (tr (Text::asioMicSetup), "send");
        for (const auto& route : app.directRoutes().all())
            if (route->isEnabled() && route->device().id == destination && route->effectsStopped())
                return fail (tr (Text::asioMicStopped), "send");
    }
    auto device = createDevice();
    if (! device || device->getInputChannelNames() != inputNames || device->getOutputChannelNames() != outputNames)
        return fail (tr (Text::asioChanged), "channels");
    if (const auto result = stream.start (std::move (device), requested, token); result.failed())
        return fail (result.getErrorMessage(), "open");
    activeToken = token;
    errorStage.clear();
    app.dismissNotice (page);
    app.sendChangeMessage();
}

bool AsioRoute::stop()
{
    if (stream.isOpen())
    {
        stream.stop();
        activeToken.clear();
        app.sendChangeMessage();
    }
    return true;
}

void AsioRoute::toggleMute()
{
    stream.setMuted (! stream.isMuted());
    changed();
}

AppController::Status AsioRoute::status() const
{
    using Status = AppController::Status;
    if (errorStage.isNotEmpty())
        return Status::error;
    return ! stream.isOpen() ? Status::stopped : stream.isMuted() ? Status::muted : Status::running;
}

AsioRoute::Mix AsioRoute::mixStatus() const
{
    if (destination.isEmpty())
        return Mix::off;
    if (activeToken.isEmpty())
        return Mix::stopped;
    for (const auto& route : app.directRoutes().all())
        if (route->isEnabled() && route->device().id == destination && route->mixToken() == activeToken)
        {
            if (stream.isMuted() || app.appSettings().muted)
                return Mix::muted;
            if (route->effectsStopped())
                return Mix::paused;
            return route->status() == AppController::Status::running && route->loadingEffect().isEmpty()
                 ? Mix::on : Mix::waiting;
        }
    return Mix::stopped;
}

void AsioRoute::service()
{
    if (stream.failed())
    {
        stop();
        fail (tr (Text::asioRateChanged), "stream");
    }
    if (activeToken.isNotEmpty() && (activeToken != microphoneToken() || ! app.directRoutes().monitorInput (destination)))
    {
        stop();
        fail (tr (Text::asioEngine), "send");
    }
    if (type && ! waitingForFactory && ! app.loadingPaused)
        loadNext();
    if ((! stream.isOpen() || stream.quietSeconds() >= 0.5) && chain().hasUncapturedChanges() && stream.rack.captureStates())
        dirty = true;
    if (dirty && (saveProblem.isEmpty() || juce::Time::getMillisecondCounter() - lastWrite >= AppController::saveRetryMs))
        save();
}

void AsioRoute::loadNext()
{
    if (waitingForFactory || app.loadingPaused)
        return;
    const auto* next = chain().nextToLoad();
    if (! next)
    {
        stream.rack.discardSpare();
        return;
    }
    if (! chain().nextIsSpare() && ! app.prepareFactory (*next, [this]
        {
            waitingForFactory = false;
            loadNext();
        }))
    {
        waitingForFactory = true;
        return;
    }
    stream.rack.loadNext();
    app.sendChangeMessage();
}

juce::String AsioRoute::loadingEffect() const
{
    if (const auto* next = chain().nextToLoad(); next && type && ! app.loadingPaused)
        return next->record.plugin.name;
    return {};
}

void AsioRoute::addEffect (const juce::PluginDescription& plugin, int index)
{
    EffectRecord record;
    record.plugin = plugin;
    stream.rack.insertRecord (std::move (record), index);
    changed();
    loadNext();
}

void AsioRoute::removeEffect (const juce::String& id) { changed (stream.rack.remove (id)); }
void AsioRoute::moveEffect (const juce::String& id, int index) { changed (stream.rack.move (id, index)); }
void AsioRoute::setAllBypassed (bool bypass) { changed (stream.rack.setAllBypassed (bypass)); }
void AsioRoute::openEditor (const juce::String& id)
{
    stream.rack.openEditor (id);
}

void AsioRoute::setUnloaded (const juce::String& id, bool unload)
{
    if (stream.rack.setUnloaded (id, unload))
        changed();
}

void AsioRoute::setBypassed (const juce::String& id, bool bypass)
{
    if (! bypass)
        setUnloaded (id, false);
    changed (stream.rack.setBypassed (id, bypass));
}

void AsioRoute::reloadEffect (const juce::String& id)
{
    if (const auto result = app.loadFromCatalog (stream.rack, id); result.failed())
        app.report (page, result.getErrorMessage());
    changed();
}

void AsioRoute::suspend (const juce::String& id)
{
    if (chain().indexOf (id) >= 0)
    {
        stream.rack.suspend (id);
        changed();
        save();
    }
}

void AsioRoute::chooseProfile (const juce::String& id)
{
    if (id.isNotEmpty())
    {
        Profile profile;
        juce::String warning;
        if (id == app.activeProfileId())
            profile.effects = app.currentEffects();
        else if (const auto result = app.store.load (id, profile, warning); result.failed())
            return app.report (page, result.getErrorMessage());
        if (warning.isNotEmpty())
            app.report (page, warning);
        for (auto& effect : profile.effects)
            effect.id = EffectRecord().id;
        // Never send a partially loaded guitar chain to the headphones.
        stop();
        stream.rack.setRecords (std::move (profile.effects));
        stream.rack.setAllBypassed (false);
        loadNext();
    }
    profileId = id;
    changed();
}

void AsioRoute::saveProfile (const juce::String& copy)
{
    Profile profile;
    if (copy.isEmpty())
    {
        for (const auto& entry : app.profiles())
            if (entry.id == profileId && profileId != app.activeProfileId())
            {
                profile.id = entry.id;
                profile.name = entry.name;
            }
        if (profile.name.isEmpty())
            return;
    }
    else
        profile.name = app.uniqueProfileName (copy);
    stream.rack.markAllChanged();
    stream.rack.captureStates();
    if (chain().hasUncapturedChanges())
        return app.report (page, tr (Text::pluginStuck));
    profile.effects = chain().records();
    for (auto& effect : profile.effects)
        effect.id = EffectRecord().id;
    if (app.storeProfile (profile, page))
    {
        profileId = profile.id;
        changed();
        app.confirmProfileSaved (profile.name, page);
    }
}

juce::String AsioRoute::report() const
{
    static constexpr const char* mixNames[] { "off", "stopped", "paused", "muted", "waiting", "on" };
    const auto& actual = stream.actual;
    auto label = selected;
    if (label.containsAnyOf ("\\/\r\n@") || label.containsIgnoreCase (juce::SystemStats::getLogonName())
        || label.containsIgnoreCase (juce::SystemStats::getComputerName()))
        label = "custom";
    juce::String text;
    text << "VST Connector " << VSTC_RELEASE << " / Windows x64\n"
         << "ASIO: " << (label.isEmpty() ? "-" : label) << " / "
         << (version.isNotEmpty() && version.containsOnly ("0123456789.") ? version : "?") << "\n"
         << "Inputs: " << inputNames.size() << " (mono " << requested.input + 1 << "), outputs: "
         << outputNames.size() << " (first " << requested.output + 1 << ")\n"
         << "Requested: " << requested.rate << " Hz / " << requested.frames << " samples\n"
         << "Last stream: " << actual.rate << " Hz / " << actual.frames << " samples, "
         << (stream.isOpen() ? (stream.isMuted() ? "muted" : "running") : "stopped") << "\n"
         << "Driver latency (samples): in " << stream.inputLatency << ", out " << stream.outputLatency << "\n"
         << "Plugins: " << chain().activeCount() << "/" << chain().size() << ", latency: " << chain().latencySamples() << " samples\n"
         << "Estimated total (ms): " << (stream.isOpen() && stream.estimatedLatency() >= 0
                                          ? juce::String (1000.0 * stream.estimatedLatency() / actual.rate, 2) : "-1") << "\n"
         << "XRuns: " << stream.xruns() << ", over budget: " << stream.overBudget() << ", invalid blocks: " << stream.invalid() << "\n"
         << "Microphone mix: " << mixNames[static_cast<int> (mixStatus())]
         << ", " << sendDb << " dB, drops: " << stream.sendDrops() << "\n"
         << "Failure stage: " << (errorStage.isEmpty() ? "-" : errorStage) << " (-1 = unavailable)";
    return text;
}
