#include "audio/ApplicationAudio.h"
#include "audio/ApplicationSink.h"
#include "audio/CableEngine.h"
#include "audio/StreamAudio.h"
#include "audio/AudioEngine.h"
#include "audio/EndpointCatalog.h"
#include "audio/LiveProfile.h"
#include "audio/SarHandle.h"
#include "audio/Wasapi.h"
#include "state/AtomicFile.h"
#include <endpointvolume.h>
#include <tlhelp32.h>

namespace
{
using Rule = ApplicationAudio::Rule;
using State = ApplicationAudio::State;
using juce::String;
using juce::File;

bool acceptable (const Rule& rule)
{
    return ! (rule.sfx && rule.automatic) && File::isAbsolutePath (rule.path) && rule.path.endsWithIgnoreCase (".exe")
        && ! rule.path.equalsIgnoreCase (File::getSpecialLocation (File::currentExecutableFile).getFullPathName())
        && ! rule.path.containsChar ('"') && rule.output.isNotEmpty()
        && (rule.profile.isEmpty() || ((rule.profile.length() == 32 || rule.profile.length() == 36)
            && rule.profile.containsOnly ("0123456789abcdef-") && ! juce::Uuid (rule.profile).isNull()
            && (juce::Uuid (rule.profile).toDashedString() == rule.profile || juce::Uuid (rule.profile).toString() == rule.profile)));
}

bool load (const File& file, std::vector<Rule>& saved)
{
    if (! file.exists()) return true;
    if (file.getSize() > 1024 * 1024) return false;
    return ApplicationAudio::decode (file.loadFileAsString(), saved);
}
}

String ApplicationAudio::Rule::resolveOutput (const std::vector<Endpoint>& devices) const
{
    if (! followsWindows()) return output;
    for (const auto& device : devices)
        if (device.direction == EndpointDirection::render && device.isDefault && device.sarId.isEmpty())
            return device.id;
    return {};
}

String ApplicationAudio::Rule::currentOutput() const
{
    if (! followsWindows()) return output;
    wasapi::ComScope com (COINIT_APARTMENTTHREADED);
    wasapi::ComPtr<IMMDeviceEnumerator> devices;
    wasapi::ComPtr<IMMDevice> device;
    wasapi::ComPtr<IPropertyStore> properties;
    if (FAILED (wasapi::createEnumerator (devices))
        || FAILED (devices->GetDefaultAudioEndpoint (eRender, eConsole, &device))
        || FAILED (device->OpenPropertyStore (STGM_READ, &properties))
        || wasapi::sarId (*properties.Get()) != String()) return {};
    return wasapi::readId (*device.Get());
}

std::optional<ApplicationAudio::Rule> ApplicationAudio::streamRule (const AppPaths& paths, const String& executable, const String& endpoint)
{
    std::vector<Rule> rules;
    if (load (paths.applications(), rules))
        for (const auto& r : rules)
            if (r.enabled && r.profile.isNotEmpty() && r.includes (executable) && endpoint.isNotEmpty())
            {
                auto result = r.individual (r.path.equalsIgnoreCase (executable) ? r.path : r.others[r.others.indexOf (executable, true)]);
                result.output = r.currentOutput();
                if (result.output.equalsIgnoreCase (endpoint)) return result;
            }
    return {};
}

