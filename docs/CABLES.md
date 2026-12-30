# Виртуальный кабель

[English](#english)

Чтобы передать звук приложения в OBS или голосовой чат, создай кабель. Приложение отправит звук на устройство воспроизведения, а в OBS или чате можно будет выбрать одноимённое устройство записи. Для обработки звука только в наушниках попробуй SFX на вкладке **Без кабеля**.

![Кабели Discord, Browser и Music. Справа — настройки Discord](screenshots/0.6.1/virtual-aligned-ru.png)

1. Открой **Через кабель → Виртуальный кабель**. Для возврата нажми **← К обработке** или `Esc`. Если SAR отсутствует, установи подписанный драйвер через панель движка. При создании первого кабеля Windows может запросить разрешение на установку службы.
2. Нажми **+ Добавить кабель**. Введи уникальное имя, например Browser. Выбери формат Windows и выход для прослушивания. По умолчанию кабель включится сразу, а звук пойдёт на стандартный выход Windows. Чтобы только сохранить настройки, сними флажок **Включить кабель после создания**. Нажми **Создать кабель**.
3. Запусти звук в приложении и выбери его в строке кабеля. Выбор действует сразу. **×** возвращает стандартный выход и удаляет сохранённую привязку. Для выключенного приложения или устройства записи открой **Инструменты → Приложения**.
4. Открой **Инструменты → Каналы**, чтобы поменять местами левый и правый каналы или свести стерео в моно. Для эффектов с вкладки **Без кабеля** оставь **Обычный режим**. Если плагин часто зависает, отключи цепочку этого выхода на вкладке **Без кабеля**, выбери **Профиль в отдельном процессе**, затем сохранённый набор эффектов и нажми **Применить**.
5. При сбое VST по умолчанию передаётся исходный звук. Если его нельзя передавать, открой **Инструменты → Каналы**, включи **Заглушать без обработки VST** и нажми **Применить**. Проверь результат до начала трансляции.

**Индикаторы уровня.** Если прослушивание выключено и ни одна программа не записывает звук с кабеля, шкала в списке и индикаторы L/R показывают входной сигнал до обработки. Так можно проверить, отправляет ли приложение звук в кабель. Чтобы услышать его, включи прослушивание и выбери выход. Когда Windows или программа читает кабель, индикаторы показывают уровень на выходе кабеля.

Выбери кабель и нажми **Заглушить** рядом с параметрами звука Windows или `Ctrl+M`. На выходе выбранного кабеля будет тишина. Нажми **Вернуть звук** или снова `Ctrl+M`.

В **Настройках кабеля** изменения действуют сразу. В списке **Выход** пункт **Как в свойствах Windows** сохраняет текущий выбор в свойствах устройства записи. **По умолчанию в Windows** переключает прослушивание на основной выход и следует за его изменениями. Можно также выбрать конкретное устройство. Колесо над ползунком меняет значение на один шаг, над свободным местом прокручивает колонку.

В **Диагностике** проверь фактический путь звука. «Ожидает» может означать, что приложение ещё не воспроизводит звук или никто не открыл запись. Смена потока при паузе не доказывает потерю звука. Для поиска ошибок смотри также журнал и счётчики опозданий. Звуковая проверка посылает короткий тон в выбранный кабель. Его могут услышать получатели.

**Буфер VST.** «Авто» выделяет около 10 мс на два блока обработки. Если слышны щелчки, попробуй 20 мс. Когда выключаешь обработку кнопкой питания устройства на вкладке «Без кабеля», кабель пропускает этот буфер. Если включено заглушение без VST, вместо исходного звука будет тишина. Буферы Windows остаются.

**Синхронизация.** Если при прослушивании через Windows звук со временем всё сильнее отстаёт, попробуй включить эту галочку. Кабель подстраивает скорость под устройство прослушивания. До первого замера (около 20 секунд) и при отсутствии точных данных действует ручная коррекция.

**Инструменты → Каналы → Ручная коррекция.** Выбери кабель вверху справа. Оставь 0 ppm, если не измерял расхождение скоростей. Двойной щелчок по ползунку возвращает 0. Нажми «Применить», чтобы сохранить значение для выбранного кабеля.

**Инструменты → Диагностика.** Выбери кабель, чтобы увидеть причину тишины. «Подробнее» показывает нагрузку VST, буфер и счётчики. «Сохранить отчёт…» собирает показатели и историю из двух последних файлов журнала в один TXT. Проверь имена кабелей и приложений перед отправкой. При записи всех событий показатели сохраняются примерно раз в минуту. Счётчик возможных повторов отмечает, когда меняющийся фрагмент входного звука длиной около 10 мс точно совпал с предыдущим. Совпадение может быть частью записи.

Если отдельный процесс профиля завис, аварийно завершился или не запустился, программа повторит запуск до трёх раз: через 2, 5 и 30 секунд после очередного сбоя. Минуты исправной работы достаточно, чтобы снова стали доступны все три попытки. При проблеме с файлом профиля, плагином или его настройками исправь указанную причину и нажми «Повторить запуск». Во время восстановления действует выбранное правило заглушения без VST.

**Диагностика → Задержка…** Выбери один готовый кабель без заглушения. Приложения могут продолжать воспроизведение. Убавь громкость и предупреди получателей: к звуку добавятся три коротких сигнала. Нажми «Задержка…» ещё раз для подтверждения. Кнопка «Тестовый сигнал…» доступна только без активного воспроизведения.

Результат — медиана времени от отправки сигнала на устройство воспроизведения до получения пакета с его началом на устройстве записи. В замер входят буферы Windows и действующая обработка, путь от записи до наушников исключён. Результат доступен до закрытия «Инструментов» и входит в отчёт. Если фон или эффекты мешают распознать сигналы либо замеры сильно расходятся, программа уберёт прежний результат. Убавь громкость в приложении-источнике и повтори замер. Если это не помогло, проверь шумоподавление и маршрутизацию первого канала.

**Диагностика → CPU / RAM.** Выбери «Все кабели», чтобы увидеть и физические устройства. 100% CPU соответствует одному логическому ядру. У обычных цепочек показана нагрузка их аудиопотоков, память общего процесса указана один раз. У отдельного процесса профиля свои CPU и RAM. RAM — рабочий набор процесса в МиБ. Прочерк означает, что измерение пока недоступно. Нагрузка VST в подробностях кабеля показывает долю времени блока, занятую обработкой.

Подсказки появляются автоматически. При опозданиях, перегрузке или пропусках посмотри, растёт ли счётчик. Меняй по одной настройке и проверяй результат. Программа сама настройки не меняет.

**Инструменты → Журнал.** Слева выбери, какие записи показать. Справа выбери, какие события записывать дальше, и нажми «Применить». Для поиска редкого сбоя включи «Записывать все события». Кнопка «Сохранить…» сохранит только показанные записи. Пропуски таймера относятся ко всему движку и видны при выборе любого кабеля.

**Инструменты → Компоненты.** Выбери службу, драйвер SAR или Windows APO. Перед обслуживанием службы отключи кабели. Перед удалением SAR также удали службу и проверь, нужен ли драйвер другим программам. Удаление APO затрагивает устройства всех пользователей. Перед подтверждением проверь список устройств.

**Инструменты → Группа.** Отметь кабели слева. Справа выбери, что изменить: звук, громкость, баланс или поведение при недоступности VST. Например, выбери «Громкость» и поставь −6 дБ. В строках появятся текущее и новое значения, например `0 дБ → −6 дБ`. Если значение уже подходит, стрелки не будет. Нажми «Применить…», проверь число изменений и нажми «Подтвердить» или «Отмена». Баланс доступен только для стерео. Выключенные кабели сохранят настройки и останутся выключенными.

**Инструменты → Матрица.** Для 6 и 8 каналов каждая строка задаёт выход, каждый столбец — вход. 100 % передаёт сигнал без изменения, 0 % исключает его, −100 % меняет полярность. Для суммы двух входов начни с 50 % каждого, чтобы избежать перегрузки. Проверь порядок каналов в Windows и поддержку плагинами. При сведении в стерео звук идёт только на выходы 1 и 2, без LFE.

**Инструменты → Копии → Из ZIP…** Выбирай только собственный архив: он может содержать настройки загрузки плагинов. После подтверждения программа сохранит текущие файлы в `restore-backups`, заменит одноимённые файлы и перезапустится. Звук ненадолго прервётся. Профили, которых нет в архиве, останутся на месте. Сами плагины в копию не входят.

Служба сохраняет устройства при закрытии окна. Для передачи звука требуется вход владельца в Windows и проверка назначений. Перед обслуживанием службы отключи кабели. Экспорт JSON подходит для переноса настроек кабелей; импорт создаёт отключённые копии. Архив ZIP содержит также профили и локальные пути. Храни его в закрытой папке.

## English

Use **Virtual cable** to send an app's sound to OBS or voice chat. The app plays to one end of the cable. Select the recording device with the same name in OBS or your chat app. If you only need effects in your headphones, try SFX on the **Cable-free** tab.

![Discord, Browser and Music cables with monitoring settings for Discord](screenshots/0.6.1/virtual-aligned-en.png)

1. Open **Via cable → Virtual cable**. Use **← Back to effects** or `Esc` to return. If needed, install the signed SAR driver from the engine panel. Windows may ask for permission to install the service when you create the first cable.
2. Click **+ Add cable**. Enter a unique name such as Browser, choose the Windows format and select where to listen. By default the cable starts immediately, with monitoring on the Windows default output. Clear **Enable cable after creation** to save the settings for later. Click **Create cable**.
3. Play sound in an app and select it in the cable row. Selection takes effect immediately. **×** returns it to the default output and removes its saved assignment. Use **Tools → Applications** for recording or an offline executable.
4. Open **Tools → Channels** to swap left and right or mix stereo to mono. Keep **Standard** for effects on the **Cable-free** tab. If a plugin often hangs, disable that output's chain on **Cable-free**, choose **Profile in a separate process**, select a saved profile and click **Apply**.
5. When VST processing fails, the cable normally passes the original signal. If the original signal must stay private, open **Tools → Channels**, enable **Mute without VST processing** and click **Apply**. Verify it before broadcasting.

**Level meters.** When listening is off and no app is recording from the cable, the list meter and L/R meters show the input before processing. Use them to check whether an app is sending audio to the cable. To hear it, enable listening and select an output. When Windows or an app reads the cable, the meters show the cable's output level.

Select a cable and click **Mute** next to Windows sound settings or press `Ctrl+M`. Only the selected cable's output goes silent. Click **Unmute** or press `Ctrl+M` again to restore sound.

Changes in **Cable settings** take effect immediately. Under **Listen on**, **Keep Windows preference** leaves the output set in the recording device properties unchanged. **Windows default** switches monitoring to the default playback device and follows changes to it. You can also choose a specific device. The wheel changes a slider by one step or scrolls the column over empty space.

Check the signal path in **Diagnostics**. Waiting can mean the app is idle or no one has opened the recording device. A stream change alone does not establish audio loss. Check the log and late replies too. The test tone can reach anyone listening to the cable.

**VST buffer.** Auto allows about 10 ms for two processing blocks. Try 20 ms if you hear clicks. Turning off processing with the device power button on the cable-free tab skips this buffer. If mute without VST is enabled, you will hear silence instead of the original audio. Windows buffering still applies.

**Clock sync.** If the sound gradually falls further behind while listening through Windows, try enabling this option. It matches the cable's pace to the listening device. Clock trim applies during the first measurement (about 20 seconds) and whenever a reliable reading is unavailable.

**Tools → Channels → Manual clock trim.** Choose the cable at the top right. Leave the slider at 0 ppm unless you measured clock drift. Double-click the slider to reset it to 0. Click Apply to save the value for the selected cable.

**Tools → Diagnostics.** Select a cable to check why it is silent. **Details** shows VST load, buffering and counters. **Save report…** combines readings and history from the two most recent log files into one TXT file. Review cable and application names before sharing. Logging all events includes a snapshot about once a minute. A possible repeat means roughly 10 ms of varying input matched the preceding fragment exactly. The source recording itself may contain the repeat.

If a separate profile process hangs, crashes or fails to start, it retries up to three times, waiting 2, 5 and 30 seconds after successive failures. One healthy minute restores the retry budget. For profile, plug-in or settings errors, fix the reported issue and click **Retry profile**. The cable’s mute-without-VST setting applies during recovery.

**Diagnostics → Latency…** Select one ready, unmuted cable. You can leave playback running. Lower the volume and warn listeners: three short signals will mix with the audio. Click **Latency…** again to confirm. **Test tone…** still requires an idle playback device.

The result is the median time from submitting a signal to the playback device to receiving the packet containing its onset at the recording device. This includes Windows buffering and active processing. Playback from the recording device to headphones is outside the measurement. The result is available until you close Tools and is included in the report. If playback or effects mask the signals or the readings vary too much, the previous result is cleared. Lower the volume in the source app and retry. If necessary, check noise suppression and first-channel routing.

**Diagnostics → CPU / RAM.** Select **All cables** to include physical devices. 100% CPU represents one logical core. Ordinary chains show audio thread CPU, with shared process memory listed once. Separate profile processes have their own CPU and RAM readings. RAM is the working set in MiB. A dash means the reading is unavailable. VST load in cable details shows the fraction of block time spent processing.

Recommendations appear automatically. For late blocks, clipping or missed ticks, check whether the counter keeps rising. Change one setting at a time and check again. Diagnostics leaves your settings unchanged.

**Tools → Events.** The left filter controls what you see. Use the right menu and **Apply** to choose which new events to record. Select **Log all events** when investigating an intermittent issue. **Save…** exports the visible entries. Missed timer ticks affect the entire engine and appear for every cable.

**Tools → Components.** Choose the cable service, SAR driver or Windows APO. Disable all cables before updating or removing the service. Before uninstalling SAR also remove the service and check whether other applications need the driver. Removing the APO affects devices belonging to all users. Review the device list before confirming.

**Tools → Batch.** Select cables on the left. On the right, choose sound, volume, balance or what to send when VST is unavailable. For example, choose **Volume** and set it to −6 dB. Each row previews the change, such as `0 dB → −6 dB`. Rows already at the target have no arrow. Click **Apply…**, check how many cables will change, then click **Confirm** or **Cancel**. Balance is available only for stereo. Disabled cables keep the new settings and stay disabled.

**Tools → Matrix.** For six or eight channels, each row is an output and each column is an input. Use 100% to pass a signal unchanged, 0% to exclude it and −100% to invert its polarity. Start with 50% per input when summing two signals to avoid overloading the output. Check speaker order and plugin support. Stereo downmix uses outputs 1 and 2 and omits LFE.

**Tools → Backups → Restore ZIP…** Use only your own archives: they can specify which plug-ins to load. After confirmation the app backs up current files in `restore-backups`, replaces matching files and restarts, briefly interrupting audio. Profiles absent from the archive stay in place. The archive excludes plug-in binaries.

The service keeps devices available when the window closes. Sound requires the owner's Windows session and successful device checks. Disable cables before service maintenance. Export JSON to transfer cable settings; imports start disabled. Keep ZIP backups private because they also contain profiles and local paths.
