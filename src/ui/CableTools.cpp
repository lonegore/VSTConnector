#include "ui/CableTools.h"
#include "app/AppController.h"
#include "app/DirectRoutes.h"
#include "app/Strings.h"
#include "audio/CableService.h"

namespace
{
using juce::String;
using juce::StringArray;
using juce::File;
constexpr auto quiet = juce::dontSendNotification;
String label (const char* ru, const char* en)
{
    return String::fromUTF8 (currentLanguage() == Language::russian ? ru : en);
}

String profileFailure (int code)
{
    switch (code)
    {
        case -2: return label ("не удалось прочитать профиль", "cannot read profile");
        case -3: return label ("плагин недоступен или заблокирован. Проверь сканирование", "plug-in unavailable or blocked; check scan results");
        case -4: return label ("плагин не загрузился. Проверь число каналов", "plug-in could not load; check channel count");
        case -5: return label ("неподдерживаемые настройки плагина", "unsupported plug-in settings");
        case -6: return label ("нет включённых эффектов", "no enabled effects");
        case -7: return label ("плагин не ответил вовремя", "plug-in timed out");
        case -8: return label ("процесс неожиданно завершился", "process exited unexpectedly");
        default: return label ("не удалось запустить процесс", "could not start process");
    }
}

String eventDescription (const String& line)
{
    const auto event = line.fromFirstOccurrenceOf ("  ", false, false);
    if (event.startsWith ("SAR skipped: "))
        return label ("Пропущено тактов с момента запуска или сброса: ", "Missed ticks since startup or reset: ")
             + event.fromFirstOccurrenceOf (": ", false, false);
    const auto entry = event.fromFirstOccurrenceOf (": ", false, false);
    if (entry.isEmpty()) return line;
    const auto prefix = event.upToFirstOccurrenceOf (": ", true, false);
    auto value = [&] (const char* key) { return entry.fromFirstOccurrenceOf (key, false, false).upToFirstOccurrenceOf (" ", false, false); };
    if (entry.startsWith ("restored ")) return prefix + label ("восстановлена привязка ", "restored binding for ") + entry.substring (9);
    if (entry.startsWith ("failed to restore ")) return prefix + label ("не удалось восстановить привязку ", "failed to restore binding for ") + entry.substring (18);
    if (entry == "closed") return prefix + label ("кабель отключён", "cable closed");
    StringArray notes;
    if (entry.contains ("profile failed="))
    {
        notes.add ("VST: " + profileFailure (-value ("profile failed=").getIntValue()));
        if (entry.contains ("retry_s=")) notes.add (label ("повтор через ", "retry in ") + value ("retry_s=") + label (" с", " s"));
    }
    if (entry.contains ("listen failed")) notes.add (label ("ошибка прослушивания", "Listen failed"));
    if (entry.startsWith ("failed")) notes.add (label ("ошибка подключения", "connection failed"));
    if (entry.startsWith ("blocked")) notes.add (label ("проверка устройств", "checking devices"));
    if (entry.startsWith ("default ")) notes.add (label ("защита от петли: кабель выбран по умолчанию", "feedback protection: cable is a Windows default"));
    if (entry.contains ("queue busy")) notes.add (label ("очередь VST занята", "VST queue busy"));
    if (entry.contains ("late reply")) notes.add (label ("опоздал ответ VST", "late VST reply"));
    if (entry.contains ("possible repeat=")) notes.add (label ("возможный повтор звука", "possible audio repeat"));
    if (notes.isEmpty())
    {
        if (entry.startsWith ("starting")) return prefix + label ("подключение", "connecting");
        if (! entry.startsWith ("ready")) return event;
        notes.add (label ("готов", "ready"));
        if (entry.contains (" render")) notes.add (label ("воспроизведение", "playback"));
        if (entry.contains (" capture")) notes.add (label ("запись", "recording"));
        if (entry.contains (" VST")) notes.add ("VST");
        if (entry.contains ("recovered=")) notes.add (label ("восстановлений VST: ", "VST recoveries: ") + value ("recovered="));
        if (entry.contains (" sample ")) notes.add (label ("нагрузка VST: ", "VST load: ") + value ("vst_pct=") + "%");
    }
    return prefix + notes.joinIntoString (", ");
}

// Product code of the supported x64 MSI. Never execute an uninstall command from the registry.
constexpr auto sarProduct = "{19ACD01F-A888-4A8E-AD4C-AB39A89CA009}";
bool hasSarPackage()
{
    return juce::WindowsRegistry::getValue (String ("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\")
                                           + sarProduct + "\\DisplayVersion") == "0.14.0.433";
}

void addCopy (CableStore::List& list, VirtualCable copy)
{
    copy.id = juce::Uuid().toString();
    copy.enabled = false;
    const auto base = copy.name.substring (0, 28);
    for (int n = 2; std::ranges::any_of (list, [&] (const auto& c) { return c.name.equalsIgnoreCase (copy.name); }); ++n)
        copy.name = base + " " + String (n);
    list.push_back (std::move (copy));
}
}

class CableTools::Batch final : public juce::Component
{
    enum Setting { sound, volume, balance, fallback };

    struct Row final : juce::ToggleButton
    {
        String preview;
        bool offline = false;

        void focusGained (FocusChangeType cause) override
        {
            ToggleButton::focusGained (cause);
            if (auto* viewport = findParentComponentOfClass<SmoothViewport>())
            {
                viewport->scroll->cancel();
                viewport->setViewPosition (0, std::min (getY(), std::max (viewport->getViewPositionY(), getBottom() - viewport->getHeight())));
            }
        }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            g.fillAll (getToggleState() ? theme::selectedRow : over ? theme::hoverBottom : theme::workArea);
            auto area = getLocalBounds().reduced (9, 0);
            g.setFont (theme::font (13));
            g.setColour (! isEnabled() ? theme::disabledText : getToggleState() ? theme::accent : theme::secondaryText);
            g.drawText (preview, area.removeFromRight (juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), preview) + 6),
                        juce::Justification::centredRight);
            if (offline)
            {
                g.setColour (theme::secondaryText);
                g.drawText (label ("выкл.", "off"), area.removeFromRight (44), juce::Justification::centred);
            }
            g.setColour (theme::separator);
            g.fillRect (getLocalBounds().removeFromBottom (1));
            theme::drawToggle (g, *this, area.withTrimmedRight (6), over, down);
        }
    };

public:
    explicit Batch (CableTools& owner) : tools (owner)
    {
        for (auto* child : std::initializer_list<juce::Component*> { &heading, &total, &setting, &view, &all, &clear,
                                                                    &hint, &apply, &cancel, &slider, &value })
            addAndMakeVisible (child);
        heading.setText (label ("1. Выбери кабели", "1. Select cables"), quiet);
        setting.setText (label ("2. Что изменить?", "2. What should change?"), quiet);
        for (auto* title : { &heading, &setting }) title->setFont (theme::font (15, true));
        view.setViewedComponent (&rows, false);
        view.setScrollBarsShown (true, false);
        for (const auto& c : tools.app.virtualCables())
        {
            auto* row = checks.add (new Row());
            rows.addAndMakeVisible (row);
            row->setComponentID (c.id);
            row->setMouseClickGrabsKeyboardFocus (false);
            row->onClick = [this] { update(); };
        }
        all.setButtonText (label ("Выбрать все", "Select all"));
        clear.setButtonText (label ("Снять выбор", "Clear selection"));
        all.onClick = [this] { selectAll (true); };
        clear.onClick = [this] { selectAll (false); };
        const StringArray names { label ("Звук", "Sound"), tr (Text::mixVolume), tr (Text::mixBalance),
                                  label ("Если VST недоступен", "If VST is unavailable") };
        for (int i = 0; i < names.size(); ++i)
        {
            addAndMakeVisible (settings[i]);
            settings[i].setButtonText (names[i]);
            settings[i].onClick = [this, i] { if (i != mode) choose (static_cast<Setting> (i)); };
        }
        for (auto& option : options)
        {
            addAndMakeVisible (option);
            option.onClick = [this, &option] { first = &option == &options[0]; update(); };
        }
        slider.setDoubleClickReturnValue (true, 0);
        slider.onValueChange = [this] { update(); };
        cancel.setButtonText (tr (Text::cancel));
        cancel.onClick = [this] { update(); };
        apply.onClick = [this] { commit(); };
        choose (sound);
    }

    void resized() override
    {
        auto right = getLocalBounds();
        auto left = right.removeFromLeft (right.getWidth() * 54 / 100);
        right.removeFromLeft (24);
        auto titles = left.removeFromTop (30);
        total.setBounds (titles.removeFromRight (156));
        heading.setBounds (titles);
        setting.setBounds (right.removeFromTop (30));
        const auto pair = [] (juce::Rectangle<int> r, juce::Component& a, juce::Component& b)
        {
            a.setBounds (r.removeFromLeft (r.getWidth() / 2).withTrimmedRight (3));
            b.setBounds (r.withTrimmedLeft (3));
        };
        pair (left.removeFromBottom (30), all, clear);
        left.removeFromBottom (10);
        constexpr int rowHeight = 31;
        view.setBounds (left.withTrimmedBottom (left.getHeight() % rowHeight));
        const int height = checks.size() * rowHeight;
        rows.setSize (left.getWidth() - (height > view.getHeight() ? view.getScrollBarThickness() : 0), height);
        for (int i = 0; i < checks.size(); ++i) checks[i]->setBounds (0, i * rowHeight, rows.getWidth(), rowHeight);
        pair (right.removeFromTop (30), settings[0], settings[1]);
        right.removeFromTop (6);
        pair (right.removeFromTop (30), settings[2], settings[3]);
        right.removeFromTop (18);
        auto controls = right.removeFromTop (30);
        pair (controls, options[0], options[1]);
        value.setBounds (controls.removeFromRight (84));
        slider.setBounds (controls);
        auto bottom = right.removeFromBottom (30);
        if (cancel.isVisible()) pair (bottom, apply, cancel);
        else apply.setBounds (bottom);
        hint.setBounds (right.withTrimmedTop (10));
    }

