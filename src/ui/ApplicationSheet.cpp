#include "ui/ApplicationSheet.h"
#include "app/AppController.h"
#include "app/Strings.h"
#include "audio/ApplicationSink.h"
#include <windows.h>

namespace
{
using juce::String;
using juce::File;
constexpr auto quiet = juce::dontSendNotification;
String text (const char* ru, const char* en)
{
    return String::fromUTF8 (currentLanguage() == Language::russian ? ru : en);
}

String probeResult (streamAudio::Probe result)
{
    using P = streamAudio::Probe;
    switch (result)
    {
        case P::ready:       return text ("канал открыт", "channel open");
        case P::initialized: return text ("эффект загружен, нет канала", "effect loaded, no channel");
        case P::unmatched:   return text ("канал не найден", "no channel found");
        case P::noEvents:    return text ("нет данных Windows", "Windows events missing");
        case P::access:      return text ("нет доступа к событиям", "event access denied");
        case P::format:      return text ("нужно стерео 48 кГц", "48 kHz stereo required");
        case P::unavailable: return text ("поток недоступен", "stream unavailable");
    }
    return {};
}

}

bool ApplicationSheet::isWarning (ApplicationAudio::Reading r, const ApplicationAudio::Rule& rule)
{
    using State = ApplicationAudio::State;
    switch (r.state)
    {
        case State::off:
        case State::starting:
        case State::waiting:
        case State::switching:
        case State::ready:
        case State::sfxWaiting: return false;
        case State::playing: return rule.bypassed || rule.profile.isEmpty() || r.voiceOutput == ApplicationAudio::VoiceOutput::fallback;
        default: return true;
    }
}

String ApplicationSheet::describe (ApplicationAudio::Reading r, const ApplicationAudio::Rule& rule)
{
    using State = ApplicationAudio::State;
    const auto& path = rule.path;
    switch (r.state)
    {
        case State::off: return text ("Обработка выключена", "Processing is off");
        case State::paused: return text ("Безопасный запуск: загрузка плагинов приостановлена.", "Safe start: plug-in loading is paused.");
        case State::starting: return text ("Запуск…", "Starting…");
        case State::switching: return text ("Переключаем звук приложения…", "Switching application audio…");
        case State::routingConflict: return text ("В микшере выбери для приложения «По умолчанию» и нажми «Применить».", "Set the app to Default in the Windows mixer and click Apply.");
        case State::bypassed: return text ("В самом приложении выбери выход: ", "In the app, select this output: ") + ApplicationSink::nameFor (path);
        case State::sinkError: return text ("SAR не создал выход. Проверь устройство после обработки. Повторяем…", "SAR could not create the app output. Check the processed output. Retrying…");
        case State::sarMissing: return text ("Нет драйвера SAR. Нажми «Установить SAR».", "SAR driver missing. Click Install SAR.");
        case State::sarInactive: return text ("SAR установлен, но драйвер недоступен. Заверши установку и перезагрузи Windows.", "SAR is installed but unavailable. Finish setup and restart Windows.");
        case State::sarVersion: return text ("Версия драйвера SAR не поддерживается. Нужна 0.14.0.433.", "Unsupported SAR driver. Version 0.14.0.433 is required.");
        case State::linkError: return text ("Восстанавливаем связь с LiveChanger…", "Reconnecting to LiveChanger…");
        case State::waiting: return text ("Ожидание приложения или аудиосеанса", "Waiting for the app or audio session");
        case State::ready: return appOutputs::communicationsOnly (path)
            ? text ("Голос без эффектов? Discord → Голос и видео → Вывод: ", "Voice unaffected? Discord → Voice & Video → Output: ") + ApplicationSink::nameFor (path)
            : text ("Подключено • пока нет звука", "Connected • no audio yet");
        case State::ambiguous: return text ("У приложения несколько активных процессов или выходов.", "Multiple active processes or outputs.");
        case State::sameOutput: return text ("Выбери другой выход для оригинала: сейчас он совпадает с выходом VST.", "Choose another output for the original. It matches the VST output.");
        case State::audible: return text ("Заглуши запасной выход в Windows. Громкость приложения оставь включённой.", "Mute the spare output in Windows. Leave the app unmuted.");
        case State::playing:
        {
            const auto mode = r.voiceOutput == ApplicationAudio::VoiceOutput::communications ? text ("Связь · ", "Communications · ")
                            : r.voiceOutput == ApplicationAudio::VoiceOutput::fallback ? text ("Обычный вывод · ", "Standard output · ") : String();
            if (rule.enabled && rule.profile.isEmpty())
                return mode + text ("Звук без эффектов. Выбери профиль VST.", "Audio is passing through. Choose a VST profile.");
            if (rule.bypassed)
                return mode + text ("Звук без эффектов. Отключи «Обойти все».", "Effects are bypassed. Turn off Bypass all.");
            if (r.voiceOutput == ApplicationAudio::VoiceOutput::fallback)
                return mode + text ("Голос может попасть в трансляцию", "Screen sharing may include voices");
            return mode + text ("Обработка включена   ·   Прерываний: ", "Processing   ·   Dropouts: ") + String (r.dropouts);
        }
        case State::deviceError: return text ("Нет доступа к захвату или выходу. Повторяем подключение…", "Capture or output unavailable. Retrying…");
        case State::profileError: return text ("Проверь профиль и включённые плагины, затем нажми «Применить».", "Check the profile and enabled plug-ins, then click Apply.");
        case State::failed: return text ("Обработчик остановился. Для повтора нажми «Применить».", "Worker stopped. Click Apply to retry.");
        case State::sfxMissing: return text ("Нажми кнопку с ползунками и подключи SFX или выбери SAR.", "Click the sliders to connect SFX or choose SAR.");
        case State::sfxUnsupported: return text ("SFX недоступен. Кнопка с ползунками → «Выбрать SAR».", "SFX unavailable. Click the sliders → Use SAR.");
        case State::sfxAccess: return text ("Нет доступа к событиям Windows. Запусти VST Connector от администратора.", "Windows events unavailable. Run VST Connector as administrator.");
        case State::sfxWaiting: return text ("Нет потока EXE. Включи звук в приложении и запусти проверку выхода.", "No app stream detected. Play audio in the app and run the output check.");
        case State::sfxUnmatched: return text ("Виден поток EXE, но нет связи с эффектом. Запусти проверку выхода.", "App stream detected, but no effect link. Run the output check.");
        case State::sfxOtherOutput: return text ("Поток найден на другом выходе. Проверь устройство вывода в приложении.", "Stream found on another output. Check the app’s output device.");
        case State::sfxNoPackets: return text ("Канал EXE открыт, но звук не поступает. Проверь воспроизведение.", "App channel open, but no audio received. Check playback.");
        case State::sfxHost: return text ("Процесс VST остановился. Для повтора нажми «Применить».", "The VST host stopped. Click Apply to retry.");
        case State::sfxEmpty: return text ("Для SFX выбери профиль с активными эффектами.", "Choose a profile with active effects for SFX.");
    }
    return {};
}

