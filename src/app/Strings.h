#pragma once

#include "state/Language.h"

#include <juce_core/juce_core.h>

#include <initializer_list>

/** Every text the user can read. The translations are in Strings.cpp; a missing one does not compile. */
enum class Text
{
    // Status
    stopped, ready, running, muted, waitingForDevice, error, loadingEffect,
    // Header
    profile, profilesButton, settings, noProfile, unsavedChanges,
    // Devices
    audioDevices, input, output, sampleRate, bufferSize, samplesAndMs, start, stop, mute, unmute, chooseDevice,
    deviceMissing, clipping, devicePeak, rateUnknown, openSoundSettings, hertz,
    // Monitoring
    monitoring, listen, stopListening, monitorLevel, monitorHint, monitorInputHint,
    // Chain
    effectChain, activeCount, bypassAll, notLoaded, open, bypass, unloaded, unloadEffect, loadEffect,
    unloadHint, loadHint, enableUnloadedHint, bypassHint, moveUp, moveDown, removeEffect,
    enableEffect, emptyChain, dragHint, chainOutput, effectMenu, reload,
    // Catalogue
    plugins, searchHint, unknownVendor, folders, scan, cancel, scanProgress, emptyCatalog, nothingFound,
    builtins, compressor, equalizer, limiter, compression, autoMakeup, bass, mids, treble, ceiling,
    eqFrequencies, eqHideFrequencies, lowCut, highCut,
    effectPresets, presetName, presetDelete, presetDuplicate, presetError, presetChanged,
    compressorDetails, hideDetails, simpleCompression, threshold, ratio, attack, release, makeupGain, detectorCut, detectorHint,
    reduction, spectrum, gentle, strong, clearVoice, warm, night, peakGuard,
    // Status bar
    buffer, pluginLatency, dropouts, milliseconds, audioDetails, resetCounters,
    // Tray
    showWindow, activeEffects, availablePlugins, exitProgram, exitApo, exitAll, cablePauseFailed, engineFailed, trayHintTitle, trayHint, trayCableHint, noTrayIcon,
    // Profiles
    newProfile, profileSaved, saveProfileAs, renameProfile, deleteProfile, importLightHost, profileName, defaultProfileName,
    cableProfileCopy, cableProfileDelete, importLibraryIntro, importLibraryDone,
    deleteProfileQuestion, create, save, rename, remove, close, yes, no,
    // Main pages and the cable-free one
    cableTab, directTab, applicationAudio, applicationAudioHint, browseApplication, appPlaying, appPlayable, appClosed, appOtherRow, appNoOutput,
    addApplication, audioSources, appSettings, appRemove,
    appDraft, appSaveError, appProfileMissing, appProfileConflict,
    appSource, appShort, appEnable, appDisable,
    directMode, directEnabled, directConnected, directHint, directRecovered, directReadFailed, directSaveFailed,
    addInput, addOutput, directFormat, directPeriod,
    directRefresh, deviceEffectsOn, deviceEffectsOff, directUnavailable, directSelect, directMetrics, cableMetrics,
    linkDevice, linkedDevices, unlinkDevice, importApo, apoPreview, apoFailed, apoParametersFailed,
    captureUpdate, captureRestore, captureRepair,
    installApo, installApoHint, uninstallApo, uninstallApoHint, uninstallApoAll, uninstallApoAllHint, uninstallApoAllQuestion,
    captureEnableQuestion, uninstallApoQuestion, moveApo, moveApoQuestion, captureChanging,
    capturePaused, captureDuplicate, captureUnavailable, captureOccupied, occupiedBy,
    joinOutput, joinOutputHint, joinOutputQuestion, joinEnableEffects,
    manageApo, replaceApo, replaceApoQuestion,
    captureEffectsOff, captureOutdated, captureReset, captureFound, captureTwice, captureRemoveHint, captureReconnect, captureSetupFailed,
    restartPrompt, restartDevice, restartFailed,
    checkAudio, checkAudioHint, checkingAudio, audioChecked, audioCheckFailed, graphFailed,
    recoverAudio, restartAudioQuestion, restartAudioFailed,
    foldGroup, unfoldGroup,
    // Settings dialog
    settingsTitle, settingsStartup, settingsAudio, settingsInterface, settingsAbout, startWithWindows, startMinimised, startProcessing,
    startWithWindowsHint, startMinimisedHint, startProcessingHint, startDisabledInWindows, language, deviceType,
    inputChannels, outputChannels, channelBoth, openLogFolder, author, projectOnGitHub, aboutText,
    checkUpdates, checkingUpdates, upToDate, updateAvailable, manualDownload, updateRestart, downloadingUpdate,
    updateCheckFailed, updateDownloadFailed, updateInstallFailed, updateManualOnly,
    // Folders dialog
    foldersTitle, foldersWarning, addFolder, removeFolder, restoreFolders, chooseFolder, folderIsDrive, scanReport,
    fullScan, reportEmpty, retryFile, scanCrashed, scanTimedOut, scanInvalid, scanNotPlugin, scanWrongCpu,
    // Import
    importTitle, importIntro, importChooseFile, importPreview, importCreate, importProfileName, columnEffect,
    columnFormat, columnBypass, columnVersion, columnState, statePresent, stateAbsent, stateDamaged, matchFound,
    matchOtherVersion, matchAmbiguous, matchMissing, importConfirmed, importTransferred, importOrderMissing,
    importKeyConflict, importFileChanging, importNotSettings, importTooLarge, importNoEffects, importChoose,
    importKeepMissing, importDone, importNeedsCatalog,
    // Safe start
    safeStartTitle, safeStartTextEffect, safeStartWithout, safeStartDisable, safeStartNormal,
    safeStartNotice, retryEffect,
    // Questions and problems
    incompleteChainText, startAnyway, chooseInputFirst, chooseOutputFirst, chooseMonitorFirst,
    sameAsOutput, startFirst, rateMismatch, bufferUnsupported, bufferHint, previousKept, deviceGone, deviceReturned, monitorGone,
    pluginStuck, pluginLoadFailed, pluginNotVoice, pluginFileMissing, pluginRefused, effectsNotLoaded, pluginNotScanned, waitExpired, startNotConfirmed, startIncomplete,
    startAfterCrash, saveFailed, profileDamaged, profileFromBackup, profileTooNew, settingsFromBackup, settingsReset,
    profileMissing, startupFailed, dismiss,
    // Windows audio errors
    audioOpen, audioStart, audioStoppedByItself, reasonInvalidated, reasonInUse, reasonFormat, reasonPeriod, reasonLocked,
    reasonService, reasonCreate, reasonDenied, reasonNotFound, reasonOther,
    // Audio details
    detailsMode, detailsRequested, detailsInputPeriod, detailsOutputPeriod, detailsBlock, detailsLoad, detailsDrift,
    detailsPath, detailsInvalid, detailsMonitorDropouts,
    detailsModeHint, detailsRequestedHint, detailsInputPeriodHint, detailsOutputPeriodHint, detailsBlockHint, detailsPathHint,
    detailsLoadHint, detailsDriftHint, dropoutsHint, detailsMonitorDropoutsHint, detailsInvalidHint, detailsPointHere,
    apoInputs, apoOutputs, apoPlugins, apoPacket, apoPluginLatency, apoTotalLatency, apoLoad,
    apoModeHint, apoEnabledHint, apoInputsHint, apoOutputsHint, apoPluginsHint, apoRateHint, apoPacketHint,
    apoPluginLatencyHint, apoTotalLatencyHint, apoLoadHint, apoDropoutsHint,
    // Panels
    restorePanels,
    // Files
    fileWriteFailed, fileVerifyFailed,
    asioDriver, asioRescan, asioNoDrivers, asioSelect, asioProbe, asioUnavailable, asioChanged,
    asioPanel, asioRouting, asioSend, asioOff, asioReport, asioCopy, asioCopied, asioReportHint,
    asioTotal, asioReset, asioMuted, asioRateChanged, asioDamaged, asioRate,
    asioMicSetup, asioEngine, asioListen, asioMicStopped, asioGuitarLevel, asioGuitarLevelHint,
    asioMixPaused, asioMixWaiting,
    voiceSpeed, voiceSource, voiceDelay, voiceLimit, voiceSensitivity, voiceSpeech, voicePause,
    voiceBuffering, voiceLimited, voiceDraining, voiceClear, voiceClearHint, voiceSeconds, voiceSignal,
    voiceSlowHint, voiceFastHint, voiceNormalHint, voiceSensitivityHint, voiceLimitHint, voiceOff, voiceOn, voiceIdle,
    voiceCable, voiceMic, voiceCableHint, voiceStartCable, voiceOutputBusy, voiceTwice, meterInputHint,
    virtualDevices, cableBack, cableList, cableSettings, cableCreate, systemTimer, cableTiming, cableModeHint, cableStep,
    cableTimingHint, systemTimerHint, cableSkippedHint, cableListenHint, cableRenameHint,
    cableRemoveHint, cableResetHint, cableReloadHint, cableMixerHint, cableSoundHint, cableNameHint,
    cableFormat, cableFormats, cableDevice, cableProcessing, cableRate, cableDepth, cableChannels, cableRateHint, cableDepthHint,
    cableChannelsHint, cableProcessingHint, cableProcessRate, cableProcessDepth, cableProcessChannels,
    cableSelected, cableWindowsFormat, cableFormatNote, cableProcessingNote, cableSameNote,
    cableRestartNote, cableOfflineNote, cableApply, cableFormatHint, cableFormatConfirm,
    cableListen, requireVst, requireVstHint, serviceStatus, serviceValue, serviceHint, serviceNoData, cableEnableNew, cableEnableNewHint, cableListenError, cableDifferentName,
    cableApp, cableChooseApp, cableNoApps, cableReset, cableMixer, cableAppError, cableAppDone, cableAppHint, cableLimit,
    cableName, cableExample, cableAdd, cableDuplicateName, cableInvalid, cableEmpty, cableSimulation,
    cableIdle, cableNoSource, cableNoReceiver, cableConnected, cableWaiting, cablePaused,
    cableOff, cableEnable, cableDisable, cableFold, cableUnfold,
    cableUnavailable, cableProblem, cableBlocked, cableDefaultOutput, cableDefaultInput, cableDefaultBoth,
    cableDefaultsHint, cableDefaultsWarning, cableOpening, cableBroken, cableBackup, cableRecover,
    cableCreated, cableRenameWarning, cableRecreate, cableConfirmDelete, cableHint, cableSkipped, cableConfirm, cableLoop,
    mixVolume, mixBalance, mixMuteHint, mixChannelsHint,
    mixStereo, mixSwap, mixMono, mixLeft, mixRight,
    cableAll, cableScopeHint, cableResetAllHint, cableResetOneHint, cableRequest, cableRequestHint,
    cableQpc, cableQpcHint, cableInterval, cableIntervalHint, cableWork, cableWorkHint, cableCatchUp, cableCatchUpHint,
    cableStreams, cableStreamsHint, cableWidths, cableWidthsHint, cableRings, cableRingsHint, cableInsert, cableInsertHint,
    cablePeaks, cablePeaksHint, cableClip, cableClipHint, cableBreaks, cableBreaksHint, cableBusy, cableBusyHint,
    cableLate, cableLateHint, cableNoProcessing, cableDeviceInfo, cableProcessInfo,
    followingCable, followingHint, rebindCable, routeIdle, routeLive,
    cableCorrection, correctionHint, wideCable, activeSessions, oldAssignment,
    engineTitle, enginePriority, engineNormal, priorityHint, engineWorkers, workersHint, engineTimer, timerHint,
    enginePreset, presetHint, presetCustom, presetAudio, presetEco,
    engineDefault, engineLog, engineLogHint, engineApplyHint, engineCancelHint, engineWarning, installDriver, driverHint, driverError, verifyingDriver,

    cableTarget, cableTargetHint, newCableTargetHint, cableKeep, cableFollow, cableBuffer, cableBufferAuto, cableBufferHint, autoClock, autoClockHint,
    setupFirst, serviceFailure, serviceProgress, tools, cableEvents, cableRoutes, cableFiles, cableSystem,
    count
};

/** The language of everything created from now on. Set by the AppController. */
void setCurrentLanguage (Language language) noexcept;
Language currentLanguage() noexcept;

juce::String tr (Text text);

/** Replaces %1, %2 ... by the arguments. */
juce::String tr (Text text, std::initializer_list<juce::String> arguments);

/** A number with the decimal separator of the current language. */
juce::String formatNumber (double value, int decimals);

/** "480 samples (10.0 ms)" */
juce::String formatBuffer (int frames, double sampleRateHz);

/** "48 000 Hz" */
juce::String formatRate (double sampleRateHz);