private:
    void selectAll (bool select)
    {
        for (auto* row : checks) row->setToggleState (select && row->isEnabled(), quiet);
        update();
    }

    void choose (Setting next)
    {
        mode = next;
        for (int i = 0; i < 4; ++i) settings[i].setToggleState (mode == i, quiet);
        const bool numeric = mode == volume || mode == balance;
        for (auto& option : options) option.setVisible (! numeric);
        slider.setVisible (numeric);
        value.setVisible (numeric);
        first = true;
        if (numeric)
        {
            slider.setTitle (settings[mode].getButtonText());
            slider.setRange (mode == volume ? -60 : -100, mode == volume ? 12 : 100, 1);
            slider.setValue (0, quiet);
        }
        else
        {
            options[0].setButtonText (mode == sound ? tr (Text::mute) : label ("Исходный звук", "Original audio"));
            options[1].setButtonText (mode == sound ? tr (Text::unmute) : label ("Тишина", "Silence"));
        }
        hint.setText (mode == sound ? label ("Заглушение отключает звук на выходе. Приложения останутся подключёнными.",
                                             "Muting silences the output. Apps stay connected.")
            : mode == volume ? label ("У всех выбранных кабелей будет одинаковая громкость. Двойной щелчок вернёт 0 дБ.",
                                      "Set the same volume for each selected cable. Double-click to return to 0 dB.")
            : mode == balance ? label ("Только для стерео. Влево — громче левый канал, вправо — правый. Двойной щелчок вернёт баланс в центр.",
                                       "Stereo only. Move left or right to favour that channel. Double-click to centre the balance.")
            : label ("Что передавать, пока эффекты выключены, загружаются или не отвечают.",
                     "Choose what the cable sends while effects are off, loading or unresponsive."), quiet);
        update();
        if (isShowing()) hintFade.start();
    }

    String describe (int n) const
    {
        if (mode == sound) return n ? label ("Заглушён", "Muted") : label ("Со звуком", "Unmuted");
        if (mode == fallback) return n ? label ("Тишина", "Silence") : label ("Исходный звук", "Original audio");
        if (mode == volume) return (n > 0 ? "+" : "") + String (n) + label (" дБ", " dB");
        return n ? (n < 0 ? "L " : "R ") + String (std::abs (n)) + "%" : label ("Центр", "Centre");
    }

    void update()
    {
        cancel.setVisible (false);
        apply.setButtonText (label ("Применить…", "Apply…"));
        options[0].setToggleState (first, quiet);
        options[1].setToggleState (! first, quiet);
        const int target = mode == sound ? first : mode == fallback ? ! first : juce::roundToInt (slider.getValue());
        value.setText (describe (target), quiet);
        original = tools.app.virtualCables();
        auto list = original;
        int selected = 0, available = 0;
        changed = 0;
        for (auto* row : checks)
        {
            const auto c = std::ranges::find (list, row->getComponentID(), &VirtualCable::id);
            const bool valid = c != list.end() && (mode != balance || c->range.selected().count == 2);
            row->setEnabled (valid);
            if (! valid) row->setToggleState (false, quiet);
            available += valid;
            if (c == list.end()) continue;
            row->setButtonText (c->name);
            row->offline = ! c->enabled;
            const int old = mode == sound ? c->mix.muted : mode == fallback ? c->requireEffects
                          : mode == volume ? c->mix.db : c->mix.balance;
            row->preview = valid ? describe (old) : label ("Только стерео", "Stereo only");
            if (row->getToggleState())
            {
                ++selected;
                if (old != target)
                {
                    row->preview += String::fromUTF8 (" → ") + describe (target);
                    ++changed;
                    if (mode == sound) c->mix.muted = first;
                    if (mode == fallback) c->requireEffects = ! first;
                    if (mode == volume) c->mix.db = target;
                    if (mode == balance) c->mix.balance = target;
                }
            }
            row->setTooltip (c->name + ": " + row->preview);
            row->setDescription (row->preview);
            row->repaint();
        }
        total.setText (label ("Выбрано: ", "Selected: ") + String (selected) + " / " + String (available), quiet);
        all.setEnabled (selected < available);
        clear.setEnabled (selected > 0);
        apply.setEnabled (changed > 0);
        tools.message.setColour (juce::Label::textColourId, theme::secondaryText);
        tools.message.setText (checks.isEmpty() ? tr (Text::cableEmpty)
            : ! available ? label ("Нет стереокабелей.", "No stereo cables.")
            : ! selected ? label ("Отметь кабели слева, чтобы увидеть изменения.", "Select cables on the left to preview changes.")
            : ! changed ? label ("У выбранных кабелей уже стоит это значение.", "The selected cables already use this setting.")
            : summary(), quiet);
        preview = std::move (list);
        resized();
    }

    String summary() const
    {
        const auto action = slider.isVisible() ? value.getText() : options[first ? 0 : 1].getButtonText();
        return settings[mode].getButtonText() + ": " + action + label ("  ·  Изменится кабелей: ", "  ·  Cables to change: ") + String (changed);
    }

    void commit()
    {
        if (! apply.isEnabled()) return;
        if (original != tools.app.virtualCables())
        {
            update();
            return tools.message.setText (label ("Настройки изменились. Проверь выбор ещё раз.", "Settings changed. Review your selection."), quiet);
        }
        if (! cancel.isVisible())
        {
            tools.message.setColour (juce::Label::textColourId, theme::warning);
            tools.message.setText (summary(), quiet);
            cancel.setVisible (true);
            apply.setButtonText (label ("Подтвердить", "Confirm"));
            resized();
            return;
        }
        const auto result = tools.app.saveCables (std::move (preview));
        if (result.wasOk()) selectAll (false);
        else update();
        tools.finish (result.wasOk());
    }

    CableTools& tools;
    TextLabel heading, setting, total { theme::secondaryText, juce::Justification::centredRight };
    TextLabel hint { theme::secondaryText, juce::Justification::topLeft }, value { theme::accent, juce::Justification::centredRight };
    juce::Component rows;
    juce::OwnedArray<Row> checks;
    SmoothViewport view;
    PushButton all, clear, apply, cancel;
    std::array<PushButton, 4> settings;
    std::array<PushButton, 2> options;
    TrackSlider slider;
    FadeIn hintFade { hint };
    Setting mode = sound;
    bool first = true;
    int changed = 0;
    CableStore::List original, preview;
};

CableTools::~CableTools() = default;

CableTools::CableTools (AppController& controller, size_t selected) : Sheet (848, 470), app (controller)
{
    setHeading (tr (Text::engineLog));
    const StringArray names { label ("Диагностика", "Diagnostics"), label ("Журнал", "Events"),
        label ("Приложения", "Applications"), label ("Каналы", "Channels"),
        label ("Матрица", "Matrix"), label ("Группа", "Batch"),
        label ("Копии", "Backups"), label ("Компоненты", "Components") };
    const StringArray help {
        label ("Проверь, откуда приходит звук и где он останавливается.", "Trace audio from the source to the receiver."),
        label ("Посмотри, когда менялось подключение и возникали ошибки.", "Review connections and errors over time."),
        label ("Направь звук программы в кабель или выбери кабель её микрофоном.", "Send app audio to a cable or use a cable as the app’s microphone."),
        label ("Поменяй каналы местами или запусти эффекты отдельно.", "Swap channels or run effects in a separate process."),
        label ("Смешай входы для 5.1 или 7.1. Для стерео открой «Каналы».", "Mix 5.1 or 7.1 inputs. For stereo open Channels."),
        label ("Измени одну настройку сразу у нескольких кабелей.", "Change one setting across several cables."),
        label ("Скопируй кабель, перенеси настройки или восстанови их из архива.", "Duplicate a cable, transfer settings or restore a backup."),
        label ("Проверь установку драйвера, службы и обработки звука Windows.", "Check the driver, service and Windows audio processing.") };
    for (int i = 0; i < count; ++i)
    {
        addAndMakeVisible (tabs[i]);
        tabs[i].setButtonText (names[i]);
        tabs[i].setTooltip (help[i]);
        tabs[i].onClick = [this, i] { if (i != page) show (static_cast<Page> (i)); };
    }
    for (int i = 0; i < static_cast<int> (actions.size()); ++i)
    {
        addChildComponent (actions[i]);
        actions[i].onClick = [this, i] { action (i); };
    }
    for (size_t i = 0; i < source.size(); ++i)
    {
        addChildComponent (source[i]);
        addChildComponent (levels[i]);
        source[i].setTooltip (label ("Какой вход передавать на этот выход. Один вход можно повторить на нескольких выходах.",
                                     "Select the input for this output. Several outputs can use the same input."));
    }
    addAndMakeVisible (report);
    report.setMultiLine (true, true);
    report.setReadOnly (true);
    report.setFont (theme::font());
    report.setColour (juce::TextEditor::backgroundColourId, theme::workArea);
    addAndMakeVisible (done);
    addChildComponent (resources);
    resources.setButtonText ("CPU / RAM");
    resources.setTooltip (label ("Показать нагрузку цепочек и память процессов VST. Выбери «Все кабели», чтобы увидеть и физические устройства.",
                                 "Show chain CPU and VST process memory. Select All cables to include physical devices."));
    resources.setClickingTogglesState (true);
    resources.onClick = [this] { show (status); };
    done.setButtonText (label ("Закрыть", "Close"));
    done.onClick = [this] { close(); };
    addAndMakeVisible (message);
    addChildComponent (guide);
    guide.setColour (juce::Label::textColourId, theme::secondaryText);
    guide.setFont (theme::font (13.0f));
    addAndMakeVisible (cable);
    cable.setTitle (tr (Text::cableName));
    cable.setTooltip (label ("Выбери кабель для просмотра или настройки. Выбор здесь не меняет выход Windows.",
                             "Select a cable to view or configure. This selection leaves the Windows output unchanged."));
    addChildComponent (filter);
    addChildComponent (process);
    addChildComponent (stereoLabel);
    addChildComponent (stereoMode);
    addChildComponent (vstLabel);
    addChildComponent (profileLabel);
    stereoLabel.setText (label ("Каналы стерео", "Stereo channels"), quiet);
    stereoMode.setTitle (tr (Text::cableChannels));
    for (auto item : { Text::mixStereo, Text::mixSwap, Text::mixMono, Text::mixLeft, Text::mixRight })
        stereoMode.addItem (tr (item), stereoMode.getNumItems() + 1);
    stereoMode.setTooltip (tr (Text::mixChannelsHint));
    stereoLabel.setInterceptsMouseClicks (true, false);
    stereoLabel.setTooltip (stereoMode.getTooltip());
    vstLabel.setText (label ("Обработка VST", "VST processing"), quiet);
    profileLabel.setText (label ("Профиль", "Profile"), quiet);
    addChildComponent (clockLabel);
    addChildComponent (correction);
    addChildComponent (clockValue);
    clockLabel.setText (tr (Text::cableCorrection), quiet);
    clockLabel.setInterceptsMouseClicks (true, false);
    clockLabel.setTooltip (tr (Text::correctionHint));
    correction.setTitle (tr (Text::cableCorrection));
    correction.setTooltip (tr (Text::correctionHint));
    correction.setRange (-500, 500, 1);
    correction.setDoubleClickReturnValue (true, 0);
    correction.onValueChange = [this]
    {
        clockValue.setText (String (juce::roundToInt (correction.getValue())) + " ppm", quiet);
        message.setText ({}, quiet);
    };
    addChildComponent (downmix);
    addChildComponent (grid);
    addChildComponent (useMatrix);
    useMatrix.setButtonText (label ("Смешивать входы по матрице, %", "Mix inputs using the matrix, %"));
    useMatrix.setTooltip (label ("Строка — выход, столбец — вход. 100 передаёт исходный уровень, −100 меняет полярность. Сумма свыше 100% может перегрузить выход. Выключи матрицу, чтобы вернуть выбор на вкладке «Каналы».",
                                 "Rows are outputs, columns are inputs. 100 preserves gain, −100 reverses polarity. A sum above 100% can clip. Disable the matrix to use the Channels tab’s input selections."));
    useMatrix.onClick = [this] { grid.setEnabled (useMatrix.getToggleState()); };
    addChildComponent (requireVst);
    requireVst.setButtonText (tr (Text::requireVst));
    requireVst.setTooltip (tr (Text::requireVstHint));
    downmix.setButtonText (label ("Свести в стерео на выходах 1 и 2", "Mix to stereo on outputs 1 and 2"));
    downmix.setTooltip (label ("Порядок: L, R, центр, LFE, тыл L/R, боковые L/R. LFE пропускается. Остальные выходы замолчат.",
                               "Order: L, R, centre, LFE, rear L/R, side L/R. Omits LFE and silences the other outputs."));
    for (const auto& c : app.virtualCables())
        ids.add (c.id);
    cable.addItem (label ("Все кабели", "All cables"), 1);
    for (const auto& c : app.virtualCables())
        cable.addItem (c.name, ids.indexOf (c.id) + 2);
    cable.setSelectedId (selected < app.virtualCables().size() ? static_cast<int> (selected) + 2 : 1, quiet);
    cable.onChange = [this] { show (page); };
    filter.onChange = [this]
    {
        if (page == service)
        {
            component = filter.getSelectedId();
            return show (service);
        }
        if (page == journal) readJournal();
        if (page == routing) readApps();
        if (page == channels) updateProcessing();
    };
    process.onChange = [this]
    {
        confirm = -1;
        message.setText ({}, quiet);
        if (page == channels) updateProcessing();
        if (page == routing) updateRoutingActions();
    };
    show (status);
    startTimer (500);
}