bool ApplicationAudio::decode (const String& text, std::vector<Rule>& saved)
{
    const auto json = juce::JSON::parse (text);
    if (! json.isArray() || json.size() > 16) return false;
    std::vector<Rule> result;
    juce::StringArray seen;
    for (const auto& item : *json.getArray())
    {
        if (! item["path"].isString() || ! item["output"].isString() || ! item["profile"].isString()
            || ! item["enabled"].isBool() || (item.hasProperty ("automatic") && ! item["automatic"].isBool())
            || (item.hasProperty ("sfx") && ! item["sfx"].isBool())
            || (item.hasProperty ("bypassed") && ! item["bypassed"].isBool())) return false;
        Rule rule { item["path"].toString(), item["output"].toString(), item["profile"].toString(), item["enabled"], item["automatic"], item["sfx"], item["bypassed"] };
        if (item.hasProperty ("others"))
        {
            const auto* others = item["others"].getArray();
            if (! others || others->size() >= 16) return false;
            for (const auto& path : *others)
            {
                if (! path.isString()) return false;
                rule.others.add (path.toString());
            }
        }
        for (const auto& path : rule.paths())
        {
            if (! acceptable (rule.individual (path)) || seen.size() >= 16 || seen.contains (path, true)) return false;
            seen.add (path);
        }
        result.push_back (std::move (rule));
    }
    saved = std::move (result);
    return true;
}

namespace
{
struct Shared
{
    std::atomic<bool> stop { false };
    std::atomic<State> state { State::starting };
    std::atomic<float> input { 0 }, output { 0 };
    std::atomic<int> dropouts { 0 };
    std::atomic<ULONGLONG> heartbeat { GetTickCount64() };
    std::atomic<DWORD> editorHost {};
    std::atomic<ApplicationAudio::VoiceOutput> voiceOutput { ApplicationAudio::VoiceOutput::none };
};
struct Unmap { void operator() (Shared* data) const { UnmapViewOfFile (data); } };
using View = std::unique_ptr<Shared, Unmap>;
View map (HANDLE handle)
{
    return View (static_cast<Shared*> (MapViewOfFile (handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared))));
}

// Process loopback includes descendants. Never capture the worker's own process tree.
bool ancestor (DWORD target)
{
    sar::Handle snapshot (CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0));
    if (snapshot.get() == INVALID_HANDLE_VALUE) { snapshot.release(); return true; }
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof (entry);
    std::map<DWORD, DWORD> parents;
    if (! Process32FirstW (snapshot.get(), &entry)) return true;
    do { parents[entry.th32ProcessID] = entry.th32ParentProcessID; } while (Process32NextW (snapshot.get(), &entry));
    auto pid = GetCurrentProcessId();
    for (size_t i = 0; pid && i <= parents.size(); ++i)
    {
        if (pid == target) return true;
        pid = parents[pid];
    }
    return false;
}

