#pragma once

#include "plugins/PluginCatalog.h"
#include "state/Settings.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <vector>

/** Finds plugin files below the given folders. Opens no plugin.

    Bundles are not searched for further files, links that lead in circles are followed once and
    a file that is reachable through two roots is listed once.
*/
std::vector<PluginCandidate> findPluginCandidates (const std::vector<PluginFolder>& folders,
                                                   const std::function<bool()>& shouldCancel);

/** True for "C:\" and the like, which are never scanned as a whole. */
bool isWholeDrive (const juce::File& folder);

/** Updates a catalogue in the background. All callbacks arrive on the message thread.

    Several modules are checked at the same time, each in its own process, so one slow plugin
    does not hold up the others.
*/
class PluginScanner : private juce::Thread, private juce::AsyncUpdater
{
public:
    enum class Mode
    {
        changedFiles, // modules that are new, replaced or failed in the last scan
        everything
    };

    struct Progress
    {
        int done = 0;
        int total = 0;
        juce::String current; // the check that has been running longest
    };

    /** The executable must understand --scan-one. */
    explicit PluginScanner (juce::File executable, int timeoutMs = 60000);
    ~PluginScanner() override;

    /** Another module has been checked; catalogSoFar() already contains it. */
    std::function<void()> onProgress;

    /** Receives the new catalogue. After cancelling it holds the old entries plus those that
        were already checked. */
    std::function<void (PluginCatalog)> onFinished;

    void start (PluginCatalog known, std::vector<PluginFolder> folders, Mode mode);

    /** Checks one file again, for example after a crash. */
    void startSingle (PluginCatalog known, PluginCandidate candidate);
    void cancel() { signalThreadShouldExit(); }

    bool isScanning() const noexcept { return scanning; }
    Progress progress() const;
    PluginCatalog catalogSoFar() const;

private:
    void run() override;
    void handleAsyncUpdate() override;
    void launch (PluginCatalog known);

    std::vector<PluginCandidate> modulesToCheck (const std::vector<PluginCandidate>& found) const;
    void checkAll (const std::vector<PluginCandidate>& modules);
    ScannedModule check (const PluginCandidate& module);
    void finish (ScannedModule module);

    const juce::File executable;
    const int timeoutMs;

    // Written before the thread starts, owned by the thread until it has ended.
    std::vector<PluginFolder> folders;
    std::vector<PluginCandidate> single;
    Mode mode = Mode::changedFiles;

    // Shared by the threads that check modules.
    juce::CriticalSection lock;
    PluginCatalog catalog;
    juce::StringArray running;
    int numDone = 0, numToCheck = 0;

    std::atomic<bool> threadDone { false };
    bool scanning = false; // message thread

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginScanner)
};
