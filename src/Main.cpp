#include "app/AppController.h"
#include "app/BackgroundAudio.h"
#include "audio/CableService.h"
#include "audio/ApplicationAudio.h"
#include "audio/StreamAudio.h"
#include "app/CaptureSetup.h"
#include "apo/CaptureSession.h"
#include "app/Strings.h"
#include "app/Updates.h"
#include "plugins/ScanProcess.h"
#include "ui/MainWindow.h"
#include "ui/Menus.h"
#include "ui/TrayIcon.h"

#include <juce_gui_extra/juce_gui_extra.h>

namespace
{

/** For tests: a separate data and startup folder, and with them a separate single instance. */
constexpr auto testFolderSwitch = "--test-folder";

juce::File testFolder()
{
    const juce::ArgumentList arguments ({}, juce::JUCEApplicationBase::getCommandLineParameterArray());
    const auto path = arguments.getValueForOption (testFolderSwitch);
    return juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
}

bool isAutostart (const juce::String& commandLine)
{
    return juce::StringArray::fromTokens (commandLine, true).contains (StartupEntry::argument);
}

bool isEngine()
{
    return juce::JUCEApplicationBase::getCommandLineParameterArray().contains (StartupEntry::engineArgument);
}

} // namespace

/** Connects the model with the window and the tray icon. */
class Application final : public juce::JUCEApplication, private juce::ChangeListener
{
    const juce::String getApplicationName() override
    {
        const auto folder = testFolder();
        auto name = folder == juce::File() ? juce::String ("VST Connector") : "VST Connector test " + juce::String::toHexString (folder.hashCode64());
        return isEngine() ? name + " APO" : name;
    }

    const juce::String getApplicationVersion() override { return VSTC_RELEASE; }
    bool moreThanOneInstanceAllowed() override { return false; }

    void initialise (const juce::String&) override
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const auto folder = testFolder();
        const auto executable = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        auto options = folder == juce::File() ? AppController::Options { AppPaths::forCurrentUser(), StartupEntry::userStartupFolder(), executable, 60.0,
                                                                         CaptureSetup::Places::ofWindows(), apo::systemPrefix }
                                             : BackgroundAudio::testOptions (folder, executable);
        options.role = isEngine() ? AppController::Role::engine : AppController::Role::interfaceOnly;
        if (! isEngine() && folder == juce::File())
            options.openMeter = WasapiStream::openMeter;
        controller = std::make_unique<AppController> (std::move (options));
        trayIcon = std::make_unique<TrayIcon> (*controller, isEngine());
        trayIcon->onSessionEnd = [this] { systemRequestedQuit(); };
        if (isEngine())
        {
            controller->launch();
            return;
        }
        window = std::make_unique<MainWindow> (*controller);
        window->onCloseRequest = [this] { closeToTray(); };
        trayIcon->onClick = [this] { window->showOnTop(); };
        trayIcon->makeMenu = [this]
        { return menus::tray (*controller, window->view(), [this] { window->showOnTop(); }, [this] { quit(); }); };

        controller->addChangeListener (this);
        controller->launch();
        if (controller->cableInUseByApo())
            window->view().showDirectPage (true);