wasapi::ComPtr<IAudioEndpointVolume> volume (const String& id)
{
    wasapi::ComPtr<IMMDeviceEnumerator> devices;
    wasapi::ComPtr<IMMDevice> device;
    wasapi::ComPtr<IAudioEndpointVolume> result;
    if (SUCCEEDED (wasapi::createEnumerator (devices))
        && SUCCEEDED (devices->GetDevice (id.toWideCharPointer(), &device)))
        device->Activate (__uuidof (IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**> (result.GetAddressOf()));
    return result;
}

struct LiveOutput
{
    std::atomic<ULONGLONG> heartbeat { 0 };
    wchar_t id[64] {};
};
static_assert (sizeof (LiveOutput) == 136);

struct AutomaticRoute
{
    appOutputs::Session app;
    std::unique_ptr<ApplicationSink> sink;
    String id;
    sar::Handle mapping;
    LiveOutput* link = nullptr;
    ULONGLONG opened = 0;
    bool liveChanger = false, assigned = false, needsSession = false;
    ApplicationAudio::SwitchTimeout timeout;

    ~AutomaticRoute()
    {
        if (link)
        {
            link->heartbeat = 0;
            UnmapViewOfFile (link);
        }
        else if (assigned && ! liveChanger) appOutputs::routeApplication (app, id, true);
    }

    State prepare (const Rule& rule, const appOutputs::Session& source)
    {
        if (! sink)
        {
            app = source;
            liveChanger = File (app.path).getFileName().equalsIgnoreCase ("LiveChanger.exe");
            try { sink = std::make_unique<ApplicationSink> (rule.path, rule.output); }
            catch (...) { return State::sinkError; }
            opened = GetTickCount64();
        }
        const auto actual = sink->endpoint (rule.output);
        if (actual.isEmpty() || (id.isNotEmpty() && actual != id))
            return ! assigned && GetTickCount64() < opened + 7000 ? State::starting : State::sinkError;
        id = actual;
        return State::switching;
    }

    State connect (const Rule& rule, const appOutputs::Session& current)
    {
        const auto now = GetTickCount64();
        if (! assigned)
        {
            if (liveChanger)
            {
                const auto name = "Local\\VstcLiveChanger-v1-" + String (app.pid);
                mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                   sizeof (LiveOutput), name.toWideCharPointer()));
                if (! mapping || GetLastError() == ERROR_ALREADY_EXISTS || id.length() >= 64) return State::linkError;
                link = static_cast<LiveOutput*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (LiveOutput)));
                if (! link) return State::linkError;
                new (link) LiveOutput;
                wcscpy_s (link->id, id.toWideCharPointer());
            }
            else
            {
                if (needsSession && ! current.sessionPid) return State::waiting;
                app.sessionPid = current.sessionPid;
                app.sessionStarted = current.sessionStarted;
                const auto result = appOutputs::routeApplication (app, id, false);
                if (result == appOutputs::RouteResult::conflict) return State::routingConflict;
                if (result == appOutputs::RouteResult::unavailable)
                {
                    if (app.sessionPid) return State::deviceError;
                    needsSession = true;
                    return State::waiting;
                }
            }
            assigned = true;
        }
        if (link) link->heartbeat = now;
        const auto state = ApplicationAudio::check (rule, &current, false, id);
        if (timeout.expired (state, now))
            return liveChanger ? State::linkError : State::bypassed;
        return state;
    }
};
}

std::optional<ApplicationAudio::State> ApplicationAudio::sarProblem()
{
    const auto version = CableEngine::driverVersion();
    if (version.isEmpty()) return CableEngine::hasSarPackage() ? State::sarInactive : State::sarMissing;
    if (version != CableEngine::driverBuild) return State::sarVersion;
    return {};
}

struct ApplicationAudio::Worker
{
    Rule rule;
    const String token = "Local\\VstcApplication-" + juce::Uuid().toString();
    const String controls;
    std::shared_ptr<liveProfile::Channel> live;
    sar::Handle mapping;
    View data;
    juce::ChildProcess child;
    ULONGLONG stopping = 0;
    Worker (const Rule& target, const File& file, Worker* sibling)
        : rule (target), controls (sibling ? sibling->controls : token),
          live (sibling ? sibling->live : std::make_shared<liveProfile::Channel> (controls, true))
    {
        if (! *live) return;
        if (! sibling && rule.bypassed) live->bypass ({}, true);
        mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Shared), token.toWideCharPointer()));
        if (! mapping || GetLastError() == ERROR_ALREADY_EXISTS || ! (data = map (mapping.get()))) return;
        new (data.get()) Shared;
        juce::StringArray args { File::getSpecialLocation (File::currentExecutableFile).getFullPathName(), command,
                                 String (GetCurrentProcessId()), token, rule.path, controls };
        if (file != AppPaths::forCurrentUser().applications())
            args.add ("--test-folder=" + file.getParentDirectory().getParentDirectory().getFullPathName());
        child.start (args, 0);
    }
    void stop()
    {
        if (! stopping) stopping = GetTickCount64();
        if (data) data->stop = true;
    }
    ~Worker()
    {
        stop();
        if (child.isRunning() && ! child.waitForProcessToFinish (2000)) child.kill();
    }
};

ApplicationAudio::ApplicationAudio (const AppPaths& paths) : file (paths.applications()), valid (load (file, saved))
{
    if (! saved.empty()) startTimer (250);
}