const VirtualCable* CableTools::current() const
{
    if (cable.getSelectedId() < 2) return nullptr;
    const auto id = ids[cable.getSelectedId() - 2];
    const auto& list = app.virtualCables();
    const auto found = std::ranges::find (list, id, &VirtualCable::id);
    return found != list.end() ? &*found : nullptr;
}

void CableTools::refresh() {}

void CableTools::show (Page next)
{
    const bool switching = page != next;
    if (switching && hasKeyboardFocus (true) && ! tabs[next].hasKeyboardFocus (false))
        grabKeyboardFocus();
    page = next;
    resources.setVisible (page == status);
    if (page != status) resources.setToggleState (false, quiet);
    restore.reset();
    confirm = -1;
    message.setColour (juce::Label::textColourId, theme::text);
    message.setText ({}, quiet);
    guide.setVisible (page != matrix && page != channels);
    guide.setText (tabs[page].getTooltip(), quiet);
    for (int i = 0; i < count; ++i)
        tabs[i].setToggleState (page == i, quiet);
    const bool all = page == journal || page == status;
    cable.setItemEnabled (1, all || ids.isEmpty());
    if (! all && ! current() && ! ids.isEmpty())
        cable.setSelectedId (2, quiet);
    cable.setVisible (page != service && page != batch);
    const auto* c = current();
    const auto width = c ? c->range.selected().count : 0;
    const bool wide = page == channels && width > 2;
    grid.setVisible (page == matrix && width > 2);
    useMatrix.setVisible (grid.isVisible());
    batchPanel.reset();
    stereoMode.setVisible (page == channels && width == 2);
    stereoLabel.setVisible (stereoMode.isVisible());
    vstLabel.setVisible (page == channels && c);
    requireVst.setVisible (vstLabel.isVisible());
    profileLabel.setVisible (false);
    clockLabel.setVisible (page == channels && c);
    correction.setVisible (page == channels && c);
    clockValue.setVisible (page == channels && c);
    downmix.setVisible (wide);
    downmix.setToggleState (wide && c->downmix, quiet);
    for (size_t i = 0; i < source.size(); ++i)
    {
        const auto visible = wide && i < width;
        levels[i].setVisible (visible);
        source[i].setVisible (visible);
        if (! visible) continue;
        source[i].clear (quiet);
        source[i].addItem (label ("Тишина", "Silence"), 1);
        for (unsigned j = 1; j <= width; ++j)
            source[i].addItem (label ("Вход ", "Input ") + String (j), static_cast<int> (j + 1));
        source[i].setSelectedId (c->channels[i] + 1, quiet);
        source[i].setEnabled (! c->matrix);
        source[i].setTextWhenNothingSelected (c->matrix ? label ("Матрица", "Matrix") : String());
        if (c->matrix) source[i].setSelectedId (0, quiet);
    }
    report.setVisible (! wide && ! grid.isVisible() && page != batch);
    report.clear();
    filter.clear (quiet);
    filter.setTooltip ({});
    filter.setTitle ({});
    process.clear (quiet);
    process.setTooltip ({});
    process.setTitle ({});
    process.setTextWhenNothingSelected ({});
    filter.setVisible (page == service || page == journal || page == routing || (page == channels && c));
    process.setVisible (page == routing || page == journal);
    StringArray buttons;
    for (auto& actionButton : actions) actionButton.setTooltip ({});
    if (page == status)
    {
        guide.setText (resources.getToggleState()
            ? label ("100% CPU — одно логическое ядро. «Все кабели» покажет также микрофоны и другие устройства.",
                     "100% CPU is one logical core. Select All cables to include microphones and other devices.")
            : label ("Выбери один кабель и нажми «Задержка…». Воспроизведение можно оставить включённым.",
                     "Select one cable and click Latency… You can keep audio playing."), quiet);
        buttons.add (label ("Тестовый сигнал…", "Test tone…"));
        buttons.add (label ("Повторить запуск", "Retry profile"));
        buttons.add (detailed ? label ("Кратко", "Summary") : label ("Подробнее", "Details"));
        buttons.add (label ("Сохранить отчёт…", "Save report…"));
        buttons.add (label ("Задержка…", "Latency…"));
        actions[4].setTooltip (label ("Выбери готовый кабель без заглушения. Три коротких сигнала добавятся к текущему звуку. Убавь громкость: их могут услышать другие. Громкий фон может помешать замеру.",
                                      "Select a ready, unmuted cable. Three short signals will mix with playback. Lower the volume: others may hear them. Loud audio can mask the signals."));
        actions[2].setTooltip (label ("Переключает между подсказками и подробными измерениями.", "Switch between guidance and detailed measurements."));
        actions[3].setTooltip (label ("Один текстовый файл. Может содержать имена кабелей и приложений. Звук и настройки плагинов не записываются.",
                                      "One text file. May contain cable and application names. No audio or plug-in settings."));
        actions[1].setTooltip (label ("После ошибки повторно загружает отдельный VST-профиль только этого кабеля.",
                                      "Retry this cable’s separate VST profile after a failure."));
        actions[0].setTooltip (label ("Выбери кабель без активного воспроизведения. После подтверждения прозвучит 440 Гц, −36 дБFS, ⅓ секунды. Эффекты могут усилить звук.",
                                      "Select a cable with no active playback. After confirmation, play 440 Hz at −36 dBFS for ⅓ second. Effects can increase the level."));
    }
    else if (page == journal)
    {
        guide.setText (label ("Слева — что показать здесь. Справа — какие новые события записывать после «Применить».",
                              "Left: which events to show. Right: which new events to record after you click Apply."), quiet);
        filter.addItemList ({ label ("Все события", "All events"), label ("Предупреждения и ошибки", "Warnings and errors"),
                              label ("Только ошибки", "Errors only") }, 1);
        filter.setSelectedId (1, quiet);
        filter.setTooltip (label ("Какие строки показывать в этом окне. Содержимое файла не изменится.", "Filter the displayed entries without changing the log file."));
        process.addItemList ({ label ("Записывать все события", "Log all events"), label ("Записывать предупреждения и ошибки", "Log warnings and errors"),
                               label ("Записывать только ошибки", "Log errors only") }, 1);
        process.setSelectedId (app.cableOptions().logLevel + 1, quiet);
        process.setTooltip (label ("Подробность записи для всех кабелей. Нажми «Применить», чтобы изменить запись новых событий.",
                                   "Controls new entries for all cables. Click Apply to change the recording level."));
        buttons = { label ("Обновить", "Refresh"), label ("Сохранить…", "Save…"), label ("Очистить журнал", "Clear log"), tr (Text::cableApply) };
        actions[1].setTooltip (label ("Сохранить видимые события. Для технических данных открой «Диагностику» и сохрани отчёт.",
                                      "Save visible events. For technical data, open Diagnostics and save a report."));
        actions[2].setTooltip (label ("Очистить текущий журнал всех кабелей. Предыдущий файл останется в истории отчёта.",
                                      "Clear the current log for all cables. The previous file remains in report history."));
        readJournal();
    }
    else if (page == routing)
    {
        guide.setText (label ("Выбери кабель вверху, затем направление и приложение. Нажми «Назначить».",
                              "Select a cable above, choose playback or recording and an app, then click Assign."), quiet);
        filter.addItemList ({ label ("Воспроизведение", "Playback"), label ("Запись", "Recording") }, 1);
        filter.setSelectedId (1, quiet);
        filter.setTooltip (label ("Воспроизведение отправляет звук в кабель. Запись берёт звук из кабеля.",
                                  "Playback sends sound into the cable. Recording takes sound from it."));
        buttons = { label ("Обновить", "Refresh"), label ("Назначить", "Assign"), label ("Добавить EXE…", "Add EXE…"),
                    label ("Снять привязку", "Remove binding") };
        process.setTooltip (label ("Назначение меняет устройство приложения в Windows. Для закрытой программы сохраняется путь к EXE.",
                                   "Assign changes the Windows device for this app. For a closed app, the EXE path is saved."));
        readApps();
    }
    else if (page == channels && c)
    {
        correction.setValue (c->ppm, quiet);
        correction.onValueChange();
        stereoMode.setSelectedId (c->mix.mode + 1, quiet);
        requireVst.setToggleState (c->requireEffects, quiet);
        filter.setTitle (vstLabel.getText());
        filter.addItem (label ("Обычный режим", "Standard"), 1);
        filter.addItem (label ("Профиль в отдельном процессе", "Profile in a separate process"), 2);
        filter.setSelectedId (c->isolatedProfile.isEmpty() ? 1 : 2, quiet);
        filter.setTooltip (label ("Обычно достаточно цепочки на вкладке «Без кабеля». Отдельный процесс защищает другие кабели от зависания плагина.",
                                  "Normally the cable-free chain is enough. A separate process protects other cables if a plug-in hangs."));
        process.setTitle (profileLabel.getText());
        process.setTextWhenNothingSelected (label ("Выбери профиль", "Select profile"));
        process.setTooltip (label ("Сохранённый набор эффектов и их настроек. При запуске он загрузится только для выбранного кабеля.",
                                   "A saved set of effects and their settings, loaded at startup for this cable alone."));
        profileIds.clear();
        for (const auto& entry : app.profiles())
        {
            profileIds.add (entry.id);
            process.addItem (entry.name, profileIds.size());
        }
        if (c->isolatedProfile.isNotEmpty() && ! profileIds.contains (c->isolatedProfile))
        {
            profileIds.add (c->isolatedProfile);
            process.addItem (label ("Профиль недоступен", "Profile unavailable"), profileIds.size());
            process.setItemEnabled (profileIds.size(), false);
        }
        process.setSelectedId (profileIds.indexOf (c->isolatedProfile) + 1, quiet);
        buttons.add (label ("Применить", "Apply"));
        if (wide && ! c->matrix) buttons.add (label ("По порядку", "Sequential"));
    }
    else if (page == matrix)
    {
        if (grid.isVisible())
        {
            showMatrix (*c);
            buttons = { tr (Text::cableApply), label ("По порядку", "Sequential"), label ("Обнулить", "Zero all") };
        }
        else report.setText (label ("Выбери кабель с 6 или 8 каналами. Для стерео используй вкладку «Каналы».",
                                    "Select a 6- or 8-channel cable. Use Channels for stereo."), false);
    }
    else if (page == batch)
    {
        guide.setText (label ("Измени одну настройку сразу у нескольких кабелей. Отключённые кабели сохранят её до включения.",
                              "Change one setting across several cables. Disabled cables will use it when enabled."), quiet);
        batchPanel = std::make_unique<Batch> (*this);
        addAndMakeVisible (*batchPanel);
    }
    else if (page == storage)
        buttons = { label ("Дублировать", "Duplicate"), label ("Сброс звука", "Reset mix"), label ("Экспорт…", "Export…"),
                    label ("Импорт…", "Import…"), label ("Копия ZIP…", "Backup ZIP…"), label ("Из ZIP…", "Restore ZIP…") };
    else if (page == service)
    {
        filter.addItemList ({ label ("Служба кабелей", "Cable service"), label ("Драйвер SAR", "SAR driver"), "Windows APO" }, 1);
        filter.setSelectedId (component, quiet);
        filter.setTooltip (tabs[service].getTooltip());
        buttons = { label ("Обновить статус", "Refresh status"), String(), String() };
    }
    for (int i = 0; i < static_cast<int> (actions.size()); ++i)
    {
        auto& b = actions[i];
        b.setVisible (i < buttons.size());
        b.setButtonText (buttons[i]);
        b.setEnabled (page == status ? i >= 2 || (c && c->enabled && ! c->mix.muted && ! app.simulatesCables())
                      : page == storage ? i >= 2 || c != nullptr
                      : page != routing || ! i || (c && (c->enabled || i == 3)));
    }
    if (page == service) showComponents();
    if (page == routing) updateRoutingActions();
    if (page == storage)
        report.setText (label ("Дубликат получает новое имя и создаётся выключенным. Сброс звука вернёт исходные громкость, баланс, каналы, буфер и коррекцию часов. Формат Windows и привязки сохранятся.\n\n"
                               "Экспорт JSON сохраняет все кабели без путей приложений. Импорт добавляет их выключенными, с новыми идентификаторами. Действующие кабели не заменяются.\n\n"
                               "ZIP содержит настройки, привязки, цепочки и профили. В архиве могут быть личные пути к файлам. Храни его в надёжном месте.",
                               "Duplicates start disabled with a new name. Reset mix restores gain, balance, channels, buffer and clock settings. Windows format and bindings stay in place.\n\n"
                               "JSON exports all cables without application paths. Import adds disabled copies with fresh IDs. Existing cables stay in place.\n\n"
                               "The ZIP includes settings, bindings, chains and profiles. Keep it private: it may contain local file paths."), false);
    if (page == channels && c) updateProcessing();
    if (wide && c->matrix)
        message.setText (label ("Входы задаёт вкладка «Матрица».", "Inputs are controlled by the Matrix tab."), quiet);
    if (page == channels && ! c) report.setText (tr (Text::cableEmpty), false);
    resized();
    timerCallback();
    if (switching)
    {
        if (isShowing() && getPeer() && theme::animationsAreEnabled())
        {
            reveal = 0;
            turn.start (false);
        }
        else
        {
            tabPosition = page * 100;
            reveal = 1;
        }
        repaint();
    }
}

