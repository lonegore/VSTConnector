# VST Connector 0.6.0

[English](#english)

Теперь можно слушать браузер, плеер и голосовой чат в одних наушниках с разными эффектами. Если нужен отдельный вход записи для OBS или звонка, его можно создать на вкладке **Виртуальный кабель**.

### Что изменилось с 0.5.0

- **Звук приложений.** Открой **Без кабеля → Добавить приложение**, выбери EXE и профиль. Новая строка использует **SFX без кабеля** и следует за выходом Windows. Режим и выход сохранённых строк остаются прежними. Кнопка питания управляет обработкой всей строки.
- **Общие профили.** Можно объединить несколько EXE в одну строку или назначить один профиль разным строкам. Изменения цепочки сохраняются автоматически. Закрой редактор плагина, чтобы передать настройки остальным экземплярам. Для независимой копии нажми **Ctrl+Shift+S**.
- **Выбор маршрута.** Если выход не поддерживает SFX или нужно отдельно направить голос Discord, попробуй **Автоматически (SAR)**. Для ручной настройки доступен захват приложения через запасной выход.
- **Виртуальные кабели.** Создавай пары устройств воспроизведения и записи, назначай приложения, выбирай выход для прослушивания. Уровень входа виден даже без прослушивания и записи. Доступны отдельный процесс для эффектов, настройка каналов, групповые изменения и резервные копии.
- **Диагностика.** Проверь путь сигнала, задержку до входа записи кабеля, пропуски и нагрузку. Перед отправкой отчёта проверь имена приложений и устройств.
- **Интерфейс.** Перетаскивай строки приложений и устройств в нужном порядке. Зелёный квадрат означает, что приложение выбрано, серый — что нет. В выпадающих списках появилась плавная прокрутка.

### Задержка при прослушивании

На одном ПК с Windows 10 медиана времени до получения пакета на выходе Sony через WASAPI loopback составила **30,00 мс** напрямую без эффектов, **40,00 мс** через SFX и **90,91 мс** через автоматический SAR. В обоих режимах обработки использовалась одна цепочка VST2 и VST3 без собственной задержки. Проверили по 9 сигналов при 48 кГц, стерео. Задержка самих наушников в замер не входит. На другом оборудовании результаты могут отличаться.

### Обновление с 0.5.0

1. Сохрани профиль. В трее выбери **Остановить обработку и выйти**. Звук на время обновления прервётся.
2. Скопируй папку `%APPDATA%\VST Connector` и сохрани прежнюю версию программы. Чтобы сохранить путь автозапуска, распакуй содержимое папки из ZIP в прежнюю папку программы. Запусти `VST Connector.exe` и проверь профили, устройства и автозапуск.
3. Для работы через уже установленный кабель можно оставить прежнюю схему. Для создания кабелей понадобится подписанный драйвер SAR и служба Windows. Программа предложит установить их отдельно. Для SFX драйвер SAR не требуется.

### Перед включением SFX

Запусти VST Connector от администратора. Нужен совместимый выход с включёнными системными эффектами и общим потоком Windows 48 кГц, стерео, без RAW. Подключение подтверждается отдельно для каждого выхода и ненадолго прерывает звук всех приложений на нём. При смене выхода Windows сам плеер тоже должен следовать за Windows.

При включённой защите Protected Audio DG подключение неподписанного компонента SFX недоступно. Кнопка **Подключить SFX** эту настройку не меняет. Оставь защиту Windows включённой и попробуй режим **Автоматически (SAR)** с отдельно устанавливаемым подписанным драйвером.

До распознавания потока или при опоздании эффекта может прозвучать исходный сигнал. Перед эфиром проверь, что слышат получатели. Для обработки приложений оставь VST Connector открытым или сверни в трей.

### Известные ограничения

При выходе из предыдущей сборки наблюдался сбой аудиопроцесса с `Clear.vst3`. При длительной проверке семи пар SAR зафиксирован пропуск 144 кадров. Сохрани профиль перед выходом и проверь свою конфигурацию перед эфиром. Совместимость с другими драйверами и чистая установка на Windows 11 требуют дополнительной проверки.

[Инструкция по кабелям](CABLES-0.6.0.md) · [Проверки и ограничения](TESTING.md)

## English

Listen to your browser, music player and voice chat through the same headphones with different effects. If OBS or a call needs a separate recording input, create one on the **Virtual cable** tab.

### Changes since 0.5.0

- **Application audio.** Open **Cable-free → Add application**, choose an EXE and select a profile. New rows use **Cable-free SFX** and follow the Windows default output. Saved rows keep their mode and output. The power button controls processing for the entire row.
- **Shared profiles.** Group several EXEs in one row or select the same profile in separate rows. Chain edits save automatically. Close a plugin editor to pass its settings to the other instances. Use **Ctrl+Shift+S** for an independent copy.
- **Routing.** Try automatic SAR routing if your output lacks SFX support or you want to route Discord voice separately. Manual capture is also available with a spare output.
- **Virtual cables.** Create playback and recording pairs, assign apps and choose a monitoring output. The input meter works even when no one is monitoring or recording. Run effects in a separate process, configure channels, edit several cables together and back up your settings.
- **Diagnostics.** Check the signal path, latency to the cable's recording input, dropouts and resource usage. Review app and device names before sharing a report.
- **Interface.** Reorder app and device rows by dragging. Green squares mark selected apps and grey squares mark unselected ones. Drop-down lists now scroll smoothly.

### Playback latency

On one Windows 10 PC, median time to receive a packet from the Sony output via WASAPI loopback was **30.00 ms** for direct playback without effects, **40.00 ms** for SFX and **90.91 ms** for automatic SAR. Both processed routes used the same zero-latency VST2 and VST3 chain. Each route was tested with nine signals at 48 kHz stereo. The measurements exclude the headphones' own latency. Results will vary by system.

### Upgrading from 0.5.0

1. Save your profile. Choose **Stop all processing and exit** in the tray. Audio will pause during the update.
2. Back up `%APPDATA%\VST Connector` and keep a copy of your previous executable. To preserve the startup path, extract the contents of the folder inside the ZIP into the existing program folder. Start `VST Connector.exe` and check profiles, devices and startup settings.
3. You can continue using an existing cable. Creating virtual cables requires the signed SAR driver and a Windows service. The app offers to install them separately. SFX works without SAR.

### Before enabling SFX

Run VST Connector as administrator. Use a compatible output with system effects enabled and a shared 48 kHz stereo Windows stream without RAW mode. Connecting SFX requires confirmation for each output and briefly interrupts all apps playing through it. To follow the Windows default, the player must follow it too.

When Protected Audio DG is enabled, the unsigned SFX component cannot be connected. **Connect SFX** leaves that setting unchanged. Keep Windows protection enabled and try **Automatic (SAR)** with the separately installed, signed driver.

The original audio can pass through while the stream is being identified or if processing misses its deadline. Check what listeners hear before going live. Keep VST Connector open or minimized to the tray for application processing.

### Known limitations

An earlier build experienced an audio process crash on exit with `Clear.vst3`. A sustained test with seven SAR pairs recorded a dropout of 144 frames. Save your profile before exiting and check your setup before going live. Compatibility with other drivers and clean installation on Windows 11 need more testing.

[Virtual cable guide](CABLES-0.6.0.md#english) · [Tests and limitations](TESTING.md)