ApplicationAudio::~ApplicationAudio()
{
    stopTimer();
    for (auto& worker : workers) worker->stop();
}

bool ApplicationAudio::save (const Rule& rule, bool remove, const String& previous)
{
    std::vector<Rule> latest;
    if (! valid || ! acceptable (rule) || ! load (file, latest) || latest != saved) return false;
    auto next = saved;
    const auto& key = previous.isEmpty() ? rule.path : previous;
    const auto found = std::ranges::find_if (next, [&] (const auto& r) { return r.path.equalsIgnoreCase (key); });
    const auto old = found != next.end() ? *found : Rule {};
    if (found != next.end())
    {
        if (remove) next.erase (found);
        else *found = rule;
    }
    else if (! remove && previous.isEmpty() && next.size() < 16) next.push_back (rule);
    else return false;
    juce::Array<juce::var> array;
    for (const auto& r : next)
    {
        juce::var obj (new juce::DynamicObject());
        obj.getDynamicObject()->setProperty ("path", r.path);
        obj.getDynamicObject()->setProperty ("output", r.output);
        obj.getDynamicObject()->setProperty ("profile", r.profile);
        obj.getDynamicObject()->setProperty ("enabled", r.enabled);
        if (r.automatic) obj.getDynamicObject()->setProperty ("automatic", true);
        if (r.sfx) obj.getDynamicObject()->setProperty ("sfx", true);
        if (r.bypassed) obj.getDynamicObject()->setProperty ("bypassed", true);
        if (! r.others.isEmpty()) obj.getDynamicObject()->setProperty ("others", juce::var (r.others));
        array.add (obj);
    }
    const auto text = juce::JSON::toString (array);
    if (text.getNumBytesAsUTF8() > 1024 * 1024 || ! decode (text, latest) || latest != next
        || writeFileAtomically (file, text).failed()) return false;
    saved = std::move (next);
    for (auto& worker : workers)
        if (old.includes (worker->rule.path))
        {
            worker->rule.bypassed = rule.bypassed;
            if (! remove && old != rule && rule.includes (worker->rule.path)
                && worker->rule == rule.individual (worker->rule.path) && *worker->live && worker->child.isRunning())
            {
                if (old.bypassed != rule.bypassed) worker->live->bypass ({}, rule.bypassed);
            }
            else worker->stop();
        }
    startTimer (250);
    return true;
}

void ApplicationAudio::timerCallback()
{
    const auto now = GetTickCount64();
    std::erase_if (workers, [now] (const auto& worker)
    {
        if (worker->stopping && ! worker->child.isRunning()) return true;
        if (worker->data && worker->child.isRunning()
            && ((worker->stopping && now > worker->stopping + 2500) || now > worker->data->heartbeat + 15000))
            worker->child.kill();
        return false;
    });
    if (pluginsPaused && pluginsPaused())
    {
        for (auto& worker : workers) worker->stop();
        return;
    }
    for (const auto& r : saved)
        if (r.enabled && ! r.needsProfile())
            for (const auto& path : r.paths())
                if (std::ranges::none_of (workers, [&] (const auto& w) { return w->rule.path.equalsIgnoreCase (path); }))
                    workers.push_back (std::make_unique<Worker> (r.individual (path), file, workerFor (r)));
    if (onProfileEdit)
        for (auto& w : workers)
            if (! w->stopping && *w->live && w->live->changed())
                onProfileEdit (w->rule.path);
    if (workers.empty()) stopTimer();
}

ApplicationAudio::Worker* ApplicationAudio::workerFor (const Rule& rule) const
{
    for (const auto& w : workers)
        if (! w->stopping && rule.includes (w->rule.path) && w->rule == rule.individual (w->rule.path)
            && w->data && *w->live) return w.get();
    return nullptr;
}

bool ApplicationAudio::bypass (const Rule& rule, const String& effect, bool value)
{
    if (auto* w = workerFor (rule)) return w->live->bypass (effect, value);
    return false;
}