        if (! controller->appSettings().startMinimised || ! trayIcon->isAvailable())
            window->showOnTop();
        if (! controller->safeStartOffer() && (folder == juce::File() || folder == executable.getParentDirectory()))
            juce::Thread::launch ([executable] { updates::cleanPrevious (executable); });
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        // Windows may start the program although it already runs; that must not change anything.
        if (window != nullptr && ! isAutostart (commandLine))
            window->showOnTop();
    }

    void closeToTray()
    {
        if (! trayIcon->isAvailable())
        {
            controller->report (tr (Text::noTrayIcon));
            return;
        }

        window->hide();

        if (! controller->appSettings().trayHintShown)
        {
            trayIcon->showMessage (tr (Text::trayHintTitle), tr (controller->needsCables() ? Text::trayCableHint : Text::trayHint));
            controller->setTrayHintShown();
        }
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        // Without a window the tray is the only place where a message can appear.
        const auto& notice = controller->notice();

        if (notice.has_value() && notice->serial != lastNotice)
        {
            lastNotice = notice->serial;

            if (! window->isShown())
                trayIcon->showMessage ("VST Connector", notice->text);
        }
        const bool blocked = controller->hasDefaultCable();
        if (blocked && ! defaultCableWarning && ! window->isShown())
            trayIcon->showMessage ("VST Connector", tr (Text::cableDefaultsWarning));
        defaultCableWarning = blocked;
    }

    void systemRequestedQuit() override { quit(); }

    void shutdown() override
    {
        if (controller != nullptr)
            controller->removeChangeListener (this);

        if (window != nullptr && window->isVisible())
            window->hide();

        trayIcon.reset();
        window.reset();
        auto restore = controller ? std::move (controller->restoreOnExit) : nullptr;
        controller.reset();
        if (restore && testFolder() == juce::File() && ! isEngine())
        {
            if (! restore->restore (AppPaths::forCurrentUser()))
                MessageBoxW (nullptr, L"Не удалось восстановить копию. Проверь папку restore-backups.\n"
                                      L"Restore failed. Check the restore-backups folder.", L"VST Connector", MB_OK | MB_ICONERROR);
            if (! juce::File::getSpecialLocation (juce::File::currentExecutableFile).startAsProcess (
                    "--wait-for-update=" + juce::String (GetCurrentProcessId())))
                MessageBoxW (nullptr, L"Запусти VST Connector вручную.\nStart VST Connector manually.", L"VST Connector", MB_OK);
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    theme::LookAndFeel lookAndFeel;
    std::unique_ptr<AppController> controller;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<TrayIcon> trayIcon;
    int lastNotice = 0;
    bool defaultCableWarning = false;
};

JUCE_CREATE_APPLICATION_DEFINE (Application)

JUCE_MAIN_FUNCTION
{
    // Scanning must not depend on the application object or its single-instance check.
    const auto arguments = juce::JUCEApplicationBase::getCommandLineParameterArray();
    if (arguments[0] == cableService::processor)
        return cableService::runProfile (arguments);
    if (arguments[0] == cableService::command && arguments.size() == 2)
        return cableService::dispatch (arguments[1]);
    if (arguments[0] == cableService::agent && arguments.size() == 2 && cableService::installed())
        return cableService::monitor (static_cast<DWORD> (arguments[1].getLargeIntValue()));
    if (arguments[0] == scanprocess::commandLineSwitch)
        return scanprocess::runChild (arguments);

    // A mistyped test run must never fall back to the real settings of the user.
    if (arguments.joinIntoString (" ").contains (testFolderSwitch) && testFolder() == juce::File())
        return 1;

    if (arguments[0] == streamAudio::command)
        return streamAudio::host (arguments);
    if (arguments[0] == ApplicationAudio::command)
        return ApplicationAudio::run (arguments, testFolder() == juce::File() ? AppPaths::forCurrentUser()
                                      : AppPaths { testFolder().getChildFile ("data") });
    if (arguments[0] == CaptureSetup::commandLineSwitch)
        return CaptureSetup::runSetup (arguments);

    updates::waitForPreviousInstance (arguments);
    if (arguments[0].startsWith ("--wait-for-update=") && ! isEngine() && testFolder() == juce::File()
        && cableService::installed() && cableService::build() != cableService::applicationBuild()
        && ! cableService::maintain (false))
        MessageBoxW (nullptr, L"VST Connector: не удалось обновить службу кабелей. Открой «Инструменты → Служба».\n"
                              L"Cable service update failed. Open Tools → Service to repair it.",
                     L"VST Connector", MB_OK | MB_ICONWARNING);
    // An unattended start must not retry the plugin that crashed the engine.
    if (isEngine())
    {
        const auto folder = testFolder();
        const auto paths = folder == juce::File() ? AppPaths::forCurrentUser() : AppPaths { folder.getChildFile ("data") };
        if (folder == juce::File() && cableService::installed())
        {
            cableService::pauseCables (false);
            cableService::ensureAgent();
        }
        if (SessionGuard (paths.engineSession()).previousInterruption())
            return 0;
    }
    juce::JUCEApplicationBase::createInstance = &juce_CreateApplication;
    return juce::JUCEApplicationBase::main();
}
