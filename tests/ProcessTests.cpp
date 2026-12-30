#include "TestSupport.h"
#include "app/AppController.h"
#include "app/BackgroundAudio.h"
#include "app/Sha256.h"
#include "audio/SarPair.h"
#include "apo/CaptureSession.h"

#include <windows.h>
#include <filesystem>

namespace
{

/** The real program in a separate folder, seen from outside like a user or Windows would. */
class RunningApp
{
public:
    RunningApp (const juce::File& folder, const juce::String& arguments)
    {
        auto command = juce::File (TEST_APP_PATH).getFullPathName().quoted() + " --test-folder=" + folder.getFullPathName().quoted() + " " + arguments;
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);

        if (CreateProcessW (nullptr, const_cast<wchar_t*> (command.toWideCharPointer()), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            CloseHandle (process.hThread);
    }

    ~RunningApp()
    {
        if (isRunning())
            kill();

        CloseHandle (process.hProcess);
    }

    bool isRunning() const { return WaitForSingleObject (process.hProcess, 0) == WAIT_TIMEOUT; }

    /** Keeps handling messages: a second instance sends one to every JUCE program, this one included,
        and waits for the answer. */
    bool waitForExit (int milliseconds) const { return test::pumpUntil ([this] { return ! isRunning(); }, milliseconds); }

    void kill() const
    {
        TerminateProcess (process.hProcess, 99);
        WaitForSingleObject (process.hProcess, 5000);
    }

    DWORD exitCode() const
    {
        DWORD code = 0;
        GetExitCodeProcess (process.hProcess, &code);
        return code;
    }

    /** The visible main window, or nullptr. */
    HWND window() const
    {
        for (const auto handle : windows())
        {
            wchar_t title[64] {};
            GetWindowTextW (handle, title, 64);

            if (IsWindowVisible (handle) && juce::String (title) == "VST Connector")
                return handle;
        }

        return nullptr;
    }

    bool hasTrayWindowIcons() const
    {
        for (const auto handle : windows())
        {
            wchar_t name[64] {};
            GetClassNameW (handle, name, 64);

            if (juce::String (name) != "VSTConnectorTrayIcon")
                continue;

            for (const auto size : { ICON_SMALL, ICON_BIG, ICON_SMALL2 })
            {
                DWORD_PTR icon = 0;
                if (! SendMessageTimeoutW (handle, WM_GETICON, size, 0, SMTO_ABORTIFHUNG, 2000, &icon) || icon == 0)
                    return false;
            }

            return GetClassLongPtrW (handle, GCLP_HICON) != 0 && GetClassLongPtrW (handle, GCLP_HICONSM) != 0;
        }

        return false;
    }

    /** The way Windows asks a program to end when the user signs out. */
    bool endSession() const
    {
        for (const auto handle : windows())
        {
            DWORD_PTR result = 0;
            SendMessageTimeoutW (handle, WM_QUERYENDSESSION, 0, 0, SMTO_ABORTIFHUNG, 2000, &result);
        }

        return waitForExit (5000);
    }

private:
    std::vector<HWND> windows() const
    {
        struct Search
        {
            DWORD process;
            std::vector<HWND> found;
        } search { process.dwProcessId, {} };

        EnumWindows ([] (HWND handle, LPARAM parameter) -> BOOL
        {
            auto& target = *reinterpret_cast<Search*> (parameter);
            DWORD owner = 0;
            GetWindowThreadProcessId (handle, &owner);

            if (owner == target.process)
                target.found.push_back (handle);

            return TRUE;
        }, reinterpret_cast<LPARAM> (&search));
        return search.found;
    }

    PROCESS_INFORMATION process {};
};

/** Some build servers have no taskbar. The program then shows its window instead of the icon. */
bool hasTaskbar()
{
    return FindWindowW (L"Shell_TrayWnd", nullptr) != nullptr;
}

class ProcessTests final : public juce::UnitTest
{
public:
    ProcessTests() : UnitTest ("Program", "Process") {}