bool ApplicationAudio::openEditor (const Rule& rule, const String& effect)
{
    if (auto* w = workerFor (rule))
        return w->live->open (effect, read (rule).editorHost);
    return false;
}

bool ApplicationAudio::collect (const Rule& rule, std::vector<EffectRecord>& records, bool flush)
{
    if (auto* w = workerFor (rule))
        if (w->live->changed() || (flush && w->live->editing())) return w->live->collect (records, flush);
    return true;
}

void ApplicationAudio::profileChanged (const Rule& source, const std::vector<EffectRecord>& previous,
                                       const std::vector<EffectRecord>& effects, bool reload, bool local)
{
    for (const auto& rule : saved)
    {
        if (rule.profile != source.profile) continue;
        // A group shares its own control channel. Other rows keep independent power and routing.
        bool restart = reload || previous.size() != effects.size();
        if (! restart)
            if (auto* worker = workerFor (rule))
                for (size_t i = 0; i < effects.size(); ++i)
                {
                    const auto& fx = effects[i];
                    const bool forward = local || rule.path != source.path;
                    if (previous[i].id != fx.id
                        || (forward && previous[i].bypassed != fx.bypassed && ! worker->live->bypass (fx.id, fx.bypassed))
                        || (fx.bypassed && previous[i].unloaded != fx.unloaded && ! worker->live->unload (fx.id, fx.unloaded))
                        || (forward && previous[i].state != fx.state && ! worker->live->apply (fx)))
                    {
                        restart = true;
                        break;
                    }
                }
        if (restart)
            for (auto& w : workers)
                if (rule.includes (w->rule.path)) w->stop();
    }
}

ApplicationAudio::Reading ApplicationAudio::read (const String& path) const
{
    for (const auto& w : workers)
        if (w->rule.path.equalsIgnoreCase (path) && ! w->stopping)
        {
            if (! w->data) return { State::failed };
            const auto& d = *w->data;
            if (! w->child.isRunning() && d.state != State::profileError && d.state != State::routingConflict)
                return { State::failed };
            if (w->live->failed()) return { State::profileError };
            const auto state = d.state.load();
            return { state, d.input.load(), d.output.load(), d.dropouts.load(), d.editorHost.load(),
                     state == State::playing ? d.voiceOutput.load() : VoiceOutput::none };
        }
    for (const auto& r : saved)
        if (r.enabled && r.includes (path))
            return { pluginsPaused && pluginsPaused() ? State::paused : r.needsProfile() ? State::sfxEmpty : State::starting };
    return {};
}

ApplicationAudio::Reading ApplicationAudio::read (const Rule& rule) const
{
    auto result = read (rule.path);
    if (rule.others.isEmpty()) return result;
    const auto* w = workerFor (rule);
    const auto editing = w ? w->live->editing() : 0;
    auto loudest = result.input;
    for (const auto& path : rule.others)
    {
        const auto next = read (path);
        if (next.state == State::playing)
        {
            result.state = next.state;
            if (next.voiceOutput == VoiceOutput::fallback || result.voiceOutput == VoiceOutput::none)
                result.voiceOutput = next.voiceOutput;
        }
        if (next.editorHost && (next.editorHost == editing || ! result.editorHost
            || (result.editorHost != editing && next.input > loudest)))
        {
            result.editorHost = next.editorHost;
            loudest = next.input;
        }
        result.input = std::max (result.input, next.input);
        result.output = std::max (result.output, next.output);
        result.dropouts += next.dropouts;
    }
    return result;
}

