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

После обычного запуска программа автоматически удаляет проверенные копии своего EXE с расширением `.previous` из папки установки.

Открой **Настройки → Проверить обновления**. Когда появится версия 0.6.0, нажми **Обновить и перезапустить**. Оставь настройки открытыми до перезапуска. Программа сама скачает и проверит обновление, сохранит профиль и перезапустится. Обработка звука ненадолго прервётся.

**Если обновиться через настройки не удалось**, нажми **Скачать ZIP**. Сохрани профиль и выбери в трее **Остановить обработку и выйти**. Сделай копию папки `%APPDATA%\VST Connector`, распакуй содержимое папки из ZIP в прежнюю папку программы и запусти `VST Connector.exe`.

Уже установленный кабель можно использовать как раньше. Для создания виртуальных кабелей программа отдельно предложит установить подписанный драйвер SAR и службу Windows. Для SFX драйвер SAR не нужен.

### Перед включением SFX

Запусти VST Connector от администратора. Нужен совместимый выход с общим потоком Windows 48 кГц, стерео, без RAW. При добавлении приложения можно сразу подтвердить подключение SFX. Если системные эффекты выключены, программа предложит включить их вместе с SFX. Открывать настройки Windows не нужно. Подключение ненадолго прерывает звук всех приложений на этом выходе. При смене выхода Windows сам плеер тоже должен следовать за Windows.

При включённой защите Protected Audio DG подключение неподписанного компонента SFX недоступно. Кнопка **Подключить SFX** эту настройку не меняет. Оставь защиту Windows включённой и попробуй режим **Автоматически (SAR)** с отдельно устанавливаемым подписанным драйвером.

До распознавания потока или при опоздании эффекта может прозвучать исходный сигнал. Перед эфиром проверь, что слышат получатели. Для обработки приложений оставь VST Connector открытым или сверни в трей.

[Инструкция по кабелям](CABLES-0.6.0.md) · [Тестирование](TESTING.md)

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

After a normal startup, VST Connector automatically removes verified `.previous` copies of its executable from the installation folder.

Open **Settings → Check for updates**. When version 0.6.0 appears, select **Update and restart**. Leave Settings open until the app restarts. VST Connector downloads and verifies the update, saves your profile and restarts automatically. Audio processing pauses briefly.

**If the in-app update fails**, select **Download ZIP**. Save your profile and choose **Stop all processing and exit** in the tray. Back up `%APPDATA%\VST Connector`, extract the contents of the folder inside the ZIP into your existing program folder and start `VST Connector.exe`.

You can keep using your existing cable. To create virtual cables, the app offers to install the signed SAR driver and a Windows service separately. SFX works without SAR.

### Before enabling SFX

Run VST Connector as administrator. Use a compatible output with a shared 48 kHz stereo Windows stream without RAW mode. When adding an app, you can confirm SFX setup immediately. If system effects are off, VST Connector offers to enable them in the same step without opening Windows settings. Connecting SFX briefly interrupts all apps playing through that output. To follow the Windows default, the player must follow it too.

When Protected Audio DG is enabled, the unsigned SFX component cannot be connected. **Connect SFX** leaves that setting unchanged. Keep Windows protection enabled and try **Automatic (SAR)** with the separately installed, signed driver.

The original audio can pass through while the stream is being identified or if processing misses its deadline. Check what listeners hear before going live. Keep VST Connector open or minimized to the tray for application processing.

[Virtual cable guide](CABLES-0.6.0.md#english) · [Testing](TESTING.md)