ApplicationSheet::ApplicationSheet (AppController& controller, ApplicationAudio& routes, const String& path)
    : Sheet (812, 439), app (controller), audio (routes)
{
    for (auto* child : std::initializer_list<juce::Component*> {
        &modeLabel, &mode, &setup, &disconnect, &install, &useSar, &probe, &copy, &step2, &step3, &mixer, &sourceLabel, &source, &reload, &browse, &sourceInfo,
        &outputLabel, &profileLabel, &output, &profile, &status, &before, &inputPeak,
        &after, &outputPeak, &remove, &save, &done })
        addAndMakeVisible (child);
    mixer.onClick = [] { juce::URL ("ms-settings:apps-volume").launchInDefaultBrowser(); };
    reload.onClick = [this] { scan(); };
    browse.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (tr (Text::applicationAudio), File(), "*.exe");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [self = SafePointer<ApplicationSheet> (this)] (const juce::FileChooser& result)
            {
                if (self && result.getResult().existsAsFile()) self->select (result.getResult().getFullPathName());
            });
    };
    source.onChange = [this] { select (paths[source.getSelectedItemIndex()]); };
    output.onChange = [this] { draft.output = ids[output.getSelectedItemIndex()]; refresh(); };
    profile.onChoose = [this] (const String& id) { draft.profile = id; refresh(); };
    mode.onChange = [this]
    {
        draft.automatic = mode.getSelectedId() == 1;
        draft.sfx = mode.getSelectedId() == 2;
        refresh();
    };
    setup.onClick = [this] { changeSfx (setupAction); };
    copy.onClick = [this]
    {
        if (! outputProbe || ! outputProbe->result) return;
        const auto live = audio.read (draft);
        String details;
        details << "VST Connector " << VSTC_VERSION << " / " << juce::SystemStats::getOperatingSystemName()
                << "\r\nOutput: " << output.getText() << "\r\n" << step3.getText()
                << "\r\n" << outputProbe->result->diagnostics;
        details << "\r\nEXE: " << File (draft.path).getFileName() << " enabled=" << int (draft.enabled)
                << " bypass=" << int (draft.bypassed) << " state=" << int (live.state)
                << " pre=" << String (live.input, 6) << " post=" << String (live.output, 6);
        copyReport (details);
        copy.setButtonText (text ("Скопировано", "Copied"));
    };
    if (! app.simulatesCables())
        probeSfx = [] (const String& id, auto finish)
        {
            juce::Thread::launch ([id, finish]
            {
                const auto check = streamAudio::checkOutput (id);
                juce::MessageManager::callAsync ([finish, check] { finish (check); });
            });
        };
    probe.onClick = [this]
    {
        if (! probeSfx || ! probe.isEnabled() || ! probe.isVisible() || changing) return;
        outputProbe = OutputProbe { draft, std::nullopt };
        refresh();
        if (! outputProbe) return;
        const auto id = selectedOutput;
        probeSfx (id, [self = SafePointer<ApplicationSheet> (this), generation = ++probeGeneration] (auto check)
        {
            if (! self || ! self->outputProbe || generation != self->probeGeneration) return;
            self->outputProbe->result = std::move (check);
            self->refresh();
        });
    };
    checkDriver = [this] { return app.simulatesCables() ? std::optional<ApplicationAudio::State>() : ApplicationAudio::sarProblem(); };
    checkSfx = [this] (const String& id)
    {
        return app.simulatesCables() ? CaptureSetup::StreamState::available
            : CaptureSetup (CaptureSetup::Places::ofWindows()).streamState (id);
    };
    useSar.onClick = [this] { mode.setSelectedId (1, juce::sendNotificationSync); };
    install.onClick = [this] { installSar(); };
    disconnect.onClick = [this] { changeSfx (CaptureSetup::Action::streamOff); };
    save.onClick = [this] { commit (false); };
    remove.onClick = [this]
    {
        if (confirming) commit (true);
        else { refresh(); confirming = true; timerCallback(); }
    };
    done.onClick = [this] { close(); };
    select (path);
    scan();
    startTimerHz (24);
}