void CableTools::showComponents()
{
    const bool real = ! app.simulatesCables();
    const bool canChange = real && ! app.needsCables() && ! maintaining;
    const auto driver = real ? CableEngine::driverVersion() : String();
    const auto build = real ? cableService::build() : String();
    const auto apo = real ? app.directRoutes().apoBuild() : String();
    const auto missing = label ("не найден", "not detected");
    String text;
    text << "VST Connector " VSTC_RELEASE "     SAR: " << (driver.isEmpty() ? missing : driver)
         << label ("     Служба: ", "     Service: ") << (build.isEmpty() ? String::fromUTF8 ("—") : build.substring (0, 12))
         << "     APO: " << (apo.isEmpty() ? missing : apo) << "\n\n";
    auto& install = actions[1];
    auto& remove = actions[2];
    actions[0].setTooltip (label ("Повторно проверить установленные компоненты.", "Check installed components again."));
    if (component == 1)
    {
        const auto installed = real && cableService::installed();
        const auto running = installed && cableService::process();
        const bool update = installed && (build.isEmpty() || build != cableService::applicationBuild());
        text << label ("Служба создаёт кабели при запуске Windows и сохраняет их, когда ты закрываешь окно.\n\n",
                       "The service starts cables with Windows and keeps them available when you close the window.\n\n")
             << (! installed ? label ("Служба не установлена для этого пользователя.", "Service not installed for this user.")
                 : ! running ? label ("Служба остановлена.", "Service stopped.")
                 : update ? label ("Сборки службы и программы различаются.", "Service and app builds differ.")
                 : label ("Служба работает. Сборка совпадает с программой.", "The service is running and matches the app."))
             << "\n" << label ("Для обслуживания отключи все кабели. После изменения перезапусти приложение и обработку. Настройки сохранятся.",
                               "Disable all cables first. After maintenance restart the app and processing. Your settings are kept.");
        install.setButtonText (! installed ? label ("Установить службу", "Install service")
                               : update ? label ("Обновить службу", "Update service") : label ("Восстановить службу", "Repair service"));
        install.setEnabled (canChange && driver == "0.14.0.433");
        install.setTooltip (label ("Установить проверенную копию текущей программы как службу. Понадобятся права администратора.",
                                   "Install a verified copy of this build as a service. Requires administrator rights."));
        remove.setButtonText (label ("Удалить службу", "Remove service"));
        remove.setEnabled (canChange && installed);
        remove.setTooltip (label ("Удалить только службу. Драйвер, профили и настройки кабелей останутся.", "Remove only the service. Keep the driver, profiles and cable settings."));
    }
    else if (component == 2)
    {
        const bool package = real && hasSarPackage();
        text << label ("Драйвер SAR добавляет виртуальные устройства записи и воспроизведения. Поддерживается версия 0.14.0.433 x64.\n\n",
                       "SAR provides virtual recording and playback devices. Supported version: 0.14.0.433 x64.\n\n")
             << (driver == "0.14.0.433" ? label ("Поддерживаемый драйвер доступен.", "Supported driver available.")
                 : driver.isNotEmpty() ? label ("Версия драйвера не поддерживается.", "Unsupported driver version.")
                 : package ? label ("Пакет установлен, но устройство недоступно. Проверь диспетчер устройств.", "Package installed but device unavailable. Check Device Manager.")
                 : label ("Для установки скачивается подписанный пакет с сайта разработчика.", "Installation downloads the signed package from the developer."))
             << "\n" << label ("Перед удалением отключи все кабели и удали их службу. Драйвер может использоваться другими программами.",
                               "Disable all cables and remove the cable service before uninstalling. Other applications may use this driver.");
        install.setButtonText (tr (Text::installDriver));
        install.setEnabled (real && ! package && driver.isEmpty() && onInstallDriver != nullptr);
        install.setTooltip (tr (Text::driverHint));
        remove.setButtonText (label ("Удалить SAR…", "Uninstall SAR…"));
        remove.setEnabled (canChange && package && build.isEmpty() && ! cableService::installed() && ! cableService::process());
        remove.setTooltip (label ("Открыть мастер удаления Windows для SAR 0.14.0.433. Настройки VST Connector сохранятся.",
                                  "Open the Windows uninstall wizard for SAR 0.14.0.433. VST Connector settings are kept."));
    }
    else
    {
        const auto enabled = app.directRoutes().namesEnabled();
        const auto outdated = app.directRoutes().namesToRepair();
        text << label ("Windows APO подключает эффекты к устройствам на вкладке «Без кабеля». Для новой цепочки начни с той вкладки.\n\n",
                       "Windows APO attaches effects to devices on the cable-free tab. Start there to add a new chain.\n\n")
             << label ("Устройства: ", "Devices: ") << (enabled.isEmpty() ? label ("нет", "none") : enabled.joinIntoString (", "))
             << "\n" << (outdated.isEmpty() ? label ("Нет привязок для восстановления.", "No bindings need repair.")
                          : label ("Восстановить: ", "Repair: ") + outdated.joinIntoString (", "))
             << "\n" << label ("Изменение кратковременно прервёт звук. Удаление затронет все устройства и всех пользователей. Цепочки сохранятся.",
                               "Changes briefly interrupt audio. Removal affects all devices and users. Your chains are kept.");
        install.setButtonText (label ("Восстановить APO", "Repair APO"));
        install.setEnabled (real && onApoChange && ! outdated.isEmpty() && ! app.directRoutes().isChangingSetup());
        install.setTooltip (label ("Обновить только привязки, которым нужно восстановление.", "Update only bindings that need repair."));
        remove.setButtonText (tr (Text::uninstallApo));
        remove.setEnabled (real && onApoChange && ! enabled.isEmpty() && ! app.directRoutes().isChangingSetup());
        remove.setTooltip (tr (Text::uninstallApoAllHint));
    }
    report.setText (text, false);
}