ApplicationAudio::State ApplicationAudio::check (const Rule& rule, const appOutputs::Session* source, bool muted, const String& sink)
{
    if (! rule.enabled) return State::off;
    if (! source || ! source->pid || ! rule.path.equalsIgnoreCase (source->path))
        return State::waiting;
    if (source->activeDevices.isEmpty())
        return ! rule.automatic ? State::waiting : sink.isEmpty() ? State::switching : State::ready;
    if (source->multipleProcesses) return State::ambiguous;
    // The Discord worker captures only the dedicated communications endpoint.
    // Its normal notifications may keep a second session active on the speakers.
    if (rule.usesVoiceOutput())
    {
        if (sink.isEmpty() || sink.equalsIgnoreCase (rule.output)) return State::switching;
        return source->activeDevices.contains (sink, true) ? State::playing : State::ready;
    }
    if (source->activeDevices.size() != 1 || source->activeDevices[0].isEmpty())
        return State::ambiguous;
    if (rule.automatic)
        return sink.isNotEmpty() && source->activeDevices[0].equalsIgnoreCase (sink) && ! sink.equalsIgnoreCase (rule.output)
            ? State::playing : State::switching;
    if (source->activeDevices[0].equalsIgnoreCase (rule.output)) return State::sameOutput;
    return muted ? State::playing : State::audible;
}

ApplicationAudio::VoiceOutput ApplicationAudio::voiceOutputFor (const Rule& rule, const appOutputs::Session& source,
                                                                const String& sink, VoiceOutput current)
{
    // A muted communications stream can still cause Windows to turn other apps down.
    if (! rule.usesVoiceOutput() || check (rule, &source, false, sink) != State::playing)
        return VoiceOutput::none;
    return current == VoiceOutput::fallback ? current : VoiceOutput::communications;
}