void ApplicationSheet::showProbeResult (const streamAudio::OutputCheck& check)
{
    step3.setText (text ("Обычный режим: ", "Playback: ") + probeResult (check.playback)
                 + text ("   ·   Связь: ", "   ·   Communications: ") + probeResult (check.communications), quiet);
    using P = streamAudio::Probe;
    const auto target = appOutputs::communicationsOnly (draft.path) ? check.communications : check.playback;
    step2.setText (check.playback == P::access || check.communications == P::access
        ? text ("Запусти VST Connector от администратора и повтори проверку.", "Run VST Connector as administrator and try again.")
        : target == P::format
        ? text ("Выбери стерео, 48 000 Гц в свойствах выхода Windows.", "Set the Windows output to stereo, 48,000 Hz.")
        : target == P::ready
        ? text ("Проверен только выход. Перезапусти приложение и проверь «До VST» при воспроизведении.",
                "Only the output was tested. Restart the app and check Pre-VST during playback.")
        : target == P::noEvents || target == P::unavailable
        ? text ("Проверка не дала ответа. Скопируй отчёт с данными Windows.", "Inconclusive test. Copy the report for the Windows diagnostics.")
        : text ("Переподключи SFX для автоматического подбора. Если не поможет, выбери режим SAR.",
                "Disconnect and reconnect SFX for automatic setup. If that fails, choose SAR mode."), quiet);
    copy.setVisible (check.playback != P::ready || check.communications != P::ready);
}

void ApplicationSheet::scan()
{
    if (! app.simulatesCables()) sessions = appOutputs::list (false, true).value_or (appOutputs::Sessions {});
    refresh();
}

void ApplicationSheet::select (const String& path)
{
    draft = ApplicationAudio::Rule::forNewApplication (path);
    for (const auto& r : audio.rules())
        if (r.includes (path)) draft = r;
    inputPeak.reset();
    outputPeak.reset();
    failed = false;
    refresh();
}

void ApplicationSheet::commit (bool erase)
{
    if (! erase && draft.automatic && draft.enabled && checkDriver()) return refresh();
    if (canEdit && ! canEdit (draft.path)) return;
    if (beforeSave && ! beforeSave (draft)) return;
    failed = ! audio.save (draft, erase);
    if (! failed && onSaved) onSaved (erase ? String() : draft.path);
    if (! failed && erase) draft = ApplicationAudio::Rule::forNewApplication ({});
    inputPeak.reset();
    outputPeak.reset();
    refresh();
}

void ApplicationSheet::installSar()
{
    if (! draft.automatic || downloading || ! onInstallDriver) return;
    if (installerOpen || checkDriver() != ApplicationAudio::State::sarMissing)
    {
        installerOpen = false;
        return refresh();
    }
    downloading = true;
    downloadFailed = false;
    refresh();
    onInstallDriver ([self = SafePointer<ApplicationSheet> (this)] (bool started)
    {
        if (! self) return;
        self->downloading = false;
        self->installerOpen = started;
        self->downloadFailed = ! started;
        self->refresh();
    });
}