void CableTools::componentAction (int i)
{
    if (i == 0) return show (service);
    if (app.simulatesCables() || ! actions[i].isEnabled()) return;
    if (component == 3)
    {
        if (onApoChange && ! app.directRoutes().isChangingSetup())
            juce::MessageManager::callAsync ([self = SafePointer<CableTools> (this), ask = onApoChange, i]
            {
                if (self && self->page == service && self->component == 3) ask (i == 1);
            });
        return;
    }
    if (component == 2)
    {
        if (i == 1 && onInstallDriver && ! hasSarPackage() && CableEngine::driverVersion().isEmpty())
        {
            juce::MessageManager::callAsync (onInstallDriver);
            close();
        }
        else if (i == 2 && ! app.needsCables() && hasSarPackage() && cableService::build().isEmpty()
                 && ! cableService::installed() && ! cableService::process())
        {
            const auto system = File::getSpecialLocation (File::windowsSystemDirectory);
            if (! system.getChildFile ("msiexec.exe").startAsProcess (String ("/x ") + sarProduct))
                finish (false);
            else message.setText (label ("После завершения мастера обнови статус.", "Refresh status when the wizard finishes."), quiet);
        }
        return;
    }
    if (app.needsCables()) return;
    maintaining = true;
    setEnabled (false);
    message.setText (tr (Text::serviceProgress), quiet);
    juce::Thread::launch ([self = SafePointer<CableTools> (this), i]
    {
        const auto ok = cableService::maintain (i == 2);
        juce::MessageManager::callAsync ([self, ok]
        {
            if (! self) return;
            self->maintaining = false;
            self->setEnabled (true);
            self->show (service);
            self->finish (ok);
        });
    });
}

void CableTools::showMatrix (const VirtualCable& c)
{
    cells.clear();
    headings.clear();
    const int n = static_cast<int> (c.range.selected().count);
    useMatrix.setToggleState (c.matrix.has_value(), quiet);
    grid.setEnabled (c.matrix.has_value());
    const auto title = [this] (String text, int x, int y)
    {
        auto* l = headings.add (new juce::Label ({}, text));
        grid.addAndMakeVisible (l);
        l->setJustificationType (juce::Justification::centred);
        l->setBounds (x, y, 85, 24);
    };
    for (int i = 0; i < n; ++i)
    {
        const auto output = label ("Выход ", "Output ") + String (i + 1);
        title (label ("Вход ", "Input ") + String (i + 1), 92 + i * 87, 0);
        title (output, 0, 25 + i * 28);
        for (int j = 0; j < n; ++j)
        {
            auto* field = cells.add (new juce::TextEditor());
            grid.addAndMakeVisible (field);
            field->setBounds (92 + j * 87, 25 + i * 28, 83, 25);
            field->setJustification (juce::Justification::centred);
            field->setInputRestrictions (4, "-0123456789");
            field->setSelectAllWhenFocused (true);
            field->setText (String (c.matrix ? (*c.matrix)[i][j] : c.channels[i] == j + 1 ? 100 : 0), false);
            field->setTitle (output + label (" от входа ", " from input ") + String (j + 1));
            field->setTooltip (field->getTitle() + String::fromUTF8 (": −100 … 100 %"));
        }
    }
}

void CableTools::updateProcessing()
{
    const bool separate = filter.getSelectedId() == 2;
    process.setVisible (separate);
    profileLabel.setVisible (separate);
    actions[0].setEnabled (! separate || process.getSelectedId() > 0);
    message.setText (separate && ! process.getSelectedId()
                     ? (profileIds.isEmpty() ? label ("Сначала сохрани профиль с эффектами.", "Save an effects profile first.")
                                             : label ("Выбери профиль для этого кабеля.", "Choose a profile for this cable.")) : String(), quiet);
    if (report.isVisible())
        report.setText (separate
            ? label ("Профиль — сохранённый набор эффектов. После сбоя процесс перезапустится через 2, 5 и 30 секунд. Если не помогло, открой «Диагностику».\n\nНужна служба кабелей. Сначала отключи цепочку этого выхода на вкладке «Без кабеля».",
                     "A profile is a saved set of effects. After a crash the process retries in 2, 5 and 30 seconds. If it still fails, open Diagnostics.\n\nRequires the cable service. First disable this output’s chain on the cable-free tab.")
            : label ("Если эффекты уже настроены на вкладке «Без кабеля», оставь обычный режим. Кабель использует включённую цепочку своего выхода.\n\nЕсли один из плагинов часто зависает, выбери «Профиль в отдельном процессе».",
                     "Keep Standard if you already set up effects on the cable-free tab. The cable uses the enabled chain for its output.\n\nIf a plug-in often hangs, choose “Profile in a separate process”."), false);
    resized();
}

void CableTools::resized()
{
    auto area = contentArea();
    cable.setBounds (area.getRight() - 244, 12, 244, 28);
    resources.setBounds (cable.getX() - 122, 12, 112, 28);
    const auto distribute = [] (auto& items, juce::Rectangle<int> r)
    {
        int remaining = 0;
        for (auto& item : items) remaining += item.isVisible();
        for (auto& item : items)
            if (item.isVisible())
                item.setBounds (r.removeFromLeft (r.getWidth() / remaining--).reduced (2, 0));
    };
    auto headingsArea = area.removeFromTop (30);
    tabs[service].setBounds (headingsArea.removeFromRight (126).reduced (2, 0));
    for (int i = 0; i < service; ++i)
        tabs[i].setBounds (headingsArea.removeFromLeft (headingsArea.getWidth() / (service - i)).reduced (2, 0));
    area.removeFromTop (12);
    if (guide.isVisible()) guide.setBounds (area.removeFromTop (27).translated (0, -4));
    auto bottom = area.removeFromBottom (28);
    done.setBounds (bottom.removeFromRight (110));
    message.setBounds (bottom);
    if (actions[0].isVisible())
    {
        area.removeFromBottom (10);
        distribute (actions, area.removeFromBottom (28));
        area.removeFromBottom (12);
    }
    if (vstLabel.isVisible())
    {
        if (stereoMode.isVisible())
        {
            auto row = area.removeFromTop (38).withHeight (28);
            stereoLabel.setBounds (row.removeFromLeft (168));
            stereoMode.setBounds (row);
        }
        auto row = area.removeFromTop (38).withHeight (28);
        vstLabel.setBounds (row.removeFromLeft (168));
        if (process.isVisible())
        {
            filter.setBounds (row.removeFromLeft (288));
            profileLabel.setBounds (row.removeFromLeft (106).withTrimmedLeft (18));
            process.setBounds (row);
        }
        else filter.setBounds (row);
        requireVst.setBounds (area.removeFromTop (32).withTrimmedLeft (168));
    }
    else if (filter.isVisible())
    {
        auto row = area.removeFromTop (28);
        filter.setBounds (row.removeFromLeft (245));
        process.setBounds (row.withTrimmedLeft (10));
        area.removeFromTop (10);
    }
    if (correction.isVisible())
    {
        auto row = area.removeFromBottom (32);
        clockLabel.setBounds (row.removeFromLeft (168));
        clockValue.setBounds (row.removeFromRight (80));
        correction.setBounds (row);
    }
    if (downmix.isVisible())
    {
        downmix.setBounds (area.removeFromBottom (30));
        for (size_t i = 0; i < source.size(); ++i)
        {
            auto row = area.withSizeKeepingCentre (area.getWidth() / 2 - 16, 30)
                .withPosition (area.getX() + static_cast<int> (i / 4) * area.getWidth() / 2,
                               area.getY() + static_cast<int> (i % 4) * (area.getHeight() / 4));
            source[i].setBounds (row.removeFromRight (145));
            levels[i].setBounds (row);
        }
    }
    if (grid.isVisible())
    {
        useMatrix.setBounds (area.removeFromTop (30));
        grid.setBounds (area);
    }
    if (batchPanel) batchPanel->setBounds (area.withTrimmedBottom (10));
    report.setBounds (area.withTrimmedBottom (8));
}

void CableTools::paintOverChildren (juce::Graphics& g)
{
    const auto position = tabPosition / 100.0;
    const int i = static_cast<int> (position);
    const auto a = tabs[i].getBounds().toFloat();
    const auto b = tabs[juce::jmin (i + 1, count - 1)].getBounds().toFloat();
    const auto fraction = static_cast<float> (position - i);
    g.setColour (theme::accent);
    g.fillRect (std::lerp (a.getX(), b.getX(), fraction), a.getBottom() - 2,
                std::lerp (a.getWidth(), b.getWidth(), fraction), 2.0f);
    if (reveal < 1)
    {
        g.setColour (theme::panel.withAlpha (static_cast<float> (1.0 - theme::easedOut (reveal))));
        g.fillRect (contentArea().withTrimmedTop (32).withTrimmedBottom (30));
    }
}