    void runTest() override
    {
        verifyStartupCombinations();

        if (hasTaskbar())
        {
            verifySingleInstance();
            verifyCableLifetime();
        }
        else
            logMessage ("  no taskbar: the tray tests are skipped");

        verifyKilledProgram();
        verifyUpdate();
    }

private:
    static juce::File settingsIn (const juce::File& folder) { return folder.getChildFile ("data").getChildFile ("settings.json"); }
    static juce::String logIn (const juce::File& folder) { return folder.getChildFile ("data").getChildFile ("log.txt").loadFileAsString(); }

    /** Devices that do not exist, so that no test can ever open a real one. */
    static Settings makeSettings()
    {
        auto settings = Settings::defaults();
        settings.language = Language::english;
        settings.input = { "missing-input", "Test microphone" };
        settings.output = { "missing-output", "Test cable" };
        settings.confirmedStart = settings.startSignature();
        settings.trayHintShown = true;
        settings.folders.clear();
        return settings;
    }

    void verifyUpdate()
    {
        beginTest ("Restart in place and clean only verified VST Connector backups");
        const test::TemporaryFolder folder;
        const auto stub = folder.path.getChildFile ("update-stub.exe");
        const auto testExecutable = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        expect (testExecutable.copyFileTo (stub));
        const juce::File app (TEST_APP_PATH);
        juce::MemoryBlock image;
        expect (app.loadFileAsData (image));
        const auto numbered = stub.getSiblingFile ("update-stub.exe2.previous");
        const auto legacy = stub.getSiblingFile ("update-stub." + sha256 (image).substring (0, 8).toUpperCase() + ".previous");
        const auto wrongHash = stub.getSiblingFile ("update-stub.01234567.previous");
        const auto unrelated = stub.getSiblingFile ("another.exe.previous");
        const auto linked = stub.getSiblingFile ("update-stub.exe3.previous");
        expect (app.copyFileTo (numbered) && app.copyFileTo (legacy) && app.copyFileTo (wrongHash) && app.copyFileTo (unrelated));
        expect (CreateHardLinkW (linked.getFullPathName().toWideCharPointer(), unrelated.getFullPathName().toWideCharPointer(), nullptr) != 0);
        expect (makeSettings().save (settingsIn (folder.path)).wasOk());
        juce::ChildProcess child;
        expect (child.start (juce::StringArray { stub.getFullPathName(), "--test-self-update" }, 0));
        expect (child.waitForProcessToFinish (10000) && child.getExitCode() == 0);
        expect (stub.hasIdenticalContentTo (juce::File (TEST_APP_PATH)));
        expect (stub.getSiblingFile ("update-stub.exe.previous").hasIdenticalContentTo (testExecutable));
        expect (test::pumpUntil ([&] { return logIn (folder.path).contains ("Start " VSTC_VERSION); }, 10000));

        // Only signal the tray window belonging to this copy.
        HWND tray = nullptr;
        expect (test::pumpUntil ([&]
        {
            HWND next = nullptr;
            while ((next = FindWindowExW (nullptr, next, L"VSTConnectorTrayIcon", nullptr)) != nullptr)
            {
                DWORD pid = 0;
                GetWindowThreadProcessId (next, &pid);
                if (const auto process = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid))
                {
                    wchar_t path[1024] {};
                    DWORD length = 1024;
                    std::error_code error;
                    const auto match = QueryFullProcessImageNameW (process, 0, path, &length)
                                    && std::filesystem::equivalent (path, stub.getFullPathName().toWideCharPointer(), error);
                    CloseHandle (process);
                    if (match)
                    {
                        tray = next;
                        return true;
                    }
                }
            }
            return false;
        }, 5000));
        if (tray != nullptr)
        {
            expect (test::pumpUntil ([&] { return ! numbered.exists() && ! legacy.exists(); }, 5000));
            expect (wrongHash.existsAsFile() && unrelated.existsAsFile() && linked.existsAsFile());
            expect (stub.getSiblingFile ("update-stub.exe.previous").hasIdenticalContentTo (testExecutable));
            PostMessageW (tray, WM_QUERYENDSESSION, 0, 0);
            expect (test::pumpUntil ([&] { return logIn (folder.path).contains ("Exit") && ! IsWindow (tray); }, 5000));
        }
    }

