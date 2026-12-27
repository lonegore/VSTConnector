#include "app/Strings.h"

#include <array>
#include <atomic>

namespace
{

struct Entry
{
    Text id;
    const char* russian;
    const char* english;
};

constexpr std::array table {
    Entry { Text::stopped, "Остановлен", "Stopped" },
    Entry { Text::ready, "Готов", "Ready" },
    Entry { Text::running, "Работает", "Running" },
    Entry { Text::muted, "Заглушён", "Muted" },
    Entry { Text::waitingForDevice, "Ожидание устройства", "Waiting for device" },
    Entry { Text::error, "Ошибка", "Error" },
    Entry { Text::loadingEffect, "Загрузка: %1", "Loading: %1" },

    Entry { Text::profile, "Профиль", "Profile" },
    Entry { Text::profilesButton, "Профили…", "Profiles…" },
    Entry { Text::settings, "Настройки", "Settings" },
    Entry { Text::noProfile, "Без профиля", "None" },
    Entry { Text::unsavedChanges, "Есть несохранённые изменения. Они сохранятся сами в паузе речи или сразу по Ctrl+S.",
            "There are unsaved changes. They are saved during a pause in speech, or at once with Ctrl+S." },

    Entry { Text::audioDevices, "Аудиоустройства", "Audio devices" },
    Entry { Text::input, "Вход", "Input" },
    Entry { Text::output, "Выход", "Output" },
    Entry { Text::sampleRate, "Частота дискретизации", "Sample rate" },
    Entry { Text::bufferSize, "Размер буфера", "Buffer size" },
    Entry { Text::samplesAndMs, "%1 сэмплов (%2 мс)", "%1 samples (%2 ms)" },
    Entry { Text::start, "Запустить", "Start" },
    Entry { Text::stop, "Остановить", "Stop" },
    Entry { Text::mute, "Заглушить", "Mute" },
    Entry { Text::unmute, "Вернуть звук", "Unmute" },
    Entry { Text::chooseDevice, "Выберите устройство", "Choose a device" },
    Entry { Text::deviceMissing, "%1 (отключено)", "%1 (disconnected)" },
    Entry { Text::clipping, "Перегрузка. Щёлкните, чтобы сбросить.", "Clipping. Click to reset." },
    Entry { Text::devicePeak, "Уровень после обработки и заглушения (dB). Светлая отметка показывает пик", "Level after processing and mute (dB). The bright marker shows the peak" },
    Entry { Text::rateUnknown, "Частота задаётся в параметрах звука Windows", "The rate is set in the Windows sound settings" },
    Entry { Text::openSoundSettings, "Параметры звука Windows…", "Windows sound settings…" },
    Entry { Text::hertz, "%1 Гц", "%1 Hz" },

    Entry { Text::monitoring, "Мониторинг", "Monitoring" },
    Entry { Text::listen, "Прослушать", "Listen" },
    Entry { Text::stopListening, "Не слушать", "Stop listening" },
    Entry { Text::monitorLevel, "Громкость в наушниках", "Headphone level" },
    Entry { Text::monitorHint,
            "Используйте наушники: колонки создадут петлю. Если у микрофона включён аппаратный мониторинг, голос будет слышен дважды.",
            "Use headphones: speakers cause feedback. With hardware monitoring on the microphone you will hear your voice twice." },
    Entry { Text::monitorInputHint, "Выбери строку подключённого микрофона с установленным APO",
            "Select a connected microphone with APO installed" },

    Entry { Text::effectChain, "Цепочка эффектов", "Effect chain" },
    Entry { Text::activeCount, "Активно: %1 из %2", "Active: %1 of %2" },
    Entry { Text::bypassAll, "Обойти все", "Bypass all" },
    Entry { Text::notLoaded, "Не загружен", "Not loaded" },
    Entry { Text::open, "Открыть", "Edit" },
    Entry { Text::bypass, "Обход", "Bypass" },
    Entry { Text::unloaded, "Выгружен", "Unloaded" },
    Entry { Text::unloadEffect, "Выгрузить", "Unload" },
    Entry { Text::loadEffect, "Загрузить", "Load" },
    Entry { Text::unloadHint, "Закрыть редактор и выгрузить %1 из памяти. Настройки и место в цепочке сохранятся",
            "Close the editor and unload %1 from memory. Keep its settings and position in the chain" },
    Entry { Text::loadHint, "Загрузить %1 с сохранёнными настройками. Плагин останется в обходе",
            "Load %1 with its saved settings. The plugin stays bypassed" },
    Entry { Text::enableUnloadedHint, "Загрузить и включить %1", "Load and enable %1" },
    Entry { Text::bypassHint, "Отключить обработку %1, оставив плагин в памяти", "Bypass %1 and keep it in memory" },
    Entry { Text::moveUp, "Выше", "Move up" },
    Entry { Text::moveDown, "Ниже", "Move down" },
    Entry { Text::removeEffect, "Удалить", "Remove" },
    Entry { Text::enableEffect, "Включить %1", "Enable %1" },
    Entry { Text::emptyChain, "Цепочка пуста. Добавьте эффект кнопкой + справа или перетащите его сюда.",
            "The chain is empty. Add an effect with + on the right or drag it here." },
    Entry { Text::dragHint, "Перетащите строку, чтобы изменить порядок", "Drag a row to change the order" },
    Entry { Text::chainOutput, "Выход", "Output" },
    Entry { Text::effectMenu, "Действия: %1", "Actions: %1" },
    Entry { Text::reload, "Загрузить снова", "Load again" },

    Entry { Text::plugins, "Плагины", "Plugins" },
    Entry { Text::searchHint, "Поиск по названию или фирме", "Search by name or maker" },
    Entry { Text::unknownVendor, "Неизвестный производитель", "Unknown maker" },
    Entry { Text::folders, "Папки (%1)", "Folders (%1)" },
    Entry { Text::scan, "Сканировать", "Scan" },
    Entry { Text::cancel, "Отмена", "Cancel" },
    Entry { Text::scanProgress, "%1 из %2 · %3", "%1 of %2 · %3" },
    Entry { Text::emptyCatalog, "Нажмите «Сканировать», чтобы найти установленные плагины.", "Press Scan to find the installed plugins." },
    Entry { Text::nothingFound, "Ничего не найдено", "Nothing found" },

    Entry { Text::buffer, "Буфер:", "Buffer:" },
    Entry { Text::pluginLatency, "Задержка плагинов:", "Plugin latency:" },
    Entry { Text::dropouts, "Пропуски:", "Dropouts:" },
    Entry { Text::milliseconds, "%1 мс", "%1 ms" },
    Entry { Text::audioDetails, "Сведения об аудио", "Audio details" },
    Entry { Text::resetCounters, "Сбросить", "Reset" },

    Entry { Text::showWindow, "Открыть окно", "Show window" },
    Entry { Text::activeEffects, "Активные эффекты", "Active effects" },
    Entry { Text::availablePlugins, "Доступные плагины", "Available plugins" },
    Entry { Text::exitProgram, "Выход", "Exit" },
    Entry { Text::exitAll, "Остановить обработку и выйти", "Stop all processing and exit" },
    Entry { Text::engineFailed, "Нет связи с фоновой обработкой. Перезапусти VST Connector.",
            "Cannot reach the audio engine. Restart VST Connector." },
    Entry { Text::trayHintTitle, "VST Connector продолжает работать", "VST Connector keeps running" },
    Entry { Text::trayHint, "Окно свёрнуто в трей. Чтобы закрыть программу, выберите «Выход» в меню значка.",
            "The window is in the tray. To close the program choose Exit in the icon's menu." },
    Entry { Text::noTrayIcon, "Значок в трее недоступен, поэтому окно осталось открытым.",
            "The tray icon is not available, so the window stays open." },

    Entry { Text::newProfile, "Новый профиль…", "New profile…" },
    Entry { Text::profileSaved, "Профиль «%1» сохранён.", "The profile \"%1\" is saved." },
    Entry { Text::saveProfileAs, "Сохранить как…", "Save as…" },
    Entry { Text::renameProfile, "Переименовать…", "Rename…" },
    Entry { Text::deleteProfile, "Удалить…", "Delete…" },
    Entry { Text::importLightHost, "Импорт из Light Host…", "Import from Light Host…" },
    Entry { Text::profileName, "Название профиля", "Profile name" },
    Entry { Text::defaultProfileName, "Мой голос", "My voice" },
    Entry { Text::cableProfileCopy, "Профиль выбран на вкладке «Через кабель». Имя копии:", "In use by Virtual cable. Name the copy:" },
    Entry { Text::cableProfileDelete, "Этот профиль выбран на вкладке «Через кабель». Обработка через кабель остановится.",
            "Virtual cable uses this profile. Deleting it will stop cable processing." },
    Entry { Text::importLibraryIntro, "Импорт добавит профиль в список. Цепочки устройств и кабеля останутся без изменений.",
            "Import adds a profile to the list. Device and cable chains stay unchanged." },
    Entry { Text::importLibraryDone, "Профиль создан. Выберите его в списке нужного устройства.",
            "Profile created. Select it from the profile list on the device you want." },
    Entry { Text::deleteProfileQuestion, "Удалить профиль «%1»? Файл попадёт в корзину.",
            "Delete the profile \"%1\"? The file goes to the recycle bin." },
    Entry { Text::create, "Создать", "Create" },
    Entry { Text::save, "Сохранить", "Save" },
    Entry { Text::rename, "Переименовать", "Rename" },
    Entry { Text::remove, "Удалить", "Delete" },
    Entry { Text::close, "Закрыть", "Close" },
    Entry { Text::yes, "Да", "Yes" },
    Entry { Text::no, "Нет", "No" },

    Entry { Text::cableTab, "Через кабель", "Virtual cable" },
    Entry { Text::directTab, "Без кабеля APO", "Cable-free APO" },
    Entry { Text::directMode, "Без кабеля", "Cable-free" },
    Entry { Text::directEnabled, "Включено устройств:", "Devices enabled:" },
    Entry { Text::directConnected, "Подключено:", "Connected:" },
    Entry { Text::directHint,
            "Установи APO на нужное устройство. Кнопка «+» в строке добавляет устройство с общей цепочкой.",
            "Install the APO on a device. Use + in its row to share the chain with another device." },
    Entry { Text::directRecovered, "Цепочки восстановлены из резервной копии.", "Chains restored from the backup." },
    Entry { Text::directReadFailed, "Не удалось открыть apo-drafts.json. Автосохранение отключено. Файл не изменён.",
            "Cannot read apo-drafts.json. Autosave disabled. The file is unchanged." },
    Entry { Text::directSaveFailed, "Не удалось сохранить цепочки. Программа повторяет попытки сама.",
            "Could not save the chains. The app keeps trying." },
    Entry { Text::addInput, "Добавить вход", "Add input" },
    Entry { Text::addOutput, "Добавить выход", "Add output" },
    Entry { Text::directFormat, "%1  ·  Каналов: %2", "%1  ·  Channels: %2" },
    Entry { Text::directPeriod, "Период Windows: %1", "Default period: %1" },
    Entry { Text::directRefresh, "Проверить снова", "Check again" },
    Entry { Text::deviceEffectsOn, "Включить обработку на этом устройстве", "Turn on processing for this device" },
    Entry { Text::deviceEffectsOff, "Выключить обработку только на этом устройстве", "Turn off processing for this device only" },
    Entry { Text::directUnavailable, "Устройство недоступно", "Device unavailable" },
    Entry { Text::directSelect, "Выберите устройство", "Select a device" },
    Entry { Text::directMetrics, "%1 Гц · %2 кадр. · VST %3 мс · с APO ≈%4 мс · нагрузка %5% · потери %6",
            "%1 Hz · %2 frames · VST %3 ms · with APO ≈%4 ms · load %5% · lost %6" },
    Entry { Text::linkDevice, "Добавить устройство с общей цепочкой", "Add a device sharing this chain" },
    Entry { Text::linkedDevices, "Общая цепочка: %1", "Shared chain: %1" },
    Entry { Text::unlinkDevice, "Сделать цепочку независимой", "Make this chain independent" },
    Entry { Text::importApo, "Импорт Equalizer APO", "Import Equalizer APO" },
    Entry { Text::apoPreview,
            "Групп: %1 · Устройств: %2 · Включённых VST: %3\nПропущено строк или устройств: %4. Нет в каталоге: %5.\n\n"
            "Добавить цепочки без включения? Проверь настройки плагинов перед включением. Equalizer APO останется без изменений.",
            "Groups: %1 · Devices: %2 · Enabled VSTs: %3\nSkipped lines or devices: %4. Missing from catalog: %5.\n\n"
            "Add disabled chains? Check plugin settings before enabling. Equalizer APO will stay unchanged." },
    Entry { Text::apoFailed, "Импорт не выполнен. Проверь файл и устройства. Уже включённые устройства сначала нужно отключить.",
            "Import failed. Check the file and devices. Disable any already enabled devices first." },
    Entry { Text::apoParametersFailed, "Параметры не совпали. Плагин отключён.", "Parameters did not match. Plugin bypassed." },
    Entry { Text::captureUpdate, "Обновить", "Update" },
    Entry { Text::captureRestore, "Восстановить", "Restore" },
    Entry { Text::captureRepair, "Исправить", "Repair" },
    Entry { Text::installApo, "Установить APO", "Install APO" },
    Entry { Text::installApoHint,
            "Установить APO VST Connector только на это устройство для обработки звука без кабеля.",
            "Install the VST Connector APO on this device only for cable-free processing." },
    Entry { Text::uninstallApo, "Удалить APO", "Uninstall APO" },
    Entry { Text::uninstallApoHint,
            "Удалить APO только с этого устройства. Цепочка сохранится. Чтобы временно выключить обработку, нажми кнопку питания в строке устройства.",
            "Uninstall the APO from this device only. Your chain will be kept. To pause processing, use the power button in the device row." },
    Entry { Text::uninstallApoAll, "Удалить APO со всех устройств", "Uninstall APO from all devices" },
    Entry { Text::uninstallApoAllHint,
            "Удаляет компонент VST Connector со всех входов и выходов. Цепочки сохраняются. Сделай это перед удалением программы.",
            "Removes the VST Connector APO from all inputs and outputs. Your chains are kept. Do this before uninstalling the app." },
    Entry { Text::uninstallApoAllQuestion,
            "Удалить APO VST Connector со всех устройств, включая устройства других пользователей?\n\n%1\n\nЦепочки сохранятся. "
            "Windows попросит права администратора и отключит устройства на пару секунд.",
            "Uninstall the VST Connector APO from all devices, including those set up by other users?\n\n%1\n\nYour chains will be kept. "
            "Windows will ask for administrator rights and disconnect the devices for a few seconds." },
    Entry { Text::captureEnableQuestion,
            "Звук устройства «%1» будет проходить через эту цепочку без кабеля.\n\n"
            "Windows попросит права администратора. Чтобы загрузить компонент без подписи Microsoft, программа "
            "отключит общую защиту Protected Audio DG — это может повлиять на воспроизведение защищённого DRM-звука. "
            "Устройство отключится на пару секунд: звук в программах, которые его используют, прервётся.\n\n"
            "Обработка продолжится после выхода из приложения и запустится при входе в Windows.",
            "Audio for \"%1\" will go through this chain without a cable.\n\n"
            "Windows will ask for administrator rights. To load the component without a Microsoft signature, the app "
            "will turn off system-wide Protected Audio DG protection, which may affect protected DRM audio playback. "
            "The device disconnects for a few seconds, which interrupts the programs that use it.\n\n"
            "Processing continues after you exit the app and starts when you sign in to Windows." },
    Entry { Text::uninstallApoQuestion,
            "Удалить APO VST Connector только с устройства «%1»? Цепочка плагинов сохранится.\n\n"
            "Windows попросит права администратора и отключит устройство на пару секунд.",
            "Uninstall the VST Connector APO from \"%1\" only? Your plugin chain will be kept.\n\n"
            "Windows will ask for administrator rights and disconnect the device for a few seconds." },
    Entry { Text::moveApo, "Перенести APO", "Move APO" },
    Entry { Text::moveApoQuestion,
            "Перенести APO VST Connector с «%1» на «%2»?\n\n"
            "На прежнем устройстве APO VST Connector будет удалён. Цепочка и настройки плагинов сохранятся. "
            "На новом устройстве обработка останется выключенной.\n\n"
            "Windows запросит права администратора. Звук на обоих устройствах может ненадолго прерваться.",
            "Move the VST Connector APO from \"%1\" to \"%2\"?\n\n"
            "The VST Connector APO will be removed from the previous device. Your chain and plugin settings will be kept. "
            "Processing will stay off on the new device.\n\n"
            "Windows will request administrator rights. Audio on both devices may be briefly interrupted." },
    Entry { Text::captureChanging, "Настройка устройства…", "Setting up the device…" },
    Entry { Text::capturePaused, "Плагины не загружены, обработка приостановлена",
            "Plugins are not loaded, processing is paused" },
    Entry { Text::captureDuplicate, "Для этого устройства уже есть цепочка", "Another chain already uses this device" },
    Entry { Text::captureUnavailable, "Нет доступа к настройкам устройства", "The device settings are not accessible" },
    Entry { Text::captureOccupied, "Место занято другим эффектом", "Another effect already uses this place" },
    Entry { Text::occupiedBy, "Уже установлен: %1", "APO already installed: %1" },
    Entry { Text::manageApo, "Управление APO", "Manage APO" },
    Entry { Text::replaceApo, "Заменить APO", "Replace APO" },
    Entry { Text::replaceApoQuestion,
            "Equalizer APO %1 (Pre-Mix + Post-Mix)\n%2\n\n"
            "Заменить Equalizer APO на VST Connector только для «%3»? Остальные устройства не изменятся. "
            "При удалении APO VST Connector прежние эффекты вернутся, если Equalizer APO установлен и места свободны.\n\n"
            "Windows запросит права администратора и ненадолго отключит устройство. "
            "Отключение системной защиты Protected Audio DG может повлиять на воспроизведение DRM-аудио. "
            "Обработка продолжится после выхода и запустится при входе в Windows.",
            "Equalizer APO %1 (Pre-Mix + Post-Mix)\n%2\n\n"
            "Replace Equalizer APO with VST Connector on \"%3\" only? Other devices will stay unchanged. "
            "Uninstalling the VST Connector APO restores the pair if Equalizer APO is still installed and the slots are free.\n\n"
            "Windows will request administrator rights and briefly disconnect this device. "
            "Turning off system-wide Protected Audio DG may affect DRM playback. "
            "Processing continues after exit and starts at Windows sign-in." },
    Entry { Text::captureEffectsOff, "Эффекты Windows для устройства отключены", "Windows enhancements are off for this device" },
    Entry { Text::captureOutdated, "Нужно обновить компонент", "The component needs an update" },
    Entry { Text::captureReset, "Windows сбросила настройки устройства, обработку нужно восстановить",
            "Windows has reset the device settings, processing has to be restored" },
    Entry { Text::captureFound, "Обработка включена, но сохранённой цепочки нет: %1. Добавлена пустая цепочка.",
            "Enabled, but without a saved chain: %1. An empty chain was added." },
    Entry { Text::captureTwice, "Чтобы избежать двойной обработки, сначала останови другой режим для этого устройства.",
            "Stop the other mode for this device first to avoid processing the sound twice." },
    Entry { Text::captureRemoveHint, "Сначала удали APO с этого устройства", "Uninstall the APO from this device first" },
    Entry { Text::captureReconnect, "%1: переподключи устройство или перезагрузи компьютер, чтобы изменения вступили в силу.",
            "%1: reconnect the device or restart the computer to apply the change." },
    Entry { Text::captureSetupFailed, "%1: не удалось изменить настройки устройства (код %2).", "%1: the device settings could not be changed (code %2)." },
    Entry { Text::restartPrompt, "%1: перезапусти устройство, чтобы применить изменения. Звук ненадолго прервётся.",
            "%1: restart this device to apply the change. Audio will briefly cut out." },
    Entry { Text::restartDevice, "Перезапустить", "Restart device" },
    Entry { Text::restartFailed, "%1: не удалось перезапустить устройство. Проверь, что оно включено в параметрах звука Windows, или перезагрузи компьютер.",
            "%1: could not restart this device. Check that it is enabled in Windows sound settings or restart Windows." },
    Entry { Text::checkAudio, "Проверить звук", "Check audio" },
    Entry { Text::checkAudioHint, "Проверить, может ли Windows открыть устройства с APO. Без записи и воспроизведения.",
            "Check whether Windows can open devices with the APO. No recording or playback." },
    Entry { Text::checkingAudio, "Проверяю устройства с APO…", "Checking devices with the APO…" },
    Entry { Text::audioChecked, "Windows открыла все проверенные устройства: %1.", "Windows opened all %1 devices checked." },
    Entry { Text::audioCheckFailed, "Windows не смогла открыть «%1» (%2). Проверь подключение и доступ к устройству.",
            "Windows could not open \"%1\" (%2). Check the connection and device access." },
    Entry { Text::graphFailed, "Windows не может открыть «%1» (0x887C003A). Может помочь перезапуск Windows Audio.",
            "Windows cannot open \"%1\" (0x887C003A). Restarting Windows Audio may help." },
    Entry { Text::recoverAudio, "Восстановить звук", "Restore audio" },
    Entry { Text::restartAudioQuestion, "Перезапустить службу Windows Audio?\n\nЗвук и микрофоны ненадолго отключатся во всех приложениях. "
            "Заверши запись и звонки. Некоторым программам может понадобиться переподключение.\n\nWindows запросит права администратора.",
            "Restart the Windows Audio service?\n\nPlayback and microphones will briefly stop in all apps. "
            "Finish any recordings and calls first. Some apps may need to reconnect.\n\nWindows will request administrator rights." },
    Entry { Text::restartAudioFailed, "Не удалось перезапустить Windows Audio (код %1). Проверь службу или перезагрузи компьютер.",
            "Could not restart Windows Audio (code %1). Check the service or restart Windows." },
    Entry { Text::foldGroup, "Свернуть цепочку", "Collapse chain" },
    Entry { Text::unfoldGroup, "Развернуть цепочку", "Expand chain" },

    Entry { Text::settingsTitle, "Настройки", "Settings" },
    Entry { Text::settingsStartup, "Запуск", "Startup" },
    Entry { Text::settingsAudio, "Аудио", "Audio" },
    Entry { Text::settingsInterface, "Интерфейс", "Interface" },
    Entry { Text::settingsAbout, "О программе", "About" },
    Entry { Text::startWithWindows, "Запускать вместе с Windows", "Start with Windows" },
    Entry { Text::startMinimised, "Запускать свёрнутым в трей", "Start minimized to tray" },
    Entry { Text::startProcessing, "Автоматически запускать обработку", "Start audio processing on launch" },
    Entry { Text::startWithWindowsHint, "При входе в вашу учётную запись", "When you sign in to your account" },
    Entry { Text::startMinimisedHint, "Только значок возле часов", "Only the icon next to the clock" },
    Entry { Text::startProcessingHint, "Последний проверенный профиль, когда устройства готовы",
            "The last confirmed profile, once the devices are ready" },
    Entry { Text::startDisabledInWindows, "Отключено в Windows. Включите автозапуск в диспетчере задач.",
            "Disabled in Windows. Enable startup in Task Manager." },
    Entry { Text::language, "Язык", "Language" },
    Entry { Text::deviceType, "Режим аудио", "Audio mode" },
    Entry { Text::inputChannels, "Каналы входа", "Input channels" },
    Entry { Text::outputChannels, "Каналы выхода", "Output channels" },
    Entry { Text::channelBoth, "1 + 2", "1 + 2" },
    Entry { Text::openLogFolder, "Папка с данными и журналом", "Data and log folder" },
    Entry { Text::author, "Разработчик:", "Developer:" },
    Entry { Text::projectOnGitHub, "Проект на GitHub", "Project on GitHub" },
    Entry { Text::aboutText,
            "Лицензия AGPL-3.0. Использует JUCE, VST 3 SDK и FST.\nVST — товарный знак Steinberg Media Technologies GmbH.",
            "Licensed under AGPL-3.0. Uses JUCE, the VST 3 SDK and FST.\nVST is a trademark of Steinberg Media Technologies GmbH." },

    Entry { Text::checkUpdates, "Проверить обновления", "Check for updates" },
    Entry { Text::checkingUpdates, "Проверяем обновления на GitHub…", "Checking GitHub for updates…" },
    Entry { Text::upToDate, "Установлена последняя версия.", "You’re up to date." },
    Entry { Text::updateAvailable, "Доступна версия %1. При перезапуске обработка звука прервётся.",
            "Version %1 is available. Restarting will interrupt audio processing." },
    Entry { Text::manualDownload, "Скачать ZIP", "Download ZIP" },
    Entry { Text::updateRestart, "Обновить и перезапустить", "Update and restart" },
    Entry { Text::downloadingUpdate, "Загружаем и проверяем версию %1…", "Downloading and verifying version %1…" },
    Entry { Text::updateCheckFailed, "Не удалось проверить обновления. Попробуйте позже.", "Couldn’t check for updates. Try again later." },
    Entry { Text::updateDownloadFailed, "Не удалось скачать или проверить архив. Можно скачать ZIP вручную.",
            "Couldn’t download or verify the archive. You can download the ZIP manually." },
    Entry { Text::updateInstallFailed, "Не удалось обновить программу. Завершите сканирование и проверьте права на запись.",
            "Couldn’t install the update. Finish scanning and check folder permissions." },
    Entry { Text::updateManualOnly, "Версия %1 доступна для ручной установки.", "Version %1 is available for manual installation." },

    Entry { Text::foldersTitle, "Папки плагинов", "Plugin folders" },
    Entry { Text::foldersWarning, "При сканировании запускается код плагинов. Добавляйте только папки, которым доверяете.",
            "Scanning runs the plugins' code. Add only folders you trust." },
    Entry { Text::addFolder, "Добавить…", "Add…" },
    Entry { Text::removeFolder, "Убрать из списка", "Remove from list" },
    Entry { Text::restoreFolders, "Вернуть стандартные", "Restore defaults" },
    Entry { Text::chooseFolder, "Выберите папку с плагинами", "Choose a plugin folder" },
    Entry { Text::folderIsDrive, "Нельзя сканировать диск целиком. Выберите папку с плагинами.",
            "A whole drive cannot be scanned. Choose a plugin folder." },
    Entry { Text::scanReport, "Отчёт о сканировании", "Scan report" },
    Entry { Text::fullScan, "Проверить всё заново", "Scan everything again" },
    Entry { Text::reportEmpty, "Проблемных файлов нет.", "No problem files." },
    Entry { Text::retryFile, "Проверить снова", "Check again" },
    Entry { Text::scanCrashed, "Плагин аварийно завершил проверку", "The plugin crashed during the check" },
    Entry { Text::scanTimedOut, "Плагин не ответил вовремя", "The plugin did not respond in time" },
    Entry { Text::scanInvalid, "Проверка вернула непонятный ответ", "The check returned an invalid answer" },
    Entry { Text::scanNotPlugin, "В файле нет плагина", "The file contains no plugin" },
    Entry { Text::scanWrongCpu, "32-битный плагин не поддерживается", "32-bit plugins are not supported" },

    Entry { Text::importTitle, "Импорт из Light Host", "Import from Light Host" },
    Entry { Text::importIntro, "Файл только читается. Текущий профиль не изменится, звук останется выключенным.",
            "The file is only read. The current profile does not change and the sound stays off." },
    Entry { Text::importChooseFile, "Выбрать файл…", "Choose file…" },
    Entry { Text::importPreview, "Предпросмотр", "Preview" },
    Entry { Text::importCreate, "Создать новый профиль", "Create new profile" },
    Entry { Text::importProfileName, "Из Light Host", "From Light Host" },
    Entry { Text::columnEffect, "Эффект", "Effect" },
    Entry { Text::columnFormat, "Формат", "Format" },
    Entry { Text::columnBypass, "Обход", "Bypass" },
    Entry { Text::columnVersion, "Найден", "Found" },
    Entry { Text::columnState, "Настройки", "Settings" },
    Entry { Text::statePresent, "есть", "present" },
    Entry { Text::stateAbsent, "состояние отсутствует", "no saved state" },
    Entry { Text::stateDamaged, "ошибка чтения", "read error" },
    Entry { Text::matchFound, "версия %1", "version %1" },
    Entry { Text::matchOtherVersion, "другая версия: %1 вместо %2", "different version: %1 instead of %2" },
    Entry { Text::matchAmbiguous, "несколько вариантов", "several candidates" },
    Entry { Text::matchMissing, "не найден", "not found" },
    Entry { Text::importConfirmed, "подтверждено", "confirmed" },
    Entry { Text::importTransferred, "передано, нужна проверка", "transferred, please check" },
    Entry { Text::importOrderMissing, "Позиция не указана: эффект помещён в конец.", "No position was stored: placed at the end." },
    Entry { Text::importKeyConflict, "Несколько экземпляров с одним ключом: настройки могут относиться к другому.",
            "Several instances share one key: the settings may belong to another one." },
    Entry { Text::importFileChanging, "Файл меняется во время чтения. Выберите его копию.",
            "The file keeps changing while it is read. Choose a copy of it." },
    Entry { Text::importNotSettings, "Это не файл настроек Light Host.", "This is not a Light Host settings file." },
    Entry { Text::importTooLarge, "Файл слишком велик.", "The file is too large." },
    Entry { Text::importNoEffects, "В файле нет активных эффектов.", "The file contains no active effects." },
    Entry { Text::importChoose, "Выбрать…", "Choose…" },
    Entry { Text::importKeepMissing, "Оставить как есть", "Keep as it is" },
    Entry { Text::importDone, "Профиль создан. Проверьте настройки эффектов и нажмите «Запустить».",
            "The profile was created. Check the effects' settings, then press Start." },
    Entry { Text::importNeedsCatalog, "Сначала выполните сканирование, чтобы сопоставить плагины.",
            "Scan first, so that the plugins can be matched." },

    Entry { Text::safeStartTitle, "Прошлый запуск прервался", "The previous run was interrupted" },
    Entry { Text::safeStartTextEffect,
            "Последним загружался или работал «%1». Это не доказывает, что причина в нём.",
            "\"%1\" was the last one being loaded or used. That does not prove it is the cause." },
    Entry { Text::safeStartWithout, "Без плагинов", "Without plugins" },
    Entry { Text::safeStartDisable, "Отключить этот эффект", "Turn this effect off" },
    Entry { Text::safeStartNormal, "Загрузить как обычно", "Load as usual" },
    Entry { Text::safeStartNotice, "Безопасный запуск: плагины не загружены.", "Safe start: the plugins are not loaded." },
    Entry { Text::retryEffect, "Загрузить плагины", "Load the plugins" },

    Entry { Text::incompleteChainText, "Не загружены: %1. Запустить без них?", "Not loaded: %1. Start without them?" },
    Entry { Text::startAnyway, "Запустить без них", "Start without them" },
    Entry { Text::chooseInputFirst, "Выберите микрофон.", "Choose a microphone." },
    Entry { Text::chooseOutputFirst, "Выберите выход.", "Choose an output." },
    Entry { Text::chooseMonitorFirst, "Выберите наушники.", "Choose headphones." },
    Entry { Text::sameAsOutput, "Для прослушивания выберите устройство, отличное от основного выхода.",
            "To listen, choose a device other than the main output." },
    Entry { Text::startFirst, "Сначала запустите обработку.", "Start the processing first." },
    Entry { Text::rateMismatch,
            "Вход работает на %1, выход на %2. Установите одинаковую частоту в параметрах звука Windows.",
            "The input runs at %1 and the output at %2. Set the same rate in the Windows sound settings." },
    Entry { Text::bufferUnsupported, "Вход не поддерживает буфер %1 сэмплов.", "The input does not support a buffer of %1 samples." },
    Entry { Text::bufferHint, "Windows отдаёт звук этого микрофона порциями от %1. Меньший буфер задержку не снижает.",
            "Windows delivers this microphone in packets of %1 or more. A smaller buffer does not reduce the delay." },
    Entry { Text::previousKept, "%1 Прежняя настройка восстановлена.", "%1 The previous setting was restored." },
    Entry { Text::deviceGone, "Устройство отключено: %1. Передача остановлена.", "Device disconnected: %1. Transmission has stopped." },
    Entry { Text::deviceReturned, "Устройства снова доступны. Нажмите «Запустить».", "The devices are available again. Press Start." },
    Entry { Text::monitorGone, "Прослушивание отключено: %1", "Listening was turned off: %1" },
    Entry { Text::pluginStuck, "Плагин не отвечает, ничего не изменено. Если звук не вернётся, перезапустите VST Connector.",
            "A plugin is not responding. Nothing was changed. If the sound does not return, restart VST Connector." },
    Entry { Text::pluginLoadFailed, "Не удалось загрузить «%1»: %2", "Could not load \"%1\": %2" },
    Entry { Text::pluginNotVoice, "нет подходящего моно- или стереовхода и выхода", "no compatible mono or stereo input and output" },
    Entry { Text::pluginFileMissing, "файл плагина не найден", "the plugin file was not found" },
    Entry { Text::pluginRefused, "плагин не запустился (%1)", "the plugin did not start (%1)" },
    Entry { Text::effectsNotLoaded, "Не загружены: %1. Причина видна в подсказке строки.", "Not loaded: %1. The tooltip of a row shows why." },
    Entry { Text::pluginNotScanned, "плагин не найден; установите его и выполните сканирование", "not found; install the plugin and scan" },
    Entry { Text::waitExpired, "Не дождались устройства: %1. Обработка не запущена.",
            "The device did not appear: %1. Processing was not started." },
    Entry { Text::startNotConfirmed, "Автозапуск пропущен: сначала запустите этот профиль и маршрут вручную.",
            "Automatic start skipped: start this profile and route by hand first." },
    Entry { Text::startIncomplete, "Автозапуск пропущен: загружены не все эффекты.",
            "Automatic start skipped: not all effects are loaded." },
    Entry { Text::startAfterCrash, "Автозапуск пропущен: прошлый запуск прервался.",
            "Automatic start skipped: the previous run was interrupted." },
    Entry { Text::saveFailed, "Не удалось сохранить: %1", "Could not save: %1" },
    Entry { Text::profileDamaged, "Файл профиля повреждён.", "The profile file is damaged." },
    Entry { Text::profileFromBackup, "Файл профиля повреждён, загружена предыдущая копия.",
            "The profile file was damaged; the previous copy was loaded." },
    Entry { Text::profileTooNew, "Профиль создан более новой версией программы.", "The profile was created by a newer version." },
    Entry { Text::settingsFromBackup, "Файл настроек повреждён, загружена предыдущая копия.",
            "The settings file was damaged; the previous copy was loaded." },
    Entry { Text::settingsReset, "Файл настроек повреждён, использованы настройки по умолчанию.",
            "The settings file was damaged; the defaults are used." },
    Entry { Text::profileMissing, "Файл профиля не найден.", "The profile file was not found." },
    Entry { Text::startupFailed, "Не удалось изменить автозагрузку: %1", "Could not change the startup entry: %1" },
    Entry { Text::dismiss, "Скрыть", "Dismiss" },

    Entry { Text::audioOpen, "Не удалось открыть устройство: %1", "Could not open the device: %1" },
    Entry { Text::audioStart, "Не удалось запустить поток: %1", "Could not start the stream: %1" },
    Entry { Text::audioStoppedByItself, "Звук остановился: %1", "The sound has stopped: %1" },
    Entry { Text::reasonInvalidated, "устройство отключено или его формат изменился", "the device was disconnected or its format changed" },
    Entry { Text::reasonInUse, "устройство монопольно занято другой программой", "another program uses the device exclusively" },
    Entry { Text::reasonFormat, "формат не поддерживается", "the format is not supported" },
    Entry { Text::reasonPeriod, "размер буфера не поддерживается", "the buffer size is not supported" },
    Entry { Text::reasonLocked, "другая программа зафиксировала размер буфера", "another program has fixed the buffer size" },
    Entry { Text::reasonService, "служба Windows Audio не запущена", "the Windows Audio service is not running" },
    Entry { Text::reasonCreate, "Windows не смогла создать поток", "Windows could not create the stream" },
    Entry { Text::reasonDenied, "нет доступа; проверьте разрешение на микрофон в параметрах Windows",
            "access denied; check the microphone permission in the Windows settings" },
    Entry { Text::reasonNotFound, "устройство недоступно", "the device is not available" },
    Entry { Text::reasonOther, "ошибка Windows %1", "Windows error %1" },

    Entry { Text::detailsMode, "Режим", "Mode" },
    Entry { Text::detailsRequested, "Запрошенный буфер", "Requested buffer" },
    Entry { Text::detailsInputPeriod, "Период входа", "Input period" },
    Entry { Text::detailsOutputPeriod, "Период выхода", "Output period" },
    Entry { Text::detailsBlock, "Блок для плагинов", "Plugin block" },
    Entry { Text::detailsLoad, "Загрузка обработки", "Processing load" },
    Entry { Text::detailsDrift, "Коррекция часов", "Clock correction" },
    Entry { Text::detailsPath, "Оценка пути до выхода", "Estimated path to the output" },
    Entry { Text::detailsInvalid, "Заглушено блоков с ошибкой плагина", "Blocks silenced due to a plugin error" },
    Entry { Text::detailsMonitorDropouts, "Пропуски в наушниках", "Headphone dropouts" },
    Entry { Text::detailsModeHint,
            "Способ работы с устройствами. В общем режиме их могут одновременно использовать и другие программы.",
            "How the devices are used. In shared mode other programs can use them at the same time." },
    Entry { Text::detailsRequestedHint,
            "Размер буфера, который вы выбрали, в сэмплах. Windows и устройство могут работать другими порциями.",
            "The buffer size you have chosen, in samples. Windows and the device may work in different portions." },
    Entry { Text::detailsInputPeriodHint,
            "Как часто Windows передаёт программе новую порцию звука с микрофона.",
            "How often Windows hands over a new portion of sound from the microphone." },
    Entry { Text::detailsOutputPeriodHint,
            "Как часто Windows забирает у программы готовый звук для выхода.",
            "How often Windows takes finished sound for the output." },
    Entry { Text::detailsBlockHint,
            "Какими порциями звук проходит через плагины. Плагины обрабатывают порцию целиком.",
            "The portions in which the sound passes through the plugins." },
    Entry { Text::detailsPathHint,
            "Примерная задержка голоса от микрофона до выхода: буферы, устройства и задержка самих плагинов. Чем меньше, тем лучше.",
            "The approximate delay of your voice from the microphone to the output: buffers, devices and the plugins' own latency. Lower is better." },
    Entry { Text::detailsLoadHint,
            "Какую часть отведённого времени в среднем занимает обработка. Чем ближе к 100 %, тем вероятнее прерывания звука.",
            "The average share of the available time that the processing takes. The closer to 100 %, the more likely are dropouts." },
    Entry { Text::detailsDriftHint,
            "Микрофон и выход отсчитывают время чуть по-разному. Программа незаметно выравнивает эту разницу; обычно она меньше 100 миллионных долей (ppm).",
            "The clocks of the microphone and the output differ slightly. The program evens this out inaudibly; usually it is less than 100 parts per million (ppm)." },
    Entry { Text::dropoutsHint,
            "Сколько раз прерывался основной звук. Несколько прерываний не страшны. Если число растёт, увеличьте буфер или отключите тяжёлый плагин.",
            "How often the main sound was interrupted. A few are harmless. If the number keeps growing, choose a larger buffer or switch off a demanding plugin." },
    Entry { Text::detailsMonitorDropoutsHint,
            "То же для прослушивания в наушниках. На звук для собеседников не влияет.",
            "The same for listening on your headphones. It does not affect what others hear." },
    Entry { Text::detailsInvalidHint,
            "Сколько порций звука заглушено, потому что плагин выдал испорченные данные. В норме 0.",
            "Portions of sound that were silenced because a plugin returned damaged data. Normally 0." },
    Entry { Text::detailsPointHere, "Наведите указатель на строку, чтобы узнать, что она значит.", "Point at a line to see what it means." },
    Entry { Text::apoInputs, "Подключено входов", "Connected inputs" },
    Entry { Text::apoOutputs, "Подключено выходов", "Connected outputs" },
    Entry { Text::apoPlugins, "Активные плагины", "Active plugins" },
    Entry { Text::apoPacket, "Самый длинный пакет", "Longest packet" },
    Entry { Text::apoPluginLatency, "Макс. задержка плагинов", "Max. plugin latency" },
    Entry { Text::apoTotalLatency, "Макс. задержка с APO", "Max. latency with APO" },
    Entry { Text::apoLoad, "Нагрузка самой занятой цепочки", "Busiest chain load" },
    Entry { Text::apoModeHint,
            "Windows передаёт звук напрямую в VST Connector. Здесь собраны данные всех устройств на вкладке «Без кабеля».",
            "Windows sends audio directly to VST Connector. This summary covers all devices on the Cable-free tab." },
    Entry { Text::apoEnabledHint,
            "Устройства, на которых включён APO, даже если звук сейчас не идёт. Чтобы увидеть замеры, начните запись или воспроизведение.",
            "Devices with APO enabled, including idle ones. Start recording or playing audio to see measurements." },
    Entry { Text::apoInputsHint,
            "Входы, от которых Windows сейчас передаёт звук. Заглушённый микрофон остаётся подключённым.",
            "Inputs currently connected to Windows audio. A muted microphone stays connected." },
    Entry { Text::apoOutputsHint,
            "Выходы, для которых Windows открыла поток воспроизведения через APO.",
            "Outputs with a playback stream open through APO." },
    Entry { Text::apoPluginsHint,
            "Сколько плагинов включено в подключённых цепочках. Копии на разных устройствах считаются отдельно.",
            "Plugins in use across connected chains. Copies on different devices count separately." },
    Entry { Text::apoRateHint,
            "Частота звука в Windows. Если устройства работают на разных частотах, показаны наименьшая и наибольшая.",
            "The Windows audio rate. If devices use different rates, the lowest and highest are shown." },
    Entry { Text::apoPacketHint,
            "Сколько звука Windows передала за один раз. Сравниваются последние пакеты подключённых устройств.",
            "Duration of the longest of the most recent audio packets from connected devices." },
    Entry { Text::apoPluginLatencyHint,
            "Самая большая суммарная задержка плагинов в одной цепочке. Задержки независимых устройств не складываются.",
            "The largest combined plugin latency in any one chain. Independent devices run in parallel." },
    Entry { Text::apoTotalLatencyHint,
            "Оценка для самой медленной цепочки: один максимальный пакет Windows плюс задержка плагинов. Без задержки самого устройства.",
            "Estimate for the slowest chain: one maximum Windows packet plus plugin latency. Excludes hardware latency." },
    Entry { Text::apoLoadHint,
            "Доля времени на обработку пакета в самой загруженной цепочке. При значениях около 100 % возможны пропуски.",
            "Share of the available packet time used by the busiest chain. Near 100%, dropouts are likely." },
    Entry { Text::apoDropoutsHint,
            "Сколько пакетов не удалось обработать вовремя за текущие сеансы. При переподключении устройства его счётчик сбрасывается.",
            "Packets that missed their deadlines across current sessions. Each device resets its count on reconnection." },

    Entry { Text::restorePanels, "Вернуть исходное расположение панелей", "Restore the standard panel layout" },

    Entry { Text::fileWriteFailed, "запись в «%1» не удалась (ошибка Windows %2)", "writing \"%1\" failed (Windows error %2)" },
    Entry { Text::fileVerifyFailed, "проверка записи «%1» не прошла", "verifying \"%1\" failed" },
    Entry { Text::asioDriver, "Драйвер ASIO", "ASIO driver" },
    Entry { Text::asioRescan, "Обновить список драйверов и каналы выбранной карты", "Rescan drivers and refresh the selected device channels" },
    Entry { Text::asioNoDrivers, "Нет драйверов ASIO x64", "No x64 ASIO drivers found" },
    Entry { Text::asioSelect, "Выберите драйвер ASIO", "Select an ASIO driver" },
    Entry { Text::asioProbe, "Нажмите «Обновить»", "Click Refresh for channels" },
    Entry { Text::asioUnavailable, "Проверьте подключение карты и закройте другие программы, использующие ASIO.",
                                    "Check the audio interface and close other apps using ASIO." },
    Entry { Text::asioChanged, "Каналы изменились. Обновите список и проверьте вход и выход.", "Channels changed. Refresh and check your input and output." },
    Entry { Text::asioPanel, "Панель ASIO", "ASIO panel" },
    Entry { Text::asioRouting, "Вывод в микрофон", "Send to microphone" },
    Entry { Text::asioSend, "Гитара добавляется после эффектов микрофона. Все приложения, использующие этот вход с APO, получат голос и гитару.",
                             "Guitar is mixed in after the microphone effects. All apps using this input with APO receive both voice and guitar." },
    Entry { Text::asioOff, "Выкл.", "Off" },
    Entry { Text::asioReport, "Диагностика ASIO", "ASIO diagnostics" },
    Entry { Text::asioCopy, "Скопировать отчёт", "Copy report" },
    Entry { Text::asioCopied, "Скопировано", "Copied" },
    Entry { Text::asioReportHint, "Оценка задержки в наушниках: вход + выход по данным драйвера + плагины. Отчёт без аудио, путей и имён плагинов.",
                                  "Estimated headphone latency: driver input + output + plugins. The report excludes audio, paths and plugin names." },
    Entry { Text::asioTotal, "Итого ≈", "Total ≈" },
    Entry { Text::asioReset, "Обновить", "Refresh" },
    Entry { Text::asioMuted, "Заглушить гитару в наушниках и микрофоне, оставив голос", "Mute guitar in the headphones and microphone, keeping your voice" },
    Entry { Text::asioRateChanged, "Драйвер изменил формат или остановил поток. Проверьте настройки и запустите снова.",
                                    "The driver changed format or stopped streaming. Check your settings and restart the stream." },
    Entry { Text::asioDamaged, "Не удалось прочитать asio.json. Автосохранение ASIO отключено.", "Cannot read asio.json. ASIO autosave is off." },
    Entry { Text::asioRate, "Частота", "Sample rate" },
    Entry { Text::asioMicSetup, "На вкладке «Без кабеля APO» установите или восстановите APO на выбранном микрофоне и повторите запуск.",
                                 "Install or repair APO on the selected microphone under Cable-free APO, then start again." },
    Entry { Text::asioEngine, "Нет связи с микрофоном. Если запущена старая версия, выберите в трее «Остановить обработку и выйти» и запустите новую.",
                               "No microphone connection. If an older version is running, choose Stop all processing and exit from the tray, then launch this version." },
    Entry { Text::asioListen, "Чтобы не слышать гитару дважды, отключите прослушивание этого микрофона или вывод ASIO в него.",
                               "To avoid hearing the guitar twice, turn off listening to this microphone or the ASIO send to it." },
    Entry { Text::asioMicStopped, "Включите обработку выбранного микрофона на вкладке «Без кабеля APO».",
                                   "Enable processing for the selected microphone under Cable-free APO." },
    Entry { Text::asioGuitarLevel, "Громкость гитары", "Guitar level" },
    Entry { Text::asioGuitarLevelHint, "Только гитара в микрофоне. Громкость голоса и наушников не меняется. Двойной щелчок — 0 дБ.",
                                      "Only the guitar sent to the microphone. Voice and headphone levels stay the same. Double-click for 0 dB." },
    Entry { Text::asioMixPaused, "Пауза APO", "APO paused" },
    Entry { Text::asioMixWaiting, "Ожидание", "Waiting" },
    Entry { Text::voiceSpeed, "Скорость голоса", "Voice speed" },
    Entry { Text::voiceSource, "Источник", "Source" },
    Entry { Text::voiceDelay, "Отставание", "Delay" },
    Entry { Text::voiceLimit, "Предел при замедлении", "Slowdown limit" },
    Entry { Text::voiceSensitivity, "Чувствительность", "Sensitivity" },
    Entry { Text::voiceSpeech, "Речь", "Speech" },
    Entry { Text::voicePause, "Пауза", "Pause" },
    Entry { Text::voiceBuffering, "Накопление речи", "Buffering speech" },
    Entry { Text::voiceLimited, "Возврат к 1×", "Returning to 1×" },
    Entry { Text::voiceDraining, "Договариваю фразу", "Finishing phrase" },
    Entry { Text::voiceClear, "Сбросить очередь", "Clear queue" },
    Entry { Text::voiceClearHint, "Сразу отбросить оставшуюся речь. Скорость не изменится.", "Discard queued speech immediately. Keep the speed setting." },
    Entry { Text::voiceSeconds, "%1 с", "%1 s" },
    Entry { Text::voiceSignal, "Сигнал", "Signal" },
    Entry { Text::voiceSlowHint, "Голос ниже и медленнее. Паузы сокращают отставание.", "Lower, slower voice. Pauses reduce the delay." },
    Entry { Text::voiceFastHint, "Голос выше и быстрее. Запас на 10 с речи: до %1.", "Higher, faster voice. Buffer for 10 s of speech: up to %1." },
    Entry { Text::voiceNormalHint, "Обычная скорость и высота голоса.", "Original voice speed and pitch." },
    Entry { Text::voiceSensitivityHint, "Авто. Вправо — лучше слышны тихие слова. Влево — меньше реакций на шум.",
                                         "Automatic. Move right to catch quiet words, left to ignore more noise." },
    Entry { Text::voiceLimitHint, "У предела скорость плавно вернётся к 1× до паузы.", "Near the limit, speed gradually returns to 1× until a pause." },
    Entry { Text::voiceOff, "Выключить эффект", "Disable effect" },
    Entry { Text::voiceOn, "Включить эффект", "Enable effect" },
    Entry { Text::voiceIdle, "Эффект выключен", "Effect off" },
    Entry { Text::voiceCable, "Виртуальный кабель", "Virtual cable" },
    Entry { Text::voiceMic, "Микрофон", "Microphone" },
    Entry { Text::voiceCableHint, "Выбери выход виртуального кабеля. В Discord или OBS выбери его записывающий конец. Профиль первой вкладки не используется.",
                                   "Select the playback end of the cable. In Discord or OBS, select its recording end. This route runs independently of the first tab." },
    Entry { Text::voiceStartCable, "Выбери микрофон и кабель", "Choose a microphone and cable" },
    Entry { Text::voiceOutputBusy, "На этот выход уже идёт звук. Выбери другой кабель или останови первую передачу.",
                                    "This output is already in use. Choose another cable or stop the other stream." },
    Entry { Text::voiceTwice, "Скорость уже меняется на этом микрофоне. Сначала выключи эффект для другого источника.",
                               "This microphone already has voice speed enabled. Turn it off on the other route first." },
    Entry { Text::meterInputHint, "Пока вкладка видна, программа может открыть выбранный микрофон для индикатора. Windows показывает его использование. Звук не записывается в файл.",
                                  "While this tab is visible, the meter can open the selected microphone. Windows shows it in use. No audio is saved to disk." },
};

constexpr bool tableIsCompleteAndSorted()
{
    if (table.size() != static_cast<size_t> (Text::count))
        return false;

    for (size_t i = 0; i < table.size(); ++i)
        if (table[i].id != static_cast<Text> (i) || table[i].russian[0] == 0 || table[i].english[0] == 0)
            return false;

    return true;
}

static_assert (tableIsCompleteAndSorted(), "Every Text needs an entry, in the order of the enumeration.");

std::atomic<Language> activeLanguage { Language::english };

} // namespace