void CableTools::timerCallback()
{
    if (page == status) updateReport();
    if (page == journal && logFile().getSize() != logSize) readJournal();
    if (page == channels && downmix.isVisible())
    {
        const auto* c = current();
        const auto* reading = c ? app.cableReading (*c) : nullptr;
        for (size_t i = 0; i < levels.size(); ++i)
        {
            const auto peak = reading ? reading->stats.levels[i] : 0;
            levels[i].setText (label ("Выход ", "Output ") + String (static_cast<int> (i + 1)) + "     "
                + (peak > 0 ? String (juce::Decibels::gainToDecibels (peak), 1) + " dBFS" : String::fromUTF8 ("—")), quiet);
        }
    }
}

bool CableTools::canProbe (const VirtualCable& c, const CableEngine::Reading* reading, bool measure)
{
    return c.enabled && ! c.mix.muted && reading && reading->state == CableEngine::State::ready
        && (measure || ! reading->playback);
}

void CableTools::updateReport()
{
    const auto* selected = current();
    const auto* reading = selected ? app.cableReading (*selected) : nullptr;
    const bool real = selected && ! app.simulatesCables();
    actions[0].setEnabled (real && canProbe (*selected, reading, false));
    actions[4].setEnabled (real && canProbe (*selected, reading, true));
    actions[1].setEnabled (reading && reading->stats.profileStatus < 0);
    actions[2].setButtonText (resources.getToggleState() ? label ("К кабелям", "Back to cables")
                              : detailed ? label ("Кратко", "Summary") : label ("Подробнее", "Details"));
    if (! report.getHighlightedRegion().isEmpty()) return;
    const auto text = resources.getToggleState() ? processorReport() : describeCables (detailed);
    if (text != report.getText()) report.setText (text, false);
}

String CableTools::processorReport() const
{
    const auto* selected = current();
    const auto cpu = [] (double n) { return n < 0 ? String::fromUTF8 ("—") : String (n, 1) + "%"; };
    const auto processLine = [&] (const ProcessorUsage& usage)
    {
        return "PID " + String (usage.pid) + "    CPU " + cpu (usage.cpu) + "    RAM "
            + (usage.residentMiB < 0 ? String::fromUTF8 ("—") : String (usage.residentMiB, 1) + " MiB");
    };
    String text;
    ProcessorUsage shared;
    for (const auto& route : app.directRoutes().all())
    {
        if (! route->isEnabled()) continue;
        if (selected)
        {
            const auto* ep = app.endpoints().find (route->liveDevice().id, route->direction);
            if (! ep || (! ep->sarId.equalsIgnoreCase ("VstcOut" + selected->id)
                         && ! ep->sarId.equalsIgnoreCase ("VstcIn" + selected->id))) continue;
        }
        if (route->hostUsage().pid) shared = route->hostUsage();
        text << route->device().label << label ("    Поток: CPU ", "    Thread: CPU ") << cpu (route->workerCpu()) << "\n";
        if (route->link() == CaptureHost::Link::stuck)
            text << label ("Цепочка не отвечает. Проверь последний загруженный плагин.\n", "Chain unresponsive. Check the last plug-in loaded.\n");
        else if (route->workerCpu() >= 85)
            text << label ("Высокая нагрузка. Временно отключай эффекты по одному и сравни CPU.\n", "High CPU. Bypass effects one at a time and compare CPU.\n");
    }
    if (shared.pid)
        text = label ("Общий процесс VST    ", "Shared VST host    ") + processLine (shared) + "\n"
             + label ("Память общая для всех цепочек этого процесса.\n\n", "All chains in this process share its memory.\n\n") + text;
    for (const auto& c : app.virtualCables())
        if (! selected || &c == selected)
            if (const auto* r = app.cableReading (c); r && r->profileUsage.pid)
                text << "\n" << c.name << label (" · отдельный процесс    ", " · separate process    ")
                     << processLine (r->profileUsage) << "\n";
    if (text.isEmpty()) text = label ("Нет данных от обработчиков VST.", "No VST processor readings.");
    return text + label ("\n\n100% CPU — одно логическое ядро. Для цепочки показан её аудиопоток. RAM — рабочий набор процесса. Прочерк означает, что данных пока нет.\n",
                         "\n\n100% CPU is one logical core. Thread CPU covers the audio worker. RAM is the process working set. A dash means no reading yet.\n");
}

String CableTools::recommendations (const CableEngine::Reading& r)
{
    if (r.state != CableEngine::State::ready) return {};
    const auto& d = r.stats;
    String text;
    if (r.listenFailed)
        text << label ("Не удалось включить прослушивание. Выбери доступные наушники или колонки.\n",
                       "Listen failed. Select available headphones or speakers.\n");
    if (r.cable.requireEffects && r.playback && r.recording && ! r.cable.mix.muted && ! d.native && ! d.processed && ! d.profileStatus)
        text << label ("Звук заблокирован правилом «Без VST». Проверь питание цепочки и загрузку эффектов.\n",
                       "The no-VST rule is silencing audio. Check chain power and plug-in loading.\n");
    if (d.processed && d.load >= 80)
        text << label ("VST занимает почти всё время блока. Отключай тяжёлые эффекты по одному и сравни нагрузку.\n",
                       "VST uses most of each block. Bypass heavy effects one by one and compare the load.\n");
    if (d.late || d.busy)
        text << (r.cable.bufferMs < 40
            ? label ("Были опоздания VST. Если слышны обрывы, увеличь буфер на один шаг и проверь снова.\n",
                     "VST fell behind. If audio drops out, raise the buffer one step and check again.\n")
            : label ("Были опоздания VST. Снизь нагрузку на процессор и проверь цепочку.\n",
                     "VST fell behind. Reduce CPU load and check the chain.\n"));
    if (d.clipped)
        text << label ("Была перегрузка сигнала. Уменьши усиление кабеля или выходной уровень эффектов.\n",
                       "Clipping detected. Lower cable gain or the effects output level.\n");
    if (d.repeats)
        text << label ("Совпали фрагменты входа. Сравни с исходной записью и проверь пропуски в журнале.\n",
                       "Matching input fragments. Compare the source recording and check Events for missed ticks.\n");
    if (r.cable.autoClock && ! d.tracking && d.ageMs >= 60000 && r.listening == 1)
        text << label ("Нет данных для синхронизации. Проверь выход прослушивания. Пока действует ручная коррекция.\n",
                       "Clock data unavailable. Check the Listen output. Manual correction is active.\n");
    return text;
}

String CableTools::describeCables (bool details) const
{
    const auto* selected = current();
    String text;
    const auto timing = app.virtualTiming();
    if (app.needsCables() && timing.priorityFailed)
        text << label ("Не удалось задать приоритет. Проверь настройки движка и службу MMCSS.\n",
                       "Priority request failed. Check engine settings and the MMCSS service.\n");
    if (app.needsCables() && timing.skipped)
        text << label ("Были пропуски таймера. Если счётчик растёт, снизь нагрузку и проверь пресет движка.\n",
                       "Missed timer ticks. If the count keeps rising, reduce CPU load and check the engine preset.\n");
    for (const auto& c : app.virtualCables())
    {
        if (selected && &c != selected) continue;
        text << c.name << "    ";
        const auto* r = app.cableReading (c);
        if (! r)
        {
            text << (c.enabled ? label ("Ожидание движка. Проверь «Компоненты».", "Waiting for the engine. Check Components.")
                               : label ("Отключён. Включи кабель кнопкой питания.", "Disabled. Use the power button to enable the cable.")) << "\n\n";
            continue;
        }
        const auto& d = r->stats;
        text << (r->state == CableEngine::State::failed ? label ("Ошибка. Проверь «Компоненты».", "Failed. Check Components.")
            : CableEngine::isDefault (r->state) ? label ("Защита от петли. Выбери обычное устройство по умолчанию в Windows.", "Feedback protection. Choose a physical default device in Windows.")
            : r->state == CableEngine::State::blocked ? label ("Передача приостановлена для проверки устройств.", "Transfer paused for device checks.")
            : r->state != CableEngine::State::ready ? label ("Ожидание", "Waiting")
            : c.mix.muted ? label ("Заглушён. Нажми «Включить звук» в списке кабелей.", "Muted. Click Unmute in the cable list.")
            : ! r->playback ? label ("Нет источника. Запусти звук или назначь приложение.", "No source. Play audio or assign an app.")
            : ! r->recording ? label ("Нет получателя. Включи прослушивание или открой кабель для записи.", "No receiver. Enable Listen or open this cable for recording.")
            : d.native ? "Windows APO" : d.processed ? label ("VST в кабеле", "In-cable VST")
            : c.requireEffects ? label ("Нет VST · тишина", "No VST · silence") : label ("Без VST", "No VST")) << "\n";
        if (measurements.containsKey (c.id))
            text << label ("Последний замер: ", "Last measurement: ") << measurements[c.id] << "\n";
        text << recommendations (*r);
        if (c.isolatedProfile.isNotEmpty())
        {
            text << label ("Отдельный процесс: ", "Separate process: ")
                 << (d.profileStatus == 2 ? label ("запущен, задержка ", "running, latency ") + String (1000.0 * d.latency / c.range.selected().hz, 2) + " ms"
                     : d.profileStatus < 0 ? profileFailure (d.profileStatus)
                     : d.profileStatus == 1 ? label ("загрузка", "loading") : label ("не используется", "inactive")) << "\n";
            if (r->retrySeconds)
                text << label ("Повтор через ", "Retry in ") << r->retrySeconds << label (" с", " s")
                     << " (" << r->profileAttempts + 1 << "/3)\n";
            else if (d.profileStatus < 0)
                text << label ("Проверь профиль и нажми «Повторить запуск».\n", "Check the profile and click Retry profile.\n");
            if (r->profileRecoveries || (details && r->lastProfileError))
                text << label ("Автовосстановлений: ", "Automatic recoveries: ") << r->profileRecoveries
                     << label ("    Последняя ошибка: ", "    Last error: ") << profileFailure (r->lastProfileError) << "\n";
        }
        if (! details)
        {
            text << "\n";
            continue;
        }
        const auto format = c.range.selected();
        text << format.hz << " Hz / " << format.bits << " bit / " << format.count << " ch"
             << label ("    Расчётный буфер VST: ", "    Estimated VST buffering: ")
             << (d.vst ? String (2000.0 * format.framesPerBlock (static_cast<unsigned> (c.bufferMs)) / format.hz, 2) + " ms"
                       : label ("не используется", "inactive")) << "\n"
             << label ("Кабель: ", "Cable: ") << d.ageMs / 1000 << " s    "
             << label ("Обработчик: ", "Processor: ") << (d.hostMs ? String (d.hostMs / 1000) + " s" : String::fromUTF8 ("—"))
             << "    " << (d.tracking ? label ("Синхронизация", "Tracked") : label ("Вручную", "Manual")) << ": " << d.correction << " ppm\n";
        if (d.processed)
            text << label ("Время блока VST: среднее ", "VST block time: average ") << String (d.load, 1)
                 << label ("%   максимум ", "%   maximum ") << String (d.maxLoad, 1) << "%\n";
        for (const auto& route : app.directRoutes().all())
            if (const auto* ep = app.endpoints().find (route->liveDevice().id, EndpointDirection::render);
                ep && ep->sarId.equalsIgnoreCase ("VstcOut" + c.id) && route->metrics().isNotEmpty())
                text << route->metrics() << "\n";
        text << label ("Смена потоков: ", "Stream changes: ") << d.breaks
            << label ("    Очередь занята: ", "    Busy queue: ") << d.busy
            << label ("    Нет ответа вовремя: ", "    Late replies: ") << d.late << "\n";
        text << label ("Возможные повторы входа (~10 мс): ", "Possible input repeats (~10 ms): ") << d.repeats << "\n";
        if (c.range.selected().count > 2)
            for (const auto& ep : app.endpoints().endpoints())
                if (ep.sarId.equalsIgnoreCase ("VstcOut" + c.id) || ep.sarId.equalsIgnoreCase ("VstcIn" + c.id))
                    text << (ep.direction == EndpointDirection::render ? label ("Маска воспроизведения: ", "Playback mask: ")
                                                                      : label ("Маска записи: ", "Recording mask: "))
                         << (ep.speakerMask ? "0x" + String::toHexString (static_cast<int> (ep.speakerMask))
                                            : label ("не задана", "unspecified")) << "\n";
        text << label ("Кадров с перегрузкой: ", "Clipped frames: ") << d.clipped << "\n";
        text << "\n";
    }
    if (text.isEmpty()) text = label ("Нет кабелей", "No cables");
    return text;
}