static void runSfx (const String& output, CaptureSetup::Action action, std::function<void (CaptureSetup::Outcome)> finished)
{
    const auto task = CaptureSetup (CaptureSetup::Places::ofWindows()).changeTask (juce::StringArray (output), action);
    juce::Thread::launch ([task, finished]
    {
        const auto result = task();
        juce::MessageManager::callAsync ([finished, result] { finished (result); });
    });
}

void ApplicationSheet::changeSfx (CaptureSetup::Action action)
{
    if (changing || ! setup.isEnabled() || ! draft.sfx || app.simulatesCables()) return;
    // Never carry confirmation over to a newly selected Windows default.
    if (selectedOutput.isEmpty() || draft.currentOutput() != selectedOutput) return refresh();
    using A = CaptureSetup::Action;
    if (action != A::streamOff && confirmingSfx != action)
    {
        if (confirmingSfx) return refresh();
        confirming = false;
        confirmingSfx = action;
        step2.setText (text ("Программа отключит Protected Audio DG во всей системе. Возможны проблемы с DRM-звуком.",
                             "This turns off system-wide Protected Audio DG. DRM playback may be affected."), quiet);
        step3.setText (action == A::streamCreateWithEffects || action == A::streamOnWithEffects
            ? text ("Включатся эффекты Windows и драйвера. Звук всех приложений на этом выходе временно прервётся.",
                    "Windows and driver effects will be enabled. Audio from all apps on this output will pause briefly.")
            : text ("Во время подключения звук всех приложений на этом выходе может несколько раз прерваться.",
                    "Audio from all apps on this output may pause several times during setup."), quiet);
        setupMessage = text ("Подключить SFX к выбранному выходу?", "Connect SFX to this output?");
        setup.setButtonText (tr (Text::cableConfirm));
        timerCallback();
        return;
    }
    changing = true;
    setEnabled (false);
    setupMessage = action == A::streamCreate || action == A::streamCreateWithEffects
        ? text ("Подбираем подключение и проверяем выход…", "Finding a compatible connection and checking the output…")
        : text ("Обновляем выход…", "Updating output…");
    runSfx (selectedOutput, action, [self = SafePointer<ApplicationSheet> (this), action] (auto result)
    {
        if (! self) return;
        self->changing = false;
        self->setEnabled (true);
        self->refresh();
        if (result.kind != CaptureSetup::Outcome::Kind::done && result.kind != CaptureSetup::Outcome::Kind::cancelled)
        {
            const bool first = action == A::streamCreate || action == A::streamCreateWithEffects;
            self->setupMessage = first && result.code == ERROR_BAD_FORMAT
                ? text ("В свойствах выхода Windows выбери стерео, 48 000 Гц и повтори подключение.",
                        "Set the Windows output to stereo, 48,000 Hz and reconnect.")
                : first && result.code != ERROR_RETRY
                ? text ("Не удалось подключить SFX. Попробуй другой выход или выбери SAR. Код: ",
                        "Could not connect SFX. Try another output or choose SAR. Error: ") + String (result.code)
                : text ("Проверь состояние выхода. Не удалось изменить SFX. Код Windows: ",
                        "Check the output status. Could not change SFX. Windows error: ") + String (result.code);
            if (first && self->setupAction == action)
            {
                self->useSar.setVisible (true);
                self->resized();
            }
            self->timerCallback();
        }
    });
}

