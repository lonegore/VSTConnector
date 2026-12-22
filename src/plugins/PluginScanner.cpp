#include "plugins/PluginScanner.h"

#include "plugins/PluginHost.h"
#include "plugins/ScanProcess.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <set>
#include <thread>

namespace
{

constexpr auto maxDepth = 12;
constexpr auto maxParallelChecks = 6;

/** Half of the processors, so that the rest of the computer stays responsive. */
int numParallelChecks()
{
    return juce::jlimit (1, maxParallelChecks, juce::SystemStats::getNumCpus() / 2);
}

/** A failure without a delay. Checking again is cheap, and the cause may be gone, for example a
    missing licence. */
bool isQuickFailure (ScanOutcome outcome)
{
    return outcome == ScanOutcome::crashed || outcome == ScanOutcome::invalidAnswer;
}

/** Follows links, so that one file or folder has one name. */
juce::String canonicalKey (const juce::File& file)
{
    std::error_code error;
    const auto path = std::filesystem::canonical (file.getFullPathName().toWideCharPointer(), error);
    return (error ? file.getFullPathName() : juce::String (path.c_str())).toLowerCase();
}

/** The file that decides whether a module has changed: the DLL itself, also inside a bundle. */
juce::File binaryOf (const juce::File& module)
{
    if (! module.isDirectory())
        return module;

    const auto binaries = module.getChildFile ("Contents").getChildFile ("x86_64-win").findChildFiles (juce::File::findFiles, false, "*.vst3");
    return binaries.isEmpty() ? juce::File() : binaries.getFirst();
}

juce::String stampOf (const juce::File& module)
{
    const auto binary = binaryOf (module);
    return juce::String (binary.getSize()) + "-" + juce::String (binary.getLastModificationTime().toMilliseconds());
}

/** Reads the PE header, so that 32-bit files need no child process to be recognised. */
bool isX64Binary (const juce::File& file)
{
    juce::FileInputStream stream (file);
    IMAGE_DOS_HEADER dos {};

    if (stream.failedToOpen() || stream.read (&dos, sizeof (dos)) != sizeof (dos) || dos.e_magic != IMAGE_DOS_SIGNATURE)
        return false;

    DWORD signature = 0;
    WORD machine = 0;
    return stream.setPosition (dos.e_lfanew) && stream.read (&signature, sizeof (signature)) == sizeof (signature)
        && signature == IMAGE_NT_SIGNATURE && stream.read (&machine, sizeof (machine)) == sizeof (machine)
        && machine == IMAGE_FILE_MACHINE_AMD64;
}

class CandidateSearch
{
public:
    explicit CandidateSearch (const std::function<bool()>& cancel) : shouldCancel (cancel) {}

    void searchFolder (const juce::File& folder, int depth)
    {
        if (depth > maxDepth || shouldCancel() || ! visitedFolders.insert (canonicalKey (folder)).second)
            return;

        // The VST3 folder may hold support DLLs, which are not VST2 plugins.
        const auto insideVst3Folder = folder.getFullPathName().containsIgnoreCase ("\\VST3\\")
                                   || folder.getFileName().equalsIgnoreCase ("VST3");

        for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories))
        {
            const auto& file = entry.getFile();

            if (file.hasFileExtension ("vst3"))
                add (file, PluginHost::vst3FormatName);
            else if (entry.isDirectory())
                searchFolder (file, depth + 1);
            else if (file.hasFileExtension ("dll") && ! insideVst3Folder)
                add (file, PluginHost::vst2FormatName);
        }
    }

    std::vector<PluginCandidate> found;

private:
    void add (const juce::File& file, const char* format)
    {
        if (visitedFiles.insert (canonicalKey (file)).second)
            found.push_back ({ file.getFullPathName(), format, stampOf (file) });
    }

    const std::function<bool()>& shouldCancel;
    std::set<juce::String> visitedFolders;
    std::set<juce::String> visitedFiles;
};

} // namespace

bool isWholeDrive (const juce::File& folder)
{
    return folder.getParentDirectory() == folder;
}

std::vector<PluginCandidate> findPluginCandidates (const std::vector<PluginFolder>& folders,
                                                   const std::function<bool()>& shouldCancel)
{
    CandidateSearch search (shouldCancel);

    for (const auto& folder : folders)
        if (folder.enabled && juce::File::isAbsolutePath (folder.path))
            if (const juce::File root (folder.path); root.isDirectory() && ! isWholeDrive (root))
                search.searchFolder (root, 0);

    std::sort (search.found.begin(), search.found.end(), [] (const PluginCandidate& a, const PluginCandidate& b)
               { return a.path.compareIgnoreCase (b.path) < 0; });
    return std::move (search.found);
}

PluginScanner::PluginScanner (juce::File scannerExecutable, int timeout)
    : juce::Thread ("Plugin scan"), executable (std::move (scannerExecutable)), timeoutMs (timeout)
{
}