File CableTools::logFile() const { return app.paths().root.getChildFile ("cables.log.txt"); }

String CableTools::diagnosticReport() const
{
    const auto timing = app.virtualTiming();
    const auto options = app.cableOptions();
    String text;
    text << "VST Connector " VSTC_RELEASE "   " << juce::Time::getCurrentTime().toISO8601 (true) << "\n";
    if (! app.simulatesCables())
        text << "SAR: " << CableEngine::driverVersion() << "   APO: " << app.directRoutes().apoBuild()
             << "\nService: " << cableService::build() << "\nApp: " << cableService::applicationBuild() << "\n";
    text << "PID=" << timing.servicePid << " uptime_ms=" << timing.uptimeMs << " startup_ms=" << timing.startupMs
         << " recoveries=" << timing.recoveries << "\ninterval_ms=" << options.interval << " workers=" << timing.workers
         << " timer_us_requested=" << options.timerUs << " timer_ok=" << static_cast<int> (timing.timerRequested)
         << " priority=" << options.priority << " priority_failed=" << static_cast<int> (timing.priorityFailed)
         << "\nskipped=" << timing.skipped << " catchups=" << timing.catchUps << " longest_us=" << timing.longestUs
         << " work_us=" << timing.workUs << "\n\n" << describeCables (true)
         << "CPU / RAM (100% = 1 logical CPU)\n" << processorReport() << "\n" << label ("История", "History") << "\n";
    const auto* selected = current();
    const auto log = logFile();
    for (const auto& file : { log.getSiblingFile ("cables.log.old.txt"), log })
        if (file.getSize() > 0 && file.getSize() <= 1024 * 1024)
            for (const auto& line : StringArray::fromLines (file.loadFileAsString()))
                if (! line.isEmpty() && (! selected || line.contains ("  " + selected->name + ": ") || line.contains ("  SAR skipped: ")))
                    text << line << "\n";
    return text;
}

void CableTools::readJournal()
{
    logSize = logFile().getSize();
    const auto lines = StringArray::fromLines (logFile().loadFileAsString());
    report.clear();
    const auto* c = current();
    int displayed = 0;
    for (int i = lines.size(); --i >= 0 && displayed < 500;)
    {
        const auto& line = lines[i];
        if (line.isEmpty() || (c && ! line.contains ("  " + c->name + ": ") && ! line.contains ("  SAR skipped: "))) continue;
        const auto error = line.contains ("failed");
        const auto warning = line.contains ("blocked") || line.contains ("skipped:") || line.contains ("default ")
            || line.contains ("queue busy") || line.contains ("late reply") || line.contains ("possible repeat=");
        if (! error && (filter.getSelectedId() == 3 || (! warning && filter.getSelectedId() == 2))) continue;
        report.setColour (juce::TextEditor::textColourId, error ? theme::danger : warning ? theme::warning : theme::text);
        const auto stamp = line.upToFirstOccurrenceOf ("  ", false, false);
        const auto eventTime = stamp.length() >= 19 && stamp[10] == 'T' ? stamp.substring (0, 19).replaceCharacter ('T', ' ') : stamp;
        report.insertTextAtCaret (eventTime + "    " + eventDescription (line) + "\n");
        ++displayed;
    }
    report.setColour (juce::TextEditor::textColourId, theme::text);
    if (! displayed) report.setText (label ("Нет событий", "No events"), false);
    report.setCaretPosition (0);
}

void CableTools::readApps()
{
    const bool capture = filter.getSelectedId() == 2;
    const auto live = app.simulatesCables() ? std::make_optional (appOutputs::Sessions {}) : appOutputs::list (capture);
    sessions = live.value_or (appOutputs::Sessions {});
    for (const auto& binding : app.cableBindings())
        if (binding.capture == capture && std::ranges::none_of (sessions, [&] (const auto& s) { return s.path.equalsIgnoreCase (binding.path); }))
        {
            auto& entry = sessions.emplace_back();
            entry.path = binding.path;
            entry.capture = capture;
        }
    process.clear (quiet);
    process.setTextWhenNothingSelected (label ("Выбери программу", "Select an app"));
    String text;
    if (! live) text << label ("Не удалось получить аудиосеансы Windows\n", "Could not read Windows sessions\n");
    int i = 0;
    for (const auto& session : sessions)
    {
        const auto name = File (session.path).getFileName();
        process.addItem (name + String::fromUTF8 ("   ·   ") + session.path, ++i);
        const auto& bindings = app.cableBindings();
        const auto binding = std::ranges::find_if (bindings, [&] (const auto& b) { return b.capture == capture && b.path.equalsIgnoreCase (session.path); });
        const auto& items = app.virtualCables();
        const auto target = std::ranges::find (items, binding == bindings.end() ? session.cableId : binding->id, &VirtualCable::id);
        StringArray active;
        for (const auto& id : session.activeDevices)
            if (const auto* ep = app.endpoints().find (id, capture ? EndpointDirection::capture : EndpointDirection::render))
                active.addIfNotAlreadyThere (ep->name);
        text << name;
        if (target != items.end())
        {
            text << String::fromUTF8 ("  →  ") << target->name;
            if (! session.activeDevices.isEmpty() && ! session.activeCables.contains (target->id, true))
                text << label ("   ⚠  в обход кабеля", "   ⚠  bypassing cable");
        }
        text << String::fromUTF8 ("    ·    ") << (! session.pid ? label ("Закрыто", "Offline")
            : active.isEmpty() ? label ("Нет сигнала", "Idle") : active.joinIntoString (", ")) << "\n";
    }
    report.setText (text.isEmpty() ? label ("Запусти звук в приложении и нажми «Обновить» или добавь его EXE.", "Play audio in the app and click Refresh, or add its EXE.") : text, false);
    updateRoutingActions();
}

void CableTools::updateRoutingActions()
{
    const auto* c = current();
    const auto pos = static_cast<size_t> (process.getSelectedId() - 1);
    const auto* s = pos < sessions.size() ? &sessions[pos] : nullptr;
    actions[1].setEnabled (c && c->enabled && s);
    actions[2].setEnabled (c && c->enabled);
    actions[3].setEnabled (c && s && (s->cableId == c->id || std::ranges::any_of (app.cableBindings(), [&] (const auto& b)
        { return b.id == c->id && b.capture == s->capture && b.path.equalsIgnoreCase (s->path); })));
}

void CableTools::finish (bool ok)
{
    message.setColour (juce::Label::textColourId, ok ? theme::accent : theme::danger);
    message.setText (ok ? label ("Готово", "Done") : label ("Не удалось выполнить действие. Проверь выбор и доступ к файлам.",
        "Could not complete the action. Check the selection and file access."), quiet);
}

void CableTools::route (appOutputs::Session session, bool reset)
{
    const auto* c = current();
    if (! c) return;
    if (reset && (! c->enabled || session.cableId != c->id))
    {
        if (std::ranges::none_of (app.cableBindings(), [&] (const auto& b)
            { return b.id == c->id && b.capture == session.capture && b.path.equalsIgnoreCase (session.path); }))
            return finish (false);
        session.pid = 0; // Forget this binding without clearing a different Windows device.
    }
    finish (app.routeApplication (session, *c, reset));
    readApps();
}

void CableTools::save (CableStore::List list)
{
    const auto result = app.saveCables (std::move (list));
    if (result.wasOk())
        for (const auto& c : app.virtualCables())
            if (! ids.contains (c.id))
            {
                ids.add (c.id);
                cable.addItem (c.name, ids.size() + 1);
            }
    finish (result.wasOk());
}