    void verifyStartupCombinations()
    {
        for (int combination = 0; combination < 8; ++combination)
        {
            const auto withWindows = (combination & 1) != 0, minimised = (combination & 2) != 0, processing = (combination & 4) != 0;
            beginTest (juce::String ("Startup: with Windows ") + (withWindows ? "on" : "off") + ", minimised " + (minimised ? "on" : "off")
                       + ", processing " + (processing ? "on" : "off"));

            const test::TemporaryFolder folder;
            const auto startupFolder = folder.path.getChildFile ("startup");
            startupFolder.createDirectory();
            startupFolder.getChildFile ("Other.lnk").replaceWithText ("foreign");
            StartupEntry entry (startupFolder, juce::File (TEST_APP_PATH));
            expect (entry.setEnabled (withWindows).wasOk());

            auto settings = makeSettings();
            settings.startMinimised = minimised;
            settings.startProcessing = processing;
            expect (settings.save (settingsIn (folder.path)).wasOk());

            const RunningApp app (folder.path, withWindows ? StartupEntry::argument : "");
            auto wasVisible = false;
            test::pumpUntil ([&] { wasVisible = wasVisible || app.window() != nullptr; return logIn (folder.path).isNotEmpty() && (wasVisible || (minimised && hasTaskbar())); }, 5000);

            for (int check = 0; check < 60; ++check)
            {
                wasVisible = wasVisible || app.window() != nullptr;
                juce::Thread::sleep (10);
            }

            expect (app.isRunning());
            expect (wasVisible == (! minimised || ! hasTaskbar()), "visible window");
            expect (app.hasTrayWindowIcons(), "tray window icons on startup");
            expect (logIn (folder.path).contains ("Waiting for the chain and the devices") == processing);
            expect (! logIn (folder.path).contains ("Processing started"));
            expect (app.endSession());
            expectEquals (static_cast<int> (app.exitCode()), 0);

            juce::String warning;
            const auto after = Settings::load (settingsIn (folder.path), warning);
            expect (after.startMinimised == minimised && after.startProcessing == processing && warning.isEmpty());
            expect (entry.isEnabled() == withWindows);
            expectEquals (startupFolder.getNumberOfChildFiles (juce::File::findFiles), withWindows ? 2 : 1);
            expectEquals (startupFolder.getChildFile ("Other.lnk").loadFileAsString(), juce::String ("foreign"));
        }
    }

    void verifySingleInstance()
    {
        beginTest ("A second automatic start changes nothing, a second manual start shows the window");
        const test::TemporaryFolder folder;
        auto settings = makeSettings();
        settings.startMinimised = true;
        expect (settings.save (settingsIn (folder.path)).wasOk());

        const RunningApp app (folder.path, StartupEntry::argument);
        expect (test::pumpUntil ([&] { return logIn (folder.path).isNotEmpty(); }, 5000));
        juce::Thread::sleep (300);
        {
            const RunningApp second (folder.path, StartupEntry::argument);
            expect (second.waitForExit (5000));
            juce::Thread::sleep (200);
            expect (app.window() == nullptr && app.isRunning());
        }
        {
            const RunningApp third (folder.path, "");
            expect (third.waitForExit (5000));
            expect (test::pumpUntil ([&] { return app.window() != nullptr; }, 2000));
        }

        beginTest ("Closing the window keeps the program in the tray");
        PostMessageW (app.window(), WM_CLOSE, 0, 0);
        expect (test::pumpUntil ([&] { return app.window() == nullptr; }, 2000));
        expect (app.isRunning());
        expect (app.hasTrayWindowIcons(), "tray window icons after closing the main window");
        expect (app.endSession());
        expect (! folder.path.getChildFile ("data").getChildFile ("session.json").exists());
    }

