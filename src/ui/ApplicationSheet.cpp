#include "ui/ApplicationSheet.h"
#include "app/AppController.h"
#include "app/Strings.h"
#include "audio/ApplicationSink.h"

namespace
{
using juce::String;
using juce::File;
constexpr auto quiet = juce::dontSendNotification;
String text (const char* ru, const char* en)
{
    return String::fromUTF8 (currentLanguage() == Language::russian ? ru : en);
}

}

String ApplicationSheet::describe (ApplicationAudio::Reading r, const String& path)
{
    using State = ApplicationAudio::State;
    switch (r.state)
    {
        case State::off: return text ("Обработка выключена", "Processing is off");
        case State::paused: return text ("Безопасный запуск: загрузка плагинов приостановлена.", "Safe start: plug-in loading is paused.");
        case State::starting: return text ("Запуск…", "Starting…");
        case State::switching: return text ("Переключаем звук приложения…", "Switching application audio…");
        case State::routingConflict: return text ("В микшере выбери для приложения «По умолчанию» и нажми «Применить».", "Set the app to Default in the Windows mixer and click Apply.");
        case State::bypassed: return text ("В самом приложении выбери выход: ", "In the app, select this output: ") + ApplicationSink::nameFor (path);
        case State::sinkError: return text ("Выход приложения недоступен. Повторяем подключение…", "Application output unavailable. Retrying…");
        case State::linkError: return text ("Восстанавливаем связь с LiveChanger…", "Reconnecting to LiveChanger…");
        case State::waiting: return text ("Ожидание приложения или аудиосеанса", "Waiting for the app or audio session");
        case State::ready: return appOutputs::communicationsOnly (path)
            ? text ("Выход связи готов • ожидаем голосовой канал", "Communications output ready • waiting for voice chat")
            : text ("Подключено • пока нет звука", "Connected • no audio yet");
        case State::ambiguous: return text ("У приложения несколько активных процессов или выходов.", "Multiple active processes or outputs.");
        case State::sameOutput: return text ("Выбери другой выход для оригинала: сейчас он совпадает с выходом VST.", "Choose another output for the original. It matches the VST output.");
        case State::audible: return text ("Заглуши запасной выход в Windows. Громкость приложения оставь включённой.", "Mute the spare output in Windows. Leave the app unmuted.");
        case State::playing: return text ("Обработка включена   ·   Прерываний: ", "Processing   ·   Dropouts: ") + String (r.dropouts);
        case State::deviceError: return text ("Нет доступа к захвату или выходу. Повторяем подключение…", "Capture or output unavailable. Retrying…");
        case State::profileError: return text ("Проверь профиль и включённые плагины, затем нажми «Применить».", "Check the profile and enabled plug-ins, then click Apply.");
        case State::failed: return text ("Обработчик остановился. Для повтора нажми «Применить».", "Worker stopped. Click Apply to retry.");
        case State::sfxMissing: return text ("Подключи SFX к выбранному выходу.", "Connect SFX to the selected output.");
        case State::sfxAccess: return text ("Нет доступа к событиям Windows. Запусти VST Connector от администратора.", "Windows events unavailable. Run VST Connector as administrator.");
        case State::sfxWaiting: return text ("SFX ждёт звук на выбранном выходе (48 кГц, стерео).", "SFX is waiting for audio on this output (48 kHz stereo).");
        case State::sfxHost: return text ("Процесс VST остановился. Для повтора нажми «Применить».", "The VST host stopped. Click Apply to retry.");
        case State::sfxEmpty: return text ("Для SFX выбери профиль с активными эффектами.", "Choose a profile with active effects for SFX.");
    }
    return {};
}