void CableTools::action (int i)
{
    if (maintaining) return;
    if (page == service && (! i || component == 3 || ! actions[i].isEnabled())) return componentAction (i);
    if (page == status && (i == 2 || i == 3))
    {
        confirm = -1;
        if (i == 3) return chooseFile (i);
        if (resources.getToggleState()) resources.setToggleState (false, quiet);
        else detailed = ! detailed;
        return show (status);
    }
    if (restore && i != 5)
        show (storage);
    if (page == storage && i == 5 && restore)
    {
        if (app.simulatesCables() || ! app.directRoutes().stopBackground()) return finish (false);
        app.restoreOnExit = std::move (restore);
        juce::JUCEApplicationBase::quit();
        return;
    }
    if (page == status && i == 1)
    {
        const auto* c = current();
        const auto* r = c ? app.cableReading (*c) : nullptr;
        if (r && r->stats.profileStatus < 0)
        {
            app.retryCableProfile (c->id);
            actions[1].setEnabled (false);
            confirm = -1;
            message.setText ({}, quiet);
        }
        return;
    }
    if (page == status || page == service || (page == storage && i == 1) || (page == journal && i == 2))
    {
        if (confirm != i)
        {
            confirm = i;
            message.setColour (juce::Label::textColourId, theme::warning);
            message.setText (page == status && i == 4 ? label ("Убавь громкость. Другие могут услышать 3 сигнала. Нажми ещё раз для замера.",
                                                                 "Lower volume. Others may hear 3 signals. Click again to measure.")
                : page == status ? label ("Убавь громкость. Нажми ещё раз для звуковой проверки (440 Гц, ⅓ с).",
                                                     "Lower the volume. Click again to play the test tone (440 Hz, ⅓ s).")
                : label ("Для подтверждения нажми ещё раз: ", "Click again to confirm: ") + actions[i].getButtonText(), quiet);
            return;
        }
        confirm = -1;
    }
    if (page == status)
    {
        const auto* c = current();
        if (! c || app.simulatesCables()) return;
        const auto* r = app.cableReading (*c);
        const bool measure = i == 4;
        if (! canProbe (*c, r, measure))
        {
            message.setText (measure ? label ("Нужен готовый кабель без заглушения.", "Select a ready, unmuted cable.")
                                     : label ("Нужен готовый кабель без заглушения и воспроизведения.", "Select a ready, unmuted cable with no playback."), quiet);
            return;
        }
        maintaining = true;
        setEnabled (false);
        message.setText (measure ? label ("Измеряю задержку…", "Measuring latency…") : String(), quiet);
        juce::Thread::launch ([self = SafePointer<CableTools> (this), selected = *c, measure]
        {
            const auto ms = measure ? CableEngine::measureLatency (selected) : -1.0;
            const auto sent = measure ? ms > 0 : CableEngine::testTone (selected);
            juce::MessageManager::callAsync ([self, sent, measure, ms, id = selected.id]
            {
                if (! self) return;
                self->maintaining = false;
                self->setEnabled (true);
                self->finish (sent);
                if (measure)
                {
                    self->measurements.remove (juce::StringRef (id));
                    const auto result = sent
                        ? String (ms, 1) + label (" мс · отправка → запись Windows, медиана 3 сигналов", " ms · submit → Windows capture, median of 3 signals")
                        : ms == 0 ? label ("Фон или эффекты могли помешать замеру. Убавь звук в приложении и повтори.",
                                           "Playback or effects may have masked the signals. Lower app volume and retry.")
                                  : label ("Замер прерван. Проверь доступ к записи и доступность устройств кабеля.",
                                           "Measurement interrupted. Check recording access and cable devices.");
                    if (sent) self->measurements.set (id, result);
                    self->message.setText (result, quiet);
                    self->report.setHighlightedRegion ({});
                    self->updateReport();
                    return;
                }
                if (sent)
                    self->message.setText (label ("Сигнал отправлен. Проверь индикаторы и звук у получателя.",
                                                  "Tone sent. Check the meters and audio at the receiver."), quiet);
            });
        });
        return;
    }
    if (page == journal)
    {
        if (i == 3)
        {
            auto options = app.cableOptions();
            options.logLevel = process.getSelectedId() - 1;
            return finish (app.setCableOptions (options).wasOk());
        }
        if (i == 1) return chooseFile (i);
        if (i == 2) finish (logFile().replaceWithText ({}));
        return readJournal();
    }
    if (page == service) return componentAction (i);
    if (page == routing)
    {
        if (i == 0) return readApps();
        if (i == 2) return chooseFile (i);
        const auto pos = static_cast<size_t> (process.getSelectedId() - 1);
        if (pos >= sessions.size()) return finish (false);
        return route (sessions[pos], i == 3);
    }
    if (page == storage && i >= 2) return chooseFile (i);
    if (page == batch) return;
    if (! current()) return;
    auto list = app.virtualCables();
    auto& c = list.at (static_cast<size_t> (cable.getSelectedId() - 2));
    if (page == storage)
    {
        if (! i) addCopy (list, c);
        else
        {
            c.mix = {};
            c.bufferMs = c.ppm = 0;
            c.downmix = c.autoClock = false;
            c.isolatedProfile.clear();
            c.channels = VirtualCable().channels;
            c.matrix.reset();
        }
    }
    else if (page == matrix)
    {
        const int n = static_cast<int> (c.range.selected().count);
        if (n <= 2 || cells.size() != n * n) return;
        if (i)
        {
            useMatrix.setToggleState (true, quiet);
            grid.setEnabled (true);
            for (int j = 0; j < cells.size(); ++j)
                cells[j]->setText (i == 1 && j % (n + 1) == 0 ? "100" : "0", false);
            return;
        }
        c.matrix.reset();
        if (useMatrix.getToggleState())
        {
            auto& weights = c.matrix.emplace();
            for (int j = 0; j < cells.size(); ++j)
            {
                const auto t = cells[j]->getText();
                const auto value = t.getIntValue();
                if (String (value) != t || value < -100 || value > 100)
                {
                    cells[j]->grabKeyboardFocus();
                    return message.setText (label ("Введи целое число от −100 до 100.", "Enter a whole number from −100 to 100."), quiet);
                }
                weights[j / n][j % n] = value;
            }
        }
    }
    else if (page == channels)
    {
        const auto profile = filter.getSelectedId() == 2 ? profileIds[process.getSelectedId() - 1] : String();
        if (filter.getSelectedId() == 2 && profile.isEmpty()) return;
        if (profile != c.isolatedProfile && profile.isNotEmpty())
        {
            if (! app.simulatesCables() && ! cableService::installed()) return finish (false);
            for (const auto& route : app.directRoutes().all())
                if (const auto* ep = app.endpoints().find (route->liveDevice().id, EndpointDirection::render);
                    ep && ep->sarId.equalsIgnoreCase ("VstcOut" + c.id) && route->isEnabled() && route->chain().size())
                {
                    message.setText (label ("Сначала отключи цепочку «Без кабеля» для этого выхода.", "Disable the cable-free chain for this output first."), quiet);
                    return;
                }
        }
        c.isolatedProfile = profile;
        c.requireEffects = requireVst.getToggleState();
        if (c.range.selected().count == 2)
            c.mix.mode = stereoMode.getSelectedId() - 1;
        for (unsigned n = 0; ! c.matrix && c.range.selected().count > 2 && n < c.range.selected().count; ++n)
            if (i) source[n].setSelectedId (static_cast<int> (n + 2), quiet);
            else c.channels[n] = source[n].getSelectedId() - 1;
        if (i) return;
        c.downmix = downmix.getToggleState();
        c.ppm = juce::roundToInt (correction.getValue());
    }
    save (std::move (list));
}

void CableTools::chooseFile (int i)
{
    const auto open = page == routing || (page == storage && (i == 3 || i == 5));
    const auto ext = page == routing ? "*.exe" : page == journal || page == status ? "*.txt" : i >= 4 ? "*.zip" : "*.json";
    chooser = std::make_unique<juce::FileChooser> (actions[i].getButtonText(), File(), ext);
    using Flags = juce::FileBrowserComponent;
    chooser->launchAsync (Flags::canSelectFiles | (open ? Flags::openMode : Flags::saveMode | Flags::warnAboutOverwriting),
        [self = SafePointer<CableTools> (this), i, original = page] (const juce::FileChooser& dialog)
        {
            const auto file = dialog.getResult();
            if (self && self->page == original && file != File()) self->useFile (i, file);
        });
}

void CableTools::useFile (int i, const File& file)
{
    if (page == routing)
    {
        if (! file.hasFileExtension ("exe") || ! file.existsAsFile()) return finish (false);
        appOutputs::Session s;
        s.capture = filter.getSelectedId() == 2;
        s.path = file.getFullPathName();
        for (const auto& session : sessions)
            if (s.path.equalsIgnoreCase (session.path)) return route (session, false);
        return route (s, false);
    }
    if (page == storage && i == 3)
    {
        CableStore::List imported;
        if (file.getSize() > 512 * 1024 || CableStore::decode (file.loadFileAsString(), imported, nullptr) != CableStore::Status::loaded
            || imported.empty() || imported.size() + app.virtualCables().size() > CableStore::limit)
            return finish (false);
        auto list = app.virtualCables();
        for (auto& c : imported) addCopy (list, c);
        return save (std::move (list));
    }
    if (page == storage && i == 5)
    {
        restore = ConfigArchive::read (file);
        if (! restore)
        {
            finish (false);
            message.setText (label ("Архив повреждён или содержит неподдерживаемые файлы.", "Damaged archive or unsupported files."), quiet);
            return;
        }
        report.setText (file.getFileName() + "\n\n" + label ("Профилей: ", "Profiles: ") + String (restore->profileCount)
            + label ("\n\nВосстанавливай только свою копию: программа загрузит сохранённые плагины и привязки устройств. Файлы из ZIP заменят одноимённые. Остальные профили останутся.\n\nПеред заменой программа сохранит текущие файлы в restore-backups и перезапустится. Звук ненадолго прервётся.",
                     "\n\nOnly restore trusted backups. Saved plug-ins and device bindings will load. Matching files will be replaced; other profiles will remain.\n\nThe app saves a safety copy in restore-backups and restarts. Audio will stop briefly."), false);
        actions[5].setButtonText (label ("Восстановить", "Restore now"));
        message.setText (label ("Для отмены закрой окно или выбери другую вкладку.", "Close this window or switch tabs to cancel."), quiet);
        return;
    }
    if (file.isAChildOf (app.paths().root)) return finish (false);
    if (page == status) return finish (file.replaceWithText (diagnosticReport()));
    if (page == journal) return finish (file.replaceWithText (report.getText()));
    if (i == 4) return finish (ConfigArchive::save (app.paths(), file));
    finish (file.replaceWithText (CableStore::encode (app.virtualCables(), app.cableOptions())));
}
