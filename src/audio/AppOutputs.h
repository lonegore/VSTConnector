#pragma once

#include "state/CableStore.h"

// Windows persists the output per application. The PID is only a key into a live session.
namespace appOutputs
{
struct Session
{
    unsigned pid = 0;
    juce::String path, output, console, cableId;
    juce::int64 started = 0;
    juce::StringArray activeCables;
    juce::String previousCable;
    bool capture = false;
    juce::StringArray activeDevices;
    bool multipleProcesses = false;
    std::vector<unsigned> activePids;
    unsigned sessionPid = 0;
    juce::int64 sessionStarted = 0;
    std::vector<std::function<float()>> meters;
    bool hasSignal() const;
    bool usesDefault() const { return output.isEmpty() && console.isEmpty(); }
    bool needsRestore (const CableStore::Binding&) const;
};
using Sessions = std::vector<Session>;
std::optional<Sessions> list (bool capture = false, bool sessionsOnly = false, bool withMeters = false);
struct Process { unsigned pid, parent; juce::int64 started; juce::String path; };
std::vector<Process> running (const juce::String& path = {});
Sessions playbackChoices (Sessions sessions, const std::vector<Process>& processes, const juce::StringArray& saved);
Session processTree (Session session, const std::vector<Process>& processes);
bool communicationsOnly (const juce::String& path);
bool assign (const Session&, const VirtualCable&, bool reset);
enum class RouteResult { applied, unavailable, conflict };
RouteResult routeApplication (const Session&, const juce::String& windowsId, bool reset);
juce::StringArray restore (const juce::File&, const CableStore::Bindings&, const Sessions&,
                           const std::function<bool (const Session&, const VirtualCable&, bool)>&);
}