int ApplicationAudio::run (const juce::StringArray& args, const AppPaths& paths)
{
    if (args.size() < 5 || ! args[2].startsWith ("Local\\VstcApplication-")
        || ! args[4].startsWith ("Local\\VstcApplication-")) return 1;
    sar::Handle parent (OpenProcess (SYNCHRONIZE, FALSE, static_cast<DWORD> (args[1].getLargeIntValue())));
    sar::Handle mapping (OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, args[2].toWideCharPointer()));
    auto data = map (mapping.get());
    std::vector<Rule> rules;
    if (! parent || ! data || ! load (paths.applications(), rules)) return 1;
    const auto group = std::ranges::find_if (rules, [&] (const auto& r) { return r.includes (args[3]); });
    if (group == rules.end() || ! group->enabled) return 1;
    auto target = group->individual (args[3]);
    const auto* rule = &target;
    liveProfile::Channel liveEdits (args[4], false);
    if (! liveEdits) return 1;
    if (rule->sfx)
    {
        if (paths.root != AppPaths::forCurrentUser().root) return 1;
        return streamAudio::watch (*rule, liveEdits, [&] (const Reading& reading)
        {
            data->heartbeat = GetTickCount64();
            data->state = reading.state;
            data->input = reading.input;
            data->output = reading.output;
            data->dropouts = reading.dropouts;
            data->editorHost = reading.editorHost;
            return ! data->stop && WaitForSingleObject (parent.get(), 0) == WAIT_TIMEOUT;
        });
    }
    if (rule->automatic && paths.root != AppPaths::forCurrentUser().root
        && ! File (rule->path).isAChildOf (paths.root.getParentDirectory())) return 1;
    juce::ScopedJuceInitialiser_GUI gui;
    AudioEngine engine;
    liveProfile::Host plugins (engine, liveEdits);
    sar::Handle process;
    wasapi::ComPtr<IAudioEndpointVolume> endpoint;
    appOutputs::Session source;
    std::unique_ptr<AutomaticRoute> automatic;
    State routing = State::waiting;
    Reconnect reconnect;
    bool profileFailed = false, profileLoaded = rule->profile.isEmpty();
    ULONGLONG scan = 0, retry = 0, checkOutput = 0;
    auto activeSession = [&]
    {
        const auto sessions = appOutputs::list (false, true);
        if (! sessions) return appOutputs::Session {};
        appOutputs::Session next;
        for (const auto& s : *sessions)
            if (s.path.equalsIgnoreCase (rule->path)) { next = s; break; }
        if (! rule->automatic) return next;
        if (process && WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT
            && next.activePids == source.activePids)
        {
            next.path = source.path;
            next.pid = source.pid;
            next.started = source.started;
            next.multipleProcesses = source.multipleProcesses;
            return next;
        }
        next.path = rule->path;
        if (next.activeDevices.isEmpty()) next.pid = 0;
        return appOutputs::processTree (std::move (next), appOutputs::running (rule->path));
    };
    auto changed = [&] (const appOutputs::Session& next)
    {
        return next.pid != source.pid || next.started != source.started || next.activeDevices != source.activeDevices
            || next.multipleProcesses != source.multipleProcesses;
    };
    auto stop = [&]
    {
        if (engine.isOpen())
        {
            if (! engine.stop()) TerminateProcess (GetCurrentProcess(), 7);
            plugins.reset();
        }
        data->input = data->output = 0;
        data->voiceOutput = VoiceOutput::none;
    };
    while (! data->stop && WaitForSingleObject (parent.get(), 0) == WAIT_TIMEOUT)
    {
        const auto now = GetTickCount64();
        data->heartbeat = now;
        if (profileLoaded) plugins.update();
        if (group->followsWindows() && now >= checkOutput)
        {
            checkOutput = now + 250;
            const auto output = group->currentOutput();
            if (output != target.output)
            {
                // Keep the source session, SAR assignment and plug-ins while reopening playback.
                stop();
                target.output = output;
                scan = retry = 0;
                if (output.isEmpty())
                {
                    automatic.reset();
                    process.reset();
                    source = {};
                }
            }
        }
        const auto waitingToRetry = rule->automatic && now < retry;
        if (target.output.isNotEmpty() && ! waitingToRetry && now >= scan && ! profileFailed)
        {
            scan = now + (automatic ? (data->state == State::playing || data->state == State::ready ? 250 : 100) : engine.isOpen() ? 400 : 800);
            auto next = activeSession();
            const auto candidate = check (*rule, &next, true);
            const bool switching = candidate == State::switching;
            // Windows can report both streams, or neither, while a player moves.
            // Keep the assignment stable but stay muted until only the sink is active.
            const bool moving = automatic && automatic->assigned && ! next.multipleProcesses
                && next.activeDevices.contains (automatic->id, true);
            if (automatic && process && WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT
                && (candidate == State::waiting || (next.pid == source.pid && next.started == source.started && (switching || moving))))
            {
                source.activeDevices = next.activeDevices;
                source.activePids = next.activePids;
                source.sessionPid = next.sessionPid;
                source.sessionStarted = next.sessionStarted;
                routing = automatic->prepare (*rule, source);
            }
            else if (changed (next) || ! process || (! rule->automatic && ! endpoint))
            {
                stop();
                automatic.reset();
                process.reset();
                endpoint.Reset();
                if ((candidate == State::playing || switching) && ! ancestor (next.pid))
                {
                    process.reset (OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, next.pid));
                    FILETIME created {}, exited {}, kernel {}, user {};
                    if (! process || ! GetProcessTimes (process.get(), &created, &exited, &kernel, &user)
                        || next.started != ((static_cast<juce::int64> (created.dwHighDateTime) << 32) | created.dwLowDateTime))
                        process.reset();
                    else if (switching)
                    {
                        automatic = std::make_unique<AutomaticRoute>();
                        routing = automatic->prepare (*rule, next);
                    }
                    else endpoint = volume (next.activeDevices[0]);
                }
                source = std::move (next);
            }
        }
        BOOL muted = FALSE;
        const bool live = process && WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT;
        auto state = check (*rule, &source, live && endpoint && SUCCEEDED (endpoint->GetMute (&muted)) && muted);
        if (automatic) state = live ? routing : State::waiting;
        else if (state == State::switching) state = State::deviceError;
        if (profileFailed) state = State::profileError;
        else if (target.output.isEmpty()) state = State::deviceError;
        else if (state == State::audible && (! live || ! endpoint)) state = State::deviceError;
        const auto currentVoice = data->voiceOutput.load();
        const auto voice = automatic ? voiceOutputFor (*rule, source, automatic->id, currentVoice) : VoiceOutput::none;
        if (voice != currentVoice && engine.isOpen()) stop();
        if (state != State::playing && state != State::switching) stop();
        else if (! engine.isOpen() && now >= retry)
        {
            data->state = State::starting;
            AudioRoute route;
            if (automatic && rule->usesVoiceOutput())
            {
                route.inputId = automatic->id;
                route.renderLoopback = true;
                if (voice == VoiceOutput::communications)
                    route.playbackMode = WasapiStream::Mode::communications;
            }
            else route.processId = source.pid;
            route.outputId = rule->output;
            if (! profileLoaded)
            {
                profileLoaded = plugins.load (paths, rule->profile, route.bufferFrames);
                profileFailed = ! profileLoaded;
                if (profileLoaded && ! plugins.empty()) data->editorHost = GetCurrentProcessId();
            }
            if (profileLoaded && ! data->stop && WaitForSingleObject (process.get(), 0) == WAIT_TIMEOUT
                     && (automatic || (SUCCEEDED (endpoint->GetMute (&muted)) && muted)) && engine.open (route).wasOk())
            {
                // Loading a plug-in or activating WASAPI may outlast the original session.
                if (changed (activeSession()) || data->stop || WaitForSingleObject (parent.get(), 0) != WAIT_TIMEOUT
                    || WaitForSingleObject (process.get(), 0) != WAIT_TIMEOUT
                    || (! automatic && (FAILED (endpoint->GetMute (&muted)) || ! muted)))
                {
                    stop();
                    scan = 0;
                    continue;
                }
                engine.setMuted (automatic != nullptr, true);
                if (engine.start().wasOk()) data->voiceOutput = voice;
            }
            // Retry once with ordinary playback. Revalidate the session before unmuting.
            if (voice == VoiceOutput::communications && ! engine.isOpen() && ! engine.hasHangingPlugin() && profileLoaded)
            {
                data->voiceOutput = VoiceOutput::fallback;
                continue;
            }
        }
        if ((state == State::playing || state == State::switching) && ! engine.isRunning())
        {
            stop();
            if (now >= retry) retry = now + 3000;
            state = profileFailed ? State::profileError : State::deviceError;
        }
        if (automatic && engine.isRunning())
        {
            state = automatic->connect (*rule, source);
            engine.setMuted (state != State::playing, true);
        }
        const auto delay = rule->automatic && ! waitingToRetry ? reconnect.delay (state, now) : 0u;
        if (delay || (automatic && (state == State::profileError || state == State::routingConflict)))
        {
            stop();
            automatic.reset();
            data->state = state == State::sinkError ? sarProblem().value_or (state) : state;
            if (! delay) break;
            // Release our route before waiting. Revalidate the process, session and output on retry.
            process.reset();
            source = {};
            scan = retry = GetTickCount64() + delay;
            continue;
        }
        if (engine.isRunning())
        {
            const auto peaks = engine.takePeaks();
            data->input = peaks.input;
            data->output = peaks.output;
            data->dropouts = engine.counters().dropouts;
        }
        if (! waitingToRetry) data->state = state;
        const auto handle = parent.get();
        MsgWaitForMultipleObjects (1, &handle, FALSE, engine.isRunning() ? 40 : 150, QS_ALLINPUT);
        MSG msg {};
        for (int i = 0; i < 32 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
    }
    stop();
    plugins.release();
    return 0;
}
