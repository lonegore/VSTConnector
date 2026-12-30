# VST Connector — гитара через ASIO

Windows 10/11 x64. Нужны звуковая карта с 64-битным драйвером ASIO, наушники и свои 64-битные VST2/VST3. Для игры в наушниках установка APO и виртуального кабеля не требуется.

1. Распакуй ZIP в отдельную папку. Закрой FL Studio и другие программы, занявшие ASIO. Если уже запущен VST Connector, выбери в трее **Остановить обработку и выйти** (или **Выход**, если первой команды нет). Обычный выход оставляет старый процесс APO, который не умеет подмешивать гитару. Версии используют общую папку настроек `%APPDATA%\VST Connector` и общие профили. Перед тестом можно сохранить копию этой папки.
2. Убавь громкость наушников. Подключи их к карте, гитару — к инструментальному входу. Включи **INST / Hi-Z**, если есть. Отключи **Direct Monitor** или поверни ручку Mix к USB/Playback, чтобы не слышать чистую гитару поверх эффектов.
3. Запусти `VST Connector.exe`, открой **ASIO** и выбери драйвер карты. Если драйвер уже выбран, нажми кнопку обновления рядом. Проверь вход: по умолчанию выбран второй, если он доступен. Для выхода выбери пару каналов наушников, обычно **1 / 2**.
4. Начни с **48 кГц, 128 сэмплов**, если драйвер поддерживает этот режим. **Вывод в микрофон** оставь выключенным. Нажми **Сканировать**, добавь симулятор усилителя и кабинет или другой эффект. Нажми **Запустить**, сыграй несколько нот и медленно прибавь громкость. Пустая цепочка пропускает чистый сигнал.
5. Проверь оба уха, индикаторы, обход плагина и заглушение. Чтобы сохранить цепочку под отдельным именем, выбери **Профили… → Сохранить как…**. Для смены буфера нажми **Остановить**. Если слышны щелчки, попробуй 256; если всё чисто, попробуй 64. Часть карт меняет буфер только через **Панель ASIO**. При следующем запуске обнови каналы и запусти поток вручную.

**В трее.** Крестик оставляет гитару включённой. В меню значка выбери **ASIO → Заглушить** или **ASIO → Остановить**. При выходе из программы поток ASIO закрывается.

### Голос и гитара в одном микрофоне

1. На вкладке **Без кабеля APO** выбери микрофон для голоса. Если APO ещё не установлен, прочитай предупреждение перед установкой. Включи обработку этого входа. Для подмешивания достаточно пустой цепочки. Отключи прослушивание микрофона в программе и Windows.
2. Останови ASIO, выбери тот же микрофон в поле **Вывод в микрофон** и запусти ASIO. В Discord или OBS выбери этот микрофон как устройство ввода. Виртуальный кабель не нужен.
3. Проверь голос и гитару вместе. Гитара добавляется после эффектов голоса. **Все приложения, получающие звук этого входа через APO, слышат оба сигнала.** Если Discord срезает ноты, попробуй отключить его шумоподавление и автоматическую регулировку усиления.
4. Отрегулируй **Громкость гитары** во время игры. Перетащи ползунок или прокрути колесо над ним (шаг 1 дБ). Уровень гитары в микрофоне меняется сразу, от −60 до +12 дБ. Голос и звук в наушниках остаются прежними. Если слышны искажения, убавь уровень. Двойной щелчок возвращает 0 дБ. Программа запомнит значение.
5. **Заглушить** на ASIO убирает гитару и оставляет голос. Заглушение микрофона отключает весь микс в приложениях, а в наушниках гитара остаётся. Остановка обработки APO оставляет чистый микрофон. Для игры только в наушниках выбери **Выкл.**.

Драйвер карты может не давать Windows одновременно открыть её вход вместе с ASIO. В таком случае используй отдельный микрофон, например USB. Приложения, обходящие эффекты Windows, получают исходный звук.

### Уровни, задержка и диагностика

- **Вход** показывает пик до эффектов, **выход** — после них. Значение в dBFS обновляется примерно каждые 110 мс. Светлая отметка удерживает пик 400 мс. Если уровень достигает 0 dBFS, убавь усиление. Порог гейта может отличаться: плагин может усреднять сигнал или анализировать другие частоты.
- Внизу видны задержки входа и выхода по данным драйвера, задержка активных VST и их сумма. Это оценка для наушников. Фактическая задержка зависит от карты, а при передаче в микрофон добавляется задержка Windows и приложения.
- Если карта отключилась, подключи её, обнови список устройств, проверь каналы и снова нажми **Запустить**.
- При сбое открой **Диагностика ASIO → Скопировать отчёт**. Перед отправкой проверь текст и добавь модель карты и шаги для повтора. В отчёте нет аудио, путей и имён плагинов. `-1` означает отсутствие данных. `Over budget` — число блоков, обработка которых заняла больше времени, чем длится блок.

---

## Guitar through ASIO

1. Extract the archive to a separate folder. Close other ASIO hosts. Choose **Stop all processing and exit** in the old version's tray menu to close the old APO engine too. Builds share settings and profiles in `%APPDATA%\VST Connector`.
2. Turn down the headphones connected to the interface. Plug the guitar into the instrument input, select INST / Hi-Z if available and disable direct monitoring.
3. Open **ASIO**, select the x64 driver or refresh the saved driver, check mono input **2** and the headphone pair (usually **1 / 2**). Try **48 kHz / 128 samples** if supported. Leave **Send to microphone** off.
4. Scan, add your own x64 VST2/VST3 effects and press **Start**. Raise the volume slowly. Test both ears, bypass and mute. Choose **Profiles… → Save as…** to save a separate profile. Stop before changing buffers. Try 256 samples for crackles or 64 for lower latency. Some drivers require the ASIO panel.
5. Closing the window keeps ASIO running. Use **ASIO → Mute** or **ASIO → Stop** in the tray. The microphone mute is separate. Exiting the application closes the ASIO stream.
6. For voice and guitar together, enable the voice microphone under **Cable-free APO**, review the installation prompt if needed, and turn off microphone monitoring. Stop ASIO, select that recording device under **Send to microphone**, then start ASIO. Use the same input in Discord or OBS. All apps using that input through APO hear guitar mixed after the voice effects. ASIO mute leaves your voice; microphone mute silences the entire mix, keeping guitar in the headphones. Try disabling Discord noise suppression if it cuts notes. Use a separate USB microphone if the driver prevents Windows and ASIO from sharing the interface. Apps bypassing Windows effects get the original audio.
7. Drag **Guitar level** or scroll over it (1 dB per step) to adjust the guitar in the microphone mix immediately (−60 to +12 dB). Voice and headphones stay at their original levels. Turn it down if you hear distortion. Double-click to reset to 0 dB. The setting is saved between sessions.

### Levels, latency and diagnostics

- **Input** shows the peak before effects and **Output** after effects. The dBFS reading updates about every 110 ms. The bright marker holds the peak for 400 ms. Reduce gain if you hit 0 dBFS. A noise gate may average or filter the signal differently.
- The status bar shows driver input and output latencies, active VST latency and their sum. This is an estimate for headphones. Sharing the mix through a microphone adds Windows and application latency.
- If the interface disconnects, reconnect it, refresh the device list, check the channels and press **Start** again.
- During playback or immediately after a failure, open **ASIO diagnostics → Copy report**. Review it and include your interface model, symptoms and steps. The report excludes audio, paths and plugin names. `-1` means unavailable. `Over budget` counts blocks that took longer to process than their duration.