    void verifyCableLifetime()
    {
        beginTest ("A simulated cable keeps advancing across tray, UI exit and UI restart");
        const test::TemporaryFolder folder;
        const auto options = BackgroundAudio::testOptions (folder.path, juce::File (TEST_APP_PATH));
        auto settings = makeSettings();
        settings.startProcessing = settings.startMinimised = false;
        const VirtualCable cable { "Process test" };
        expect (settings.save (options.paths.settings()).wasOk());
        expect (CableStore::save (options.paths.cables(), { cable }).wasOk());
        const auto key = options.capturePrefix + "SAR-" + cable.id;
        const apo::Handle mapping (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                       sizeof (sar::Section), key.toWideCharPointer()));
        std::unique_ptr<sar::Section, apo::ViewCloser> rings (
            static_cast<sar::Section*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (sar::Section))));
        expect (rings != nullptr);
        if (! rings)
            return;

        const auto advancing = [&]
        {
            const auto before = sar::load (rings->recording.position);
            return test::pumpUntil ([&] { return sar::load (rings->recording.position) != before; }, 3000);
        };
        {
            const RunningApp app (folder.path, "");
            expect (test::pumpUntil ([&] { return app.window() != nullptr; }, 5000) && advancing());
            // A second engine would initialise this register back to one.
            std::atomic_ref (rings->recording.generation).store (3u);
            if (const auto window = app.window())
                PostMessageW (window, WM_CLOSE, 0, 0);
            expect (test::pumpUntil ([&] { return ! app.window(); }, 2000) && app.isRunning() && advancing());
            expect (app.endSession());
        }
        expect (advancing(), "The cable stopped with the first interface");
        {
            const RunningApp reopened (folder.path, "");
            expect (test::pumpUntil ([&] { return reopened.window() != nullptr; }, 5000) && advancing());
            expect (reopened.endSession());
        }
        expect (advancing() && sar::load (rings->recording.generation) == 3, "The interface replaced its background cable");
        AppController client (options);
        expect (client.directRoutes().stopBackground());
        const auto stopped = sar::load (rings->recording.position);
        expect (! test::pumpUntil ([&] { return sar::load (rings->recording.position) != stopped; }, 150));
    }

    void verifyKilledProgram()
    {
        beginTest ("Windows autostart resumes processing after the settled process is killed");
        const test::TemporaryFolder folder;
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst2FormatName, juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").getFullPathName(), found);
        expect (! found.isEmpty());

        Profile profile;
        profile.name = "Test";
        profile.effects.push_back ({ .plugin = *found.getFirst() });
        expect (ProfileStore (folder.path.getChildFile ("data").getChildFile ("profiles")).save (profile).wasOk());
        auto settings = makeSettings();
        settings.activeProfileId = profile.id;
        settings.startMinimised = settings.startProcessing = true;
        settings.confirmedStart = settings.startSignature();
        expect (settings.save (settingsIn (folder.path)).wasOk());
        {
            const RunningApp app (folder.path, "");
            expect (test::pumpUntil ([&] { return logIn (folder.path).isNotEmpty(); }, 5000));
            juce::Thread::sleep (700);
            app.kill();
        }
        const auto waiting = "Waiting for the chain and the devices";
        expect (logIn (folder.path).contains (waiting));
        expect (! logIn (folder.path).contains ("interrupted"));
        {
            const RunningApp app (folder.path, StartupEntry::argument);
            expect (test::pumpUntil ([&] { return logIn (folder.path).fromFirstOccurrenceOf (waiting, false, false).contains (waiting); }, 5000));
            expect (! logIn (folder.path).contains ("The previous run was interrupted"));
            expect (app.isRunning() && app.endSession());
        }
        Profile after;
        juce::String warning;
        expect (ProfileStore (folder.path.getChildFile ("data").getChildFile ("profiles")).load (profile.id, after, warning).wasOk());
        expect (after.effects.size() == 1 && warning.isEmpty(), "the profile survives");
    }
};

ProcessTests processTests;

} // namespace
