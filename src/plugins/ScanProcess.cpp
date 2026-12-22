#include "plugins/ScanProcess.h"

#include "plugins/PluginHost.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <vector>

namespace
{

constexpr size_t maxAnswerBytes = 4 * 1024 * 1024;
constexpr size_t maxPluginsPerModule = 1000;
constexpr auto answerTag = "SCANRESULT";

struct HandleCloser
{
    void operator() (HANDLE handle) const noexcept { CloseHandle (handle); }
};

using Handle = std::unique_ptr<void, HandleCloser>;

struct Child
{
    Handle job;
    Handle process;
    Handle answer;

    void stop() const
    {
        // Job termination is asynchronous. Let the worker exit before reporting completion.
        if (! TerminateJobObject (job.get(), 1))
            TerminateProcess (process.get(), 1);
        WaitForSingleObject (process.get(), 1000);
    }
};

/** Starts the child with nothing inherited except the write end of the pipe. */
std::optional<Child> launch (const juce::File& executable, const PluginCandidate& candidate)
{
    SECURITY_ATTRIBUTES inheritable { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE };
    HANDLE readEnd = nullptr, writeEnd = nullptr;

    if (! CreatePipe (&readEnd, &writeEnd, &inheritable, 1 << 16))
        return {};

    Child child;
    child.answer.reset (readEnd);
    const Handle childSide (writeEnd);
    SetHandleInformation (readEnd, HANDLE_FLAG_INHERIT, 0);

    SIZE_T listBytes = 0;
    InitializeProcThreadAttributeList (nullptr, 1, 0, &listBytes);
    std::vector<std::byte> listMemory (listBytes);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (listMemory.data());

    if (! InitializeProcThreadAttributeList (list, 1, 0, &listBytes))
        return {};

    const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype (&DeleteProcThreadAttributeList)> listOwner (
        list, &DeleteProcThreadAttributeList);

    if (! UpdateProcThreadAttribute (list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &writeEnd, sizeof (writeEnd), nullptr, nullptr))
        return {};

    STARTUPINFOEXW startup {};
    startup.StartupInfo.cb = sizeof (startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_FORCEOFFFEEDBACK;
    startup.StartupInfo.hStdOutput = writeEnd;
    startup.lpAttributeList = list;

    auto command = executable.getFullPathName().quoted() + " " + scanprocess::commandLineSwitch + " " + candidate.formatName
                 + " " + candidate.path.quoted();

    // If this process dies, Windows closes the job and with it the child.
    child.job.reset (CreateJobObjectW (nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (! child.job || ! SetInformationJobObject (child.job.get(), JobObjectExtendedLimitInformation, &limits, sizeof (limits)))
        return {};

    PROCESS_INFORMATION process {};
    constexpr DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT;

    if (! CreateProcessW (nullptr, const_cast<wchar_t*> (command.toWideCharPointer()), nullptr, nullptr, TRUE, flags, nullptr,
                          nullptr, &startup.StartupInfo, &process))
        return {};

    child.process.reset (process.hProcess);
    const Handle mainThread (process.hThread);
    if (! AssignProcessToJobObject (child.job.get(), process.hProcess) || ResumeThread (process.hThread) == static_cast<DWORD> (-1))
    {
        TerminateProcess (process.hProcess, 1);
        WaitForSingleObject (process.hProcess, 1000);
        return {};
    }
    return child;
}

/** Moves whatever is waiting in the pipe into the answer. False when it is too long. */
bool readAvailable (HANDLE pipe, juce::MemoryOutputStream& answer)
{
    char buffer[4096];
    DWORD available = 0, read = 0;

    while (PeekNamedPipe (pipe, nullptr, 0, nullptr, &available, nullptr) && available > 0)
    {
        if (! ReadFile (pipe, buffer, juce::jmin (available, static_cast<DWORD> (sizeof (buffer))), &read, nullptr))
            break;

        answer.write (buffer, read);

        if (answer.getDataSize() > maxAnswerBytes)
            return false;
    }

    return true;
}

/** Some VST3 plugins name the binary inside their bundle instead of the bundle. */
bool belongsTo (const juce::String& path, const PluginCandidate& candidate)
{
    return path.equalsIgnoreCase (candidate.path)
        || (juce::File::isAbsolutePath (path) && juce::File (path).isAChildOf (juce::File (candidate.path)));
}

/** Trusts nothing: the text comes from a process that has run third-party code. */
bool parseAnswer (const juce::String& text, const PluginCandidate& candidate, std::vector<juce::PluginDescription>& plugins)
{
    const auto xml = juce::parseXML (text);

    if (xml == nullptr || ! xml->hasTagName (answerTag))
        return false;

    for (const auto* element : xml->getChildIterator())
    {
        juce::PluginDescription plugin;

        if (! plugin.loadFromXml (*element) || plugin.name.isEmpty() || plugin.pluginFormatName != candidate.formatName
            || ! belongsTo (plugin.fileOrIdentifier, candidate) || plugins.size() >= maxPluginsPerModule)
            return false;

        plugins.push_back (std::move (plugin));
    }

    return true;
}

} // namespace

ScannedModule scanprocess::check (const juce::File& executable, const PluginCandidate& candidate, int timeoutMs,
                                  const std::function<bool()>& shouldCancel)
{
    ScannedModule result;
    result.file = candidate;
    const auto child = launch (executable, candidate);

    if (! child.has_value())
    {
        result.outcome = ScanOutcome::invalidAnswer;
        return result;
    }

    juce::MemoryOutputStream answer;
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG> (timeoutMs);

    for (;;)
    {
        const auto hasEnded = WaitForSingleObject (child->process.get(), 20) == WAIT_OBJECT_0;

        if (! readAvailable (child->answer.get(), answer))
        {
            child->stop();
            result.outcome = ScanOutcome::invalidAnswer;
            return result;
        }

        if (hasEnded)
            break;

        if (shouldCancel() || GetTickCount64() > deadline)
        {
            child->stop();
            result.outcome = ScanOutcome::timedOut;
            return result;
        }
    }

    DWORD exitCode = 0;
    GetExitCodeProcess (child->process.get(), &exitCode);

    if (exitCode != 0)
        result.outcome = ScanOutcome::crashed;
    else if (! parseAnswer (answer.toUTF8(), candidate, result.plugins))
        result.outcome = ScanOutcome::invalidAnswer;
    else if (result.plugins.empty())
        result.outcome = ScanOutcome::notAPlugin;

    if (result.outcome != ScanOutcome::ok)
        result.plugins.clear();

    return result;
}

int scanprocess::runChild (const juce::StringArray& arguments)
{
    if (arguments.size() != 3)
        return 2;

    SetErrorMode (SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    // The plugin must not be able to write into the answer.
    const auto output = GetStdHandle (STD_OUTPUT_HANDLE);
    SetStdHandle (STD_OUTPUT_HANDLE, nullptr);

    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    PluginHost host;
    juce::OwnedArray<juce::PluginDescription> found;
    host.describe (arguments[1], arguments[2].unquoted(), found);

    juce::XmlElement xml (answerTag);

    for (const auto* plugin : found)
        xml.addChildElement (plugin->createXml().release());

    const auto text = xml.toString().toStdString();
    DWORD written = 0;
    const auto complete = WriteFile (output, text.data(), static_cast<DWORD> (text.size()), &written, nullptr)
                       && written == text.size();

    // The answer is out. Skipping the plugin's shutdown code avoids crashes and delays there.
    TerminateProcess (GetCurrentProcess(), complete ? 0 : 3);
    return 0;
}