void ApplicationSheet::refresh()
{
    if (changing) return;
    const auto previousOutput = selectedOutput;
    copy.setVisible (false);
    copy.setButtonText (text ("Скопировать отчёт", "Copy report"));
    confirmingSfx.reset();
    setupMessage.clear();
    confirming = false;
    selectedOutput = draft.resolveOutput (app.endpoints().endpoints());
    const auto* current = app.endpoints().find (selectedOutput, EndpointDirection::render);
    setHeading (tr (Text::applicationAudio) + text ("  ·  Без кабеля", "  ·  Cable-free"));
    modeLabel.setText (text ("Режим", "Mode"), quiet);
    mode.setTitle (modeLabel.getText());
    mode.clear (quiet);
    mode.addItem (text ("Автоматически (SAR)", "Automatic (SAR)"), 1);
    mode.addItem (text ("SFX без кабеля", "Cable-free SFX"), 2);
    mode.addItem (text ("Вручную · запасной выход", "Manual · spare output"), 3);
    mode.setSelectedId (draft.sfx ? 2 : draft.automatic ? 1 : 3, quiet);
    mode.setEnabled (draft.path.isNotEmpty());
    setup.setVisible (draft.sfx);
    probe.setVisible (false);
    probe.setEnabled (probeSfx != nullptr);
    probe.setButtonText (text ("Проверить выход", "Check output"));
    disconnect.setVisible (false);
    useSar.setVisible (false);
    driverProblem = draft.automatic ? checkDriver() : std::nullopt;
    nextDriverCheck = juce::Time::getMillisecondCounterHiRes() + 1500;
    if (draft.automatic && ! driverProblem) installerOpen = downloadFailed = false;
    install.setVisible (driverProblem == ApplicationAudio::State::sarMissing);
    install.setEnabled (! downloading && onInstallDriver != nullptr);
    install.setButtonText (installerOpen ? text ("Проверить SAR", "Check SAR")
                                         : tr (downloading ? Text::verifyingDriver : Text::installDriver));
    install.setTooltip (installerOpen ? install.getButtonText() : tr (Text::driverHint));
    mixer.setVisible (true);
    const bool linked = draft.path.isNotEmpty() && File (draft.path).getFileName().equalsIgnoreCase ("LiveChanger.exe");
    const bool voice = draft.usesVoiceOutput();
    step2.setText (draft.automatic ? text ("Выбери приложение, профиль и выход. Нажми «Применить».", "Choose an app, a profile and an output, then click Apply.")
                                   : text ("Вручную: направь приложение на запасной выход и заглуши его в Windows.", "Manual: route the app to a spare device and mute that device in Windows."), quiet);
    step3.setText (draft.automatic ? (linked ? text ("LiveChanger временно передаст звук через служебный выход.", "LiveChanger will temporarily use a dedicated output.")
                                            : text ("Для выхода приложения в Windows оставь «По умолчанию».", "Keep the app’s output set to Default in Windows."))
                                   : text ("Громкость приложения оставь включённой. Ниже выбери другой выход.", "Keep the app unmuted. Select a different output below."), quiet);
    mixer.setButtonText (text ("Микшер Windows", "Windows mixer"));
    if (voice)
    {
        step2.setText (text ("Discord: оставь вывод «По умолчанию» и войди в голосовой канал. SAR переключает только звук связи.",
                             "Discord: keep the output on Default and join a voice channel. SAR routes only communications audio."), quiet);
        step3.setText (text ("Если голос идёт мимо VST: Discord → Голос и видео → Устройство вывода → ",
                             "If voice bypasses VST: Discord → Voice & Video → Output Device → ")
                       + ApplicationSink::nameFor (draft.path), quiet);
    }
    if (driverProblem)
    {
        step2.setText (text ("Для этого режима нужен драйвер SAR. Виртуальный кабель вручную создавать не нужно.",
                             "This mode requires the SAR driver. You do not need to create a virtual cable yourself."), quiet);
        step3.setText (install.isVisible() ? text ("Откроется мастер установки. Потребуются права администратора. После установки нажми «Применить».",
                                                  "Setup requires administrator approval. Click Apply once the driver is installed.")
                                           : text ("Можно выбрать другой режим или другой выход.", "You can choose a different mode or output."), quiet);
    }
    if (draft.sfx)
    {
        using S = CaptureSetup::StreamState;
        const auto state = current ? checkSfx (selectedOutput) : S::unsupported;
        const auto connection = CaptureSetup::streamConnection (state);
        const bool detach = state == S::installed || state == S::outdated;
        const bool first = state == S::empty || state == S::emptyEffectsOff;
        probe.setVisible (state == S::installed);
        setupAction = connection.value_or (CaptureSetup::Action::streamOff);
        setup.setVisible (state != S::unsupported);
        useSar.setVisible (current && state == S::unsupported);
        useSar.setButtonText (text ("Выбрать SAR", "Use SAR"));
        setup.setEnabled (draft.path.isNotEmpty() && ! app.simulatesCables() && (detach || connection));
        disconnect.setButtonText (text ("Отключить SFX", "Disconnect SFX"));
        const auto warning = text ("Отключит SFX у всех приложений на этом выходе. Звук ненадолго прервётся.",
                                   "Disconnects SFX for all apps on this output. Audio will pause briefly.");
        setup.setTooltip (detach ? warning : String());
        disconnect.setTooltip (warning);
        disconnect.setVisible (state == S::installedEffectsOff);
        mixer.setVisible (false);
        setup.setButtonText (detach ? disconnect.getButtonText() : state == S::installedEffectsOff
            ? text ("Включить эффекты", "Enable effects") : text ("Подключить SFX", "Connect SFX"));
        step2.setText (text ("Направь весь звук EXE прямо на выбранный выход Windows (48 кГц, стерео).",
                             "Send the app directly to this Windows output (48 kHz stereo). SFX covers all sounds from the EXE."), quiet);
        if (draft.followsWindows())
            step2.setText (text ("В самом приложении выбери выход по умолчанию. Подключи SFX отдельно на каждом выходе.",
                                 "Use the default output in the app itself. Connect SFX separately on each output."), quiet);
        step3.setText (! current ? text ("Выход недоступен. Выбери подключённое устройство.", "Output unavailable. Choose a connected device.")
            : state == S::unsupported ? text ("В режиме SAR звук приложения идёт через отдельный выход и возвращается на выбранное устройство.",
                                               "SAR routes the app through a dedicated output and sends the processed audio to your chosen device.")
            : state == S::installedEffectsOff ? text ("Windows отключила эффекты на этом выходе. Включи их для обработки.",
                                                       "Windows effects are off on this output. Enable them to process audio.")
            : state == S::outdated ? text ("Отключи старую версию SFX и подключи заново.", "Disconnect the old SFX version, then reconnect.")
            : detach ? text ("Включи звук в приложении и проверь «До VST». Отключение SFX затронет все приложения на этом выходе.",
                             "Play audio and check Pre-VST. Disconnecting SFX affects all apps on this output.")
            : first ? text ("Нажми «Подключить SFX». Программа сама подберёт способ подключения. Нужны права администратора.",
                            "Click Connect SFX. Setup finds a compatible connection automatically. Administrator rights are required.")
                     : text ("Подключи SFX один раз для выхода. Для обработки нужны права администратора.", "Connect SFX once per output. Processing requires administrator rights."), quiet);
        if (state == S::unsupported)
            step2.setText (text ("SFX работает только на совместимых выходах Windows (48 кГц, стерео).",
                                 "SFX requires a compatible Windows output (48 kHz stereo)."), quiet);
    }
    // A general controller refresh can arrive while a probe is running or its report is open.
    if (outputProbe && (! probe.isVisible() || selectedOutput != previousOutput || draft != outputProbe->rule))
        outputProbe.reset();
    if (outputProbe)
    {
        if (outputProbe->result) showProbeResult (*outputProbe->result);
        else
        {
            probe.setEnabled (false);
            setup.setEnabled (false);
            step3.setText (text ("Проверяем выход без воспроизведения…", "Checking the output without playback…"), quiet);
        }
    }
    sourceLabel.setText (text ("Приложение", "Application"), quiet);
    source.setTitle (sourceLabel.getText());
    source.setTextWhenNothingSelected (tr (Text::addApplication));
    browse.setButtonText (text ("Выбрать EXE…", "Browse for EXE…"));
    reload.setTooltip (text ("Обновить список и выходы приложений", "Refresh apps and their outputs"));
    reload.setTitle (reload.getTooltip());
    outputLabel.setText (draft.sfx ? text ("Выход приложения", "App output") : text ("Выход после обработки", "Processed output"), quiet);
    output.setTitle (outputLabel.getText());
    output.setTextWhenNothingSelected (draft.output.isEmpty() ? text ("Выбери выход", "Choose output") : text ("Выход недоступен", "Output unavailable"));
    profileLabel.setText (text ("Профиль VST", "VST profile"), quiet);
    before.setText (text ("До VST", "Pre-VST"), quiet);
    after.setText (text ("После VST", "Post-VST"), quiet);
    save.setButtonText (tr (Text::cableApply));
    done.setButtonText (tr (Text::close));

    paths.clear();
    source.clear (quiet);
    auto add = [&] (const String& path, const String& suffix)
    {
        if (path.isEmpty() || paths.contains (path, true)) return;
        paths.add (path);
        source.addItem (File (path).getFileName() + suffix, paths.size());
    };
    for (const auto& r : audio.rules())
        add (r.path, (r.others.isEmpty() ? String() : " +" + String (r.others.size()))
                     + (r.enabled ? text ("   ·   Вкл.", "   ·   On") : text ("   ·   Выкл.", "   ·   Off")));
    String original;
    for (const auto& s : sessions)
    {
        if (std::ranges::none_of (audio.rules(), [&] (const auto& r) { return r.includes (s.path); }))
            add (s.path, s.activeDevices.isEmpty() ? String() : text ("   ·   Есть звук", "   ·   Active"));
        if (draft.path.equalsIgnoreCase (s.path))
            for (const auto& id : s.activeDevices)
                if (const auto* device = app.endpoints().find (id, EndpointDirection::render))
                    original += (original.isEmpty() ? String() : ", ") + device->name;
    }
    add (draft.path, {});
    source.setSelectedItemIndex (paths.indexOf (draft.path, true), quiet);
    source.setTooltip (draft.paths().joinIntoString ("\n"));
    if (! draft.others.isEmpty())
    {
        juce::StringArray names;
        for (const auto& path : draft.paths()) names.add (File (path).getFileName());
        sourceInfo.setText (names.joinIntoString (", "), quiet);
    }
    else sourceInfo.setText (draft.automatic || original.isEmpty() ? draft.path : text ("Оригинал: ", "Original: ") + original, quiet);
    sourceInfo.setTooltip (source.getTooltip());
    output.clear (quiet);
    ids.clear();
    ids.add (ApplicationAudio::Rule::windowsDefault);
    const auto& devices = app.endpoints().endpoints();
    const auto normal = std::ranges::find_if (devices, [] (const auto& d)
        { return d.direction == EndpointDirection::render && d.isDefault && d.sarId.isEmpty(); });
    output.addItem (tr (Text::cableFollow) + " · " + (normal != devices.end() ? normal->name : tr (Text::directUnavailable)), ids.size());
    for (const auto& d : app.endpoints().endpoints())
        if (d.direction == EndpointDirection::render && d.sarId.isEmpty())
        {
            ids.add (d.id);
            output.addItem (d.name, ids.size());
        }
    output.setSelectedItemIndex (ids.indexOf (draft.output), quiet);
    profile.refresh (app, draft.profile, true);
    if (draft.profile.isNotEmpty() && ! profile.getSelectedId())
        profile.setTextWhenNothingSelected (tr (Text::appProfileMissing));
    const bool selected = draft.path.isNotEmpty();
    output.setEnabled (selected);
    profile.setEnabled (selected);
    save.setEnabled (audio.readable() && selected && draft.output.isNotEmpty()
                     && (! draft.enabled || (! driverProblem && ! useSar.isVisible() && output.getSelectedId()
                                             && profile.getSelectedId() && ! draft.needsProfile())));
    remove.setEnabled (std::ranges::find (audio.rules(), draft.path, &ApplicationAudio::Rule::path) != audio.rules().end());
    if (canEdit && ! canEdit (draft.path))
    {
        save.setEnabled (false);
        remove.setEnabled (false);
    }
    resized();
    timerCallback();
}