void setCurrentLanguage (Language language) noexcept
{
    activeLanguage.store (language);
}

Language currentLanguage() noexcept
{
    return activeLanguage.load();
}

juce::String tr (Text text)
{
    const auto& entry = table[static_cast<size_t> (text)];
    return juce::String::fromUTF8 (currentLanguage() == Language::russian ? entry.russian : entry.english);
}

juce::String tr (Text text, std::initializer_list<juce::String> arguments)
{
    // One pass over the pattern, so that a "%1" inside an argument stays as it is.
    const auto pattern = tr (text);
    juce::String result;

    for (auto position = pattern.getCharPointer(); ! position.isEmpty(); ++position)
    {
        if (*position == '%')
        {
            auto next = position;
            ++next;
            const auto index = static_cast<size_t> (*next - '1');

            if (index < arguments.size())
            {
                result << *(arguments.begin() + index);
                position = next;
                continue;
            }
        }

        result << juce::String::charToString (*position);
    }

    return result;
}

juce::String formatNumber (double value, int decimals)
{
    const auto text = juce::String (value, decimals);
    return currentLanguage() == Language::russian ? text.replaceCharacter ('.', ',') : text;
}

juce::String formatBuffer (int frames, double sampleRateHz)
{
    return tr (Text::samplesAndMs, { juce::String (frames), formatNumber (1000.0 * frames / sampleRateHz, 1) });
}

juce::String formatRate (double sampleRateHz)
{
    const auto rate = juce::roundToInt (sampleRateHz);
    const auto thinSpace = juce::String::charToString (0x2009);
    return tr (Text::hertz, { juce::String (rate / 1000) + thinSpace + juce::String (rate % 1000).paddedLeft ('0', 3) });
}