PluginScanner::~PluginScanner()
{
    // The child is ended through its job as soon as the thread notices the request.
    stopThread (-1);
    cancelPendingUpdate();
}

void PluginScanner::start (PluginCatalog known, std::vector<PluginFolder> searchFolders, Mode newMode)
{
    if (scanning)
        return;

    folders = std::move (searchFolders);
    single.clear();
    mode = newMode;
    launch (std::move (known));
}

void PluginScanner::startSingle (PluginCatalog known, PluginCandidate candidate)
{
    if (scanning)
        return;

    candidate.stamp = stampOf (candidate.path);
    single = { std::move (candidate) };
    launch (std::move (known));
}

void PluginScanner::launch (PluginCatalog known)
{
    stopThread (-1);
    catalog = std::move (known);
    running.clear();
    numDone = numToCheck = 0;
    scanning = true;
    threadDone.store (false);
    startThread (juce::Thread::Priority::low);
}

PluginScanner::Progress PluginScanner::progress() const
{
    const juce::ScopedLock scope (lock);
    return { numDone, numToCheck, running[0] };
}

PluginCatalog PluginScanner::catalogSoFar() const
{
    const juce::ScopedLock scope (lock);
    return catalog;
}

void PluginScanner::run()
{
    if (single.empty())
    {
        const auto found = findPluginCandidates (folders, [this] { return threadShouldExit(); });
        checkAll (modulesToCheck (found));

        if (! threadShouldExit())
        {
            const juce::ScopedLock scope (lock);
            catalog.keepOnly (found);
        }
    }
    else
    {
        checkAll (single);
    }

    threadDone.store (true);
    triggerAsyncUpdate();
}

std::vector<PluginCandidate> PluginScanner::modulesToCheck (const std::vector<PluginCandidate>& found) const
{
    if (mode == Mode::everything)
        return found;

    std::vector<PluginCandidate> changed;
    std::copy_if (found.begin(), found.end(), std::back_inserter (changed), [this] (const PluginCandidate& module)
    {
        const auto* known = catalog.find (module.path);
        return known == nullptr || known->file.stamp != module.stamp || isQuickFailure (known->outcome);
    });
    return changed;
}

void PluginScanner::checkAll (const std::vector<PluginCandidate>& modules)
{
    {
        const juce::ScopedLock scope (lock);
        numToCheck = static_cast<int> (modules.size());
    }

    std::atomic<size_t> next { 0 };
    std::vector<PluginCandidate> failed;
    const auto numThreads = std::min (static_cast<size_t> (numParallelChecks()), modules.size());

    const auto work = [&]
    {
        for (auto index = next.fetch_add (1); index < modules.size() && ! threadShouldExit(); index = next.fetch_add (1))
        {
            auto result = check (modules[index]);

            if (numThreads > 1 && isQuickFailure (result.outcome))
            {
                const juce::ScopedLock scope (lock);
                failed.push_back (modules[index]);
                triggerAsyncUpdate(); // The oldest running check may have changed before the retry.
            }
            else
            {
                finish (std::move (result));
            }
        }
    };

    std::vector<std::thread> threads;

    for (size_t index = 1; index < numThreads; ++index)
        threads.emplace_back (work);

    work();

    for (auto& thread : threads)
        thread.join();

    // Plugins of one vendor may get in each other's way when they start together, for example
    // over a shared settings file. Only a failure without company counts.
    for (const auto& module : failed)
        if (! threadShouldExit())
            finish (check (module));
}

ScannedModule PluginScanner::check (const PluginCandidate& module)
{
    const auto name = juce::File (module.path).getFileNameWithoutExtension();
    {
        const juce::ScopedLock scope (lock);
        running.add (name);
    }
    triggerAsyncUpdate();

    auto result = isX64Binary (binaryOf (module.path))
                    ? scanprocess::check (executable, module, timeoutMs, [this] { return threadShouldExit(); })
                    : ScannedModule { module, ScanOutcome::wrongArchitecture, {} };

    const juce::ScopedLock scope (lock);
    running.remove (running.indexOf (name));
    return result;
}

void PluginScanner::finish (ScannedModule module)
{
    // A check that was cut short says nothing about the plugin.
    if (threadShouldExit())
        return;

    {
        const juce::ScopedLock scope (lock);
        catalog.put (std::move (module));
        ++numDone;
    }
    triggerAsyncUpdate();
}

void PluginScanner::handleAsyncUpdate()
{
    if (! threadDone.load())
    {
        if (onProgress)
            onProgress();

        return;
    }

    stopThread (-1);
    // A progress update can see threadDone while the final notification is still queued.
    cancelPendingUpdate();
    scanning = false;

    if (onFinished)
        onFinished (std::move (catalog));
}