void ApplicationSheet::timerCallback()
{
    if (draft.automatic && ! confirming && ! downloading && juce::Time::getMillisecondCounterHiRes() >= nextDriverCheck)
    {
        nextDriverCheck = juce::Time::getMillisecondCounterHiRes() + 1500;
        if (checkDriver() != driverProblem) return refresh();
    }
    const auto r = audio.read (draft);
    const auto saved = std::ranges::find (audio.rules(), draft.path, &ApplicationAudio::Rule::path);
    String message;
    auto colour = theme::secondaryText;
    if (setupMessage.isNotEmpty()) { message = setupMessage; colour = theme::warning; }
    else if (! audio.readable() || failed)
    {
        message = text ("Проверь applications.json, путь к EXE и лимит в 16 приложений.", "Check applications.json, the EXE path and the 16-app limit.");
        colour = theme::warning;
    }
    else if (canEdit && ! canEdit (draft.path)) message = tr (Text::appDraft);
    else if (confirming) message = draft.others.isEmpty() ? text ("Удалить настройку этого приложения?", "Remove this application's rule?")
                                                        : text ("Удалить всю группу приложений?", "Remove this whole group of apps?");
    else if (draft.path.isEmpty()) message = text ("Выбери приложение из списка или укажи его EXE.", "Select an app from the list or browse for its EXE.");
    else if (driverProblem)
    {
        colour = theme::warning;
        message = downloading ? text ("Скачиваем и проверяем установщик SAR…", "Downloading and verifying the SAR installer…")
            : install.isVisible() && downloadFailed ? tr (Text::driverError)
            : install.isVisible() && installerOpen ? text ("Заверши установку SAR. Драйвер проверится автоматически.", "Finish SAR setup. The driver will be detected automatically.")
            : describe ({ *driverProblem });
    }
    else if (useSar.isVisible())
    {
        message = text ("На этом выходе SFX недоступен. Нажми «Выбрать SAR» или смени выход.",
                        "SFX is unavailable on this output. Click Use SAR or choose another output.");
        colour = theme::warning;
    }
    else if (draft.enabled && draft.needsProfile()) message = describe ({ ApplicationAudio::State::sfxEmpty });
    else if (saved == audio.rules().end() || *saved != draft)
        message = draft.profile.isEmpty() ? text ("Без профиля звук пойдёт без эффектов. Нажми «Применить» для сохранения.", "No profile: audio will play without effects. Click Apply to save.")
                                          : text ("Нажми «Применить», чтобы сохранить настройки.", "Click Apply to save changes.");
    else
    {
        message = describe (r, draft);
        if (outputProbe)
        {
            if (r.state == ApplicationAudio::State::sfxUnmatched)
                message = text ("Поток приложения виден, но связи с эффектом пока нет.", "The app stream is visible but has no effect link yet.");
            if (r.state == ApplicationAudio::State::sfxWaiting)
                message = text ("Нет потока приложения. Включи воспроизведение.", "No app stream detected. Start playback in the app.");
        }
        if (r.state == ApplicationAudio::State::ready && appOutputs::communicationsOnly (draft.path))
            message = text ("Выход связи подключён. Голос из Discord пока не поступает.",
                            "Communications output connected. No voice audio from Discord yet.");
        if (draft.automatic && (r.state == ApplicationAudio::State::sarMissing || r.state == ApplicationAudio::State::sarInactive
                              || r.state == ApplicationAudio::State::sarVersion))
            message = text ("Драйвер SAR готов. Нажми «Применить», чтобы подключиться сейчас.", "SAR is ready. Click Apply to reconnect now.");
        if (draft.sfx && r.state == ApplicationAudio::State::sfxMissing)
            message = probe.isVisible() ? text ("Нажми «Применить», чтобы запустить обработку.", "Click Apply to start processing.")
                                        : text ("Выбери выход и подключи SFX.", "Choose an output and connect SFX.");
        if (isWarning (r, draft)) colour = theme::warning;
        else if (r.state == ApplicationAudio::State::playing) colour = theme::accent;
        else if (r.state == ApplicationAudio::State::ready) colour = theme::text;
    }
    remove.setButtonText (confirming ? text ("Подтвердить", "Confirm") : tr (Text::remove));
    status.setText (message, quiet);
    status.setColour (juce::Label::textColourId, colour);
    inputPeak.setPeak (r.input, 1.0 / 24);
    outputPeak.setPeak (r.output, 1.0 / 24);
}