ApplicationSheet::ApplicationSheet (AppController& controller, ApplicationAudio& routes, const String& path)
    : Sheet (812, 439), app (controller), audio (routes)
{
    for (auto* child : std::initializer_list<juce::Component*> {
        &modeLabel, &mode, &setup, &disconnect, &step2, &step3, &mixer, &sourceLabel, &source, &reload, &browse, &sourceInfo,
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
    if (canEdit && ! canEdit (draft.path)) return;
    if (beforeSave && ! beforeSave (draft)) return;
    failed = ! audio.save (draft, erase);
    if (! failed && onSaved) onSaved (erase ? String() : draft.path);
    if (! failed && erase) draft = ApplicationAudio::Rule::forNewApplication ({});
    inputPeak.reset();
    outputPeak.reset();
    refresh();
}

void ApplicationSheet::runSfx (const String& output, CaptureSetup::Action action, std::function<void (CaptureSetup::Outcome)> finished)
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
    if (confirmingSfx != action)
    {
        if (confirmingSfx) return refresh();
        confirming = false;
        confirmingSfx = action;
        setupMessage = action == CaptureSetup::Action::streamOnWithEffects
            ? text ("Включить системные эффекты Windows и SFX? Если защита Windows включена, программа отключит Protected Audio DG — это может повлиять на DRM-звук. Звук всех приложений на выходе прервётся.",
                    "Enable Windows system effects and SFX? If Windows protection is on, the app will turn off Protected Audio DG, which may affect DRM audio. All audio on this output will pause briefly.")
            : text ("Если защита Windows включена, программа отключит Protected Audio DG — это может повлиять на DRM-звук. Звук всех приложений на этом выходе ненадолго прервётся. Продолжить?",
                    "If Windows protection is on, the app will turn off Protected Audio DG, which may affect DRM audio. All audio on this output will stop briefly. Continue?");
        (action == setupAction ? setup : disconnect).setButtonText (tr (Text::cableConfirm));
        timerCallback();
        return;
    }
    changing = true;
    setEnabled (false);
    setupMessage = text ("Обновляем выход…", "Updating output…");
    runSfx (selectedOutput, action, [self = SafePointer<ApplicationSheet> (this)] (auto result)
    {
        if (! self) return;
        self->changing = false;
        self->setEnabled (true);
        self->refresh();
        if (result.kind != CaptureSetup::Outcome::Kind::done && result.kind != CaptureSetup::Outcome::Kind::cancelled)
            self->setupMessage = text ("Не удалось изменить SFX. Код Windows: ", "Could not change SFX. Windows error: ") + String (result.code);
    });
}

void ApplicationSheet::refresh()
{
    if (changing) return;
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
    disconnect.setVisible (false);
    mixer.setVisible (true);
    const bool linked = draft.path.isNotEmpty() && File (draft.path).getFileName().equalsIgnoreCase ("LiveChanger.exe");
    const bool voice = draft.automatic && appOutputs::communicationsOnly (draft.path);
    step2.setText (draft.automatic ? text ("Выбери приложение, профиль и выход. Нажми «Применить».", "Choose an app, a profile and an output, then click Apply.")
                                   : text ("Вручную: направь приложение на запасной выход и заглуши его в Windows.", "Manual: route the app to a spare device and mute that device in Windows."), quiet);
    step3.setText (draft.automatic ? (linked ? text ("LiveChanger временно передаст звук через служебный выход.", "LiveChanger will temporarily use a dedicated output.")
                                            : text ("Для выхода приложения в Windows оставь «По умолчанию».", "Keep the app’s output set to Default in Windows."))
                                   : text ("Громкость приложения оставь включённой. Ниже выбери другой выход.", "Keep the app unmuted. Select a different output below."), quiet);
    mixer.setButtonText (text ("Микшер Windows", "Windows mixer"));
    if (voice)
    {
        step2.setText (text ("Discord: через VST идёт только выход связи.", "Discord: only the communications output goes through VST."), quiet);
        step3.setText (text ("Если голос идёт напрямую, выбери в Discord: ", "If voice bypasses VST, select in Discord: ")
                       + ApplicationSink::nameFor (draft.path), quiet);
    }
    if (draft.sfx)
    {
        using S = CaptureSetup::StreamState;
        const auto state = ! current ? S::unsupported : app.simulatesCables() ? S::available
            : CaptureSetup (CaptureSetup::Places::ofWindows()).streamState (selectedOutput);
        const auto connection = CaptureSetup::streamConnection (state);
        const bool detach = state == S::installed || state == S::outdated;
        setupAction = connection.value_or (CaptureSetup::Action::streamOff);
        setup.setEnabled (draft.path.isNotEmpty() && ! app.simulatesCables() && (detach || connection));
        disconnect.setButtonText (text ("Отключить SFX", "Disconnect SFX"));
        disconnect.setVisible (state == S::installedEffectsOff);
        mixer.setVisible (! disconnect.isVisible());
        setup.setButtonText (detach ? disconnect.getButtonText() : state == S::installedEffectsOff
            ? text ("Включить эффекты", "Enable effects") : text ("Подключить SFX", "Connect SFX"));
        step2.setText (text ("Направь весь звук EXE прямо на выбранный выход Windows (48 кГц, стерео).",
                             "Send the app directly to this Windows output (48 kHz stereo). SFX covers all sounds from the EXE."), quiet);
        if (draft.followsWindows())
            step2.setText (text ("В самом приложении выбери выход по умолчанию. Подключи SFX отдельно на каждом выходе.",
                                 "Use the default output in the app itself. Connect SFX separately on each output."), quiet);
        step3.setText (state == S::unsupported ? text ("Выход не поддерживает SFX.", "This output does not support SFX.")
            : setupAction == CaptureSetup::Action::streamOnWithEffects
                ? text ("Для SFX программа включит системные эффекты Windows, включая эффекты драйвера, и отключит общую защиту Protected Audio DG.",
                        "For SFX, the app will enable Windows system effects, including driver effects, and turn off system-wide Protected Audio DG.")
            : state == S::protectedAudio ? text ("Для SFX программа отключит общую защиту Windows Protected Audio DG.", "For SFX, the app will turn off system-wide Windows Protected Audio DG.")
            : state == S::outdated ? text ("Отключи старую версию SFX и подключи заново.", "Disconnect the old SFX version, then reconnect.")
            : detach ? text ("SFX подключён. Выбери профиль и нажми «Применить».", "SFX connected. Choose a profile and click Apply.")
                     : text ("Подключи SFX один раз для выхода. Для обработки нужны права администратора.", "Connect SFX once per output. Processing requires administrator rights."), quiet);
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
    save.setButtonText (text ("Применить", "Apply"));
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
                     && (! draft.enabled || (output.getSelectedId() && profile.getSelectedId() && ! draft.needsProfile())));
    remove.setEnabled (std::ranges::find (audio.rules(), draft.path, &ApplicationAudio::Rule::path) != audio.rules().end());
    if (canEdit && ! canEdit (draft.path))
    {
        save.setEnabled (false);
        remove.setEnabled (false);
    }
    timerCallback();
}

void ApplicationSheet::timerCallback()
{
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
    else if (draft.enabled && draft.needsProfile()) message = describe ({ ApplicationAudio::State::sfxEmpty });
    else if (saved == audio.rules().end() || *saved != draft)
        message = draft.profile.isEmpty() ? text ("Без профиля звук пойдёт без эффектов. Нажми «Применить» для сохранения.", "No profile: audio will play without effects. Click Apply to save.")
                                          : text ("Нажми «Применить», чтобы сохранить настройки.", "Click Apply to save changes.");
    else
    {
        message = describe (r, draft.path);
        if (draft.sfx && r.state == ApplicationAudio::State::sfxWaiting && draft.followsWindows())
            message = text ("Нет сигнала. Проверь, не закреплён ли другой выход в самом приложении.",
                            "No signal. Check whether the app is pinned to another output.");
        if (r.state == ApplicationAudio::State::playing || r.state == ApplicationAudio::State::ready) colour = theme::accent;
        else if (r.state >= ApplicationAudio::State::ambiguous && r.state != ApplicationAudio::State::sfxWaiting) colour = theme::warning;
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
    mixer.setBounds (options.removeFromRight (162));
    disconnect.setBounds (mixer.getBounds());
    setup.setBounds (options.removeFromRight (190).reduced (8, 0));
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