void ApplicationSheet::resized()
{
    auto area = contentArea();
    auto intro = area.removeFromTop (72);
    auto options = intro.removeFromTop (30);
    const bool pair = probe.isVisible() || disconnect.isVisible() || (setup.isVisible() && useSar.isVisible());
    mixer.setBounds (options.removeFromRight (162));
    probe.setBounds (mixer.getBounds());
    disconnect.setBounds (mixer.getBounds());
    setup.setBounds (draft.sfx && ! pair ? mixer.getBounds() : options.removeFromRight (190).reduced (8, 0));
    useSar.setBounds (setup.isVisible() ? mixer.getBounds() : setup.getBounds());
    install.setBounds (setup.getBounds());
    modeLabel.setBounds (options.removeFromLeft (68));
    mode.setBounds (options.withTrimmedRight (6));
    step2.setBounds (intro.removeFromTop (21));
    step3.setBounds (intro);
    area.removeFromTop (10);
    sourceLabel.setBounds (area.removeFromTop (22));
    auto row = area.removeFromTop (31);
    browse.setBounds (row.removeFromRight (162));
    row.removeFromRight (8);
    reload.setBounds (row.removeFromRight (31));
    source.setBounds (row.withTrimmedRight (6));
    sourceInfo.setBounds (area.removeFromTop (26));
    area.removeFromTop (8);
    auto labels = area.removeFromTop (22);
    auto boxes = area.removeFromTop (31);
    const auto half = (area.getWidth() - 20) / 2;
    profileLabel.setBounds (labels.removeFromLeft (half));
    outputLabel.setBounds (labels.withTrimmedLeft (20));
    profile.setBounds (boxes.removeFromLeft (half));
    output.setBounds (boxes.withTrimmedLeft (20));
    area.removeFromTop (8);
    auto buttons = area.removeFromBottom (31);
    remove.setBounds (buttons.removeFromLeft (146));
    copy.setBounds (buttons.removeFromLeft (184).reduced (8, 0));
    done.setBounds (buttons.removeFromRight (136));
    buttons.removeFromRight (10);
    save.setBounds (buttons.removeFromRight (162));
    auto meters = area.removeFromTop (32);
    auto left = meters.removeFromLeft (half);
    before.setBounds (left.removeFromLeft (74));
    inputPeak.setBounds (left);
    meters.removeFromLeft (20);
    after.setBounds (meters.removeFromLeft (88));
    outputPeak.setBounds (meters);
    status.setBounds (area);
}
