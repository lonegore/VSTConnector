cmake_minimum_required(VERSION 3.24)

project(VSTConnector VERSION 0.7.0 LANGUAGES C CXX)
set(VSTC_RELEASE "${PROJECT_VERSION}")

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "VST Connector builds for Windows x64 only.")
endif()

# Only building is affected. The finished program runs from any folder.
if("${CMAKE_SOURCE_DIR}${CMAKE_BINARY_DIR}" MATCHES "[^ -~]")
    message(FATAL_ERROR "JUCE's build tool cannot handle this path: ${CMAKE_BINARY_DIR}\n"
                        "Please move the project to a folder with Latin letters only. Spaces are fine.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# A static runtime keeps the portable build a single file.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(VSTC_BUILD_TESTS "Build the unit tests and the test effects" ON)
option(VSTC_BUILD_BENCH "Build the audio layer comparison tool" OFF)

include(cmake/Dependencies.cmake)

# --- The effect that Windows Audio loads for a cable-free microphone --------------------------------
function(vstc_add_capture_apo target route)
    add_library(${target} MODULE "${VSTConnector_SOURCE_DIR}/src/apo/CaptureApo.cpp" "${VSTConnector_SOURCE_DIR}/src/apo/CaptureApo.def"
                               "${VSTConnector_SOURCE_DIR}/${route}")
    target_include_directories(${target} PRIVATE "${VSTConnector_SOURCE_DIR}/src")
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(${target} PRIVATE audiobaseprocessingobject audiomediatypecrt ole32 uuid advapi32)
    # Windows Audio does not load a component with an embedded manifest in its protected process.
    target_link_options(${target} PRIVATE /NODEFAULTLIB:atls.lib /MANIFEST:NO)
    vstc_enable_warnings(${target})
endfunction()

vstc_add_capture_apo(VstcCaptureApo src/apo/CaptureRoute.cpp)
# The CLSID depends on the DLL bytes. Identical links must not differ by the time of day.
target_link_options(VstcCaptureApo PRIVATE /Brepro)
set(capture_apo "${CMAKE_CURRENT_BINARY_DIR}/apo/VstcCaptureApo.dll")
set_target_properties(VstcCaptureApo PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/apo" PREFIX "")
vstc_add_capture_apo(VstcStreamApo src/apo/StreamRoute.h)
target_compile_definitions(VstcStreamApo PRIVATE VSTC_STREAM_SFX)
target_link_options(VstcStreamApo PRIVATE /Brepro)
set(stream_apo "${CMAKE_CURRENT_BINARY_DIR}/apo/VstcStreamApo.dll")
set_target_properties(VstcStreamApo PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/apo" PREFIX "")

# Compile JUCE once for both the application and the tests.
add_library(vstc_core STATIC)
vstc_use_native_chooser_without_keystrokes(vstc_core)
# Vst3Factory.cpp extends JUCE's module in the same translation unit, sharing its DLL cache.
set_source_files_properties("${juce_SOURCE_DIR}/modules/juce_audio_processors/juce_audio_processors.cpp"
    PROPERTIES HEADER_FILE_ONLY TRUE)

target_sources(vstc_core PRIVATE
    src/apo/CaptureHost.cpp
    src/app/AppController.cpp
    src/app/AppPaths.cpp
    src/app/AsioRoute.cpp
    src/app/AudioController.cpp
    src/app/BackgroundAudio.cpp
    src/audio/CableEngine.cpp
    src/audio/CableService.cpp
    src/audio/CableProfile.cpp
    src/audio/AppOutputs.cpp
    src/audio/ApplicationAudio.cpp
    src/audio/LiveProfile.cpp
    src/audio/StreamAudio.cpp
    src/app/CaptureSetup.cpp
    src/app/DirectRoutes.cpp
    src/app/Log.cpp
    src/app/Sha256.cpp
    src/app/StartupEntry.cpp
    src/app/Strings.cpp
    src/app/Updates.cpp
    src/audio/AudioEngine.cpp
    src/audio/AsioStream.cpp
    src/audio/ClockBridge.cpp
    src/audio/EndpointCatalog.cpp
    src/audio/MicrophoneMix.cpp
    src/audio/OutputFeed.cpp
    src/audio/SignalPath.cpp
    src/audio/VoiceSpeed.cpp
    src/audio/WasapiStream.cpp
    src/plugins/EffectChain.cpp
    src/plugins/EffectRack.cpp
    src/plugins/PluginCatalog.cpp
    src/plugins/BuiltinEffect.cpp
    src/plugins/PluginHost.cpp
    src/plugins/PluginScanner.cpp
    src/plugins/ScanProcess.cpp
    src/plugins/Vst3Factory.cpp
    src/state/AtomicFile.cpp
    src/state/CableStore.cpp
    src/state/ConfigArchive.cpp
    src/state/BuiltinPresets.cpp
    src/state/DirectDrafts.cpp
    src/state/EqualizerImport.cpp
    src/state/LightHostImport.cpp
    src/state/ProfileStore.cpp
    src/state/SessionGuard.cpp
    src/state/Settings.cpp
    src/ui/CatalogPanel.cpp
    src/ui/AsioPanel.cpp
    src/ui/VoicePanel.cpp
    src/ui/ChainPanel.cpp
    src/ui/NoticeBox.cpp
    src/ui/DevicePanels.cpp
    src/ui/DirectPage.cpp
    src/ui/ApplicationSheet.cpp
    src/ui/DropDown.cpp
    src/ui/EditorWindow.cpp
    src/ui/CablePage.cpp
    src/ui/CableTools.cpp
    src/ui/FoldersSheet.cpp
    src/ui/HeaderBar.cpp
    src/ui/ImportSheet.cpp
    src/ui/MainView.cpp
    src/ui/Workspace.cpp
    src/ui/MainWindow.cpp
    src/ui/Menus.cpp
    src/ui/SettingsSheet.cpp
    src/ui/Sheet.cpp
    src/ui/SmallSheets.cpp
    src/ui/StatusBar.cpp
    src/ui/Theme.cpp
    src/ui/TrayIcon.cpp
    src/ui/BuiltinEditor.cpp
    src/ui/Widgets.cpp)

target_include_directories(vstc_core
    PUBLIC src
    INTERFACE $<TARGET_PROPERTY:vstc_core,INCLUDE_DIRECTORIES>)

target_include_directories(vstc_core SYSTEM PRIVATE third_party/fst)

target_compile_definitions(vstc_core
    PUBLIC
        JUCE_PLUGINHOST_VST=1
        JUCE_PLUGINHOST_VST3=1
        JUCE_ASIO=1
        JUCE_DIRECTSOUND=0
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_STANDALONE_APPLICATION=1
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        NOMINMAX=1
        WIN32_LEAN_AND_MEAN=1
        VSTC_VERSION="${PROJECT_VERSION}"
        VSTC_RELEASE="${VSTC_RELEASE}"
    INTERFACE $<TARGET_PROPERTY:vstc_core,COMPILE_DEFINITIONS>)

target_link_libraries(vstc_core
    PRIVATE
        juce::juce_audio_processors
        juce::juce_audio_devices
        juce::juce_dsp
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        avrt
        tdh
        bcrypt
        cfgmgr32
        ktmw32
        ntdll
        version
        winhttp
        wintrust
        winmm
        mmdevapi
        runtimeobject
        ole32
        propsys)

vstc_enable_warnings(vstc_core)

juce_add_gui_app(VSTConnector
    PRODUCT_NAME "VST Connector"
    COMPANY_NAME "VST Connector"
    BUNDLE_ID "org.vstconnector.app"
    VERSION ${PROJECT_VERSION})

# JUCE's Windows resource generator otherwise misses version changes in incremental builds.
get_target_property(app_generated VSTConnector JUCE_GENERATED_SOURCES_DIRECTORY)
get_target_property(app_info VSTConnector JUCE_INFO_FILE)
add_custom_command(OUTPUT "${app_generated}/VSTConnector_resources.rc" APPEND DEPENDS "${app_info}")

# The program carries the effect with it and stays a single file.
set(service_script "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cable-service.ps1")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/apo/CaptureApo.rc" CONTENT "CAPTURE_APO RCDATA \"${capture_apo}\"\nSTREAM_APO RCDATA \"${stream_apo}\"\nCABLE_SETUP RCDATA \"${service_script}\"\n" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/apo/CaptureApo.rc" PROPERTIES OBJECT_DEPENDS "${capture_apo};${stream_apo};${service_script}")
add_dependencies(VSTConnector VstcCaptureApo VstcStreamApo)

target_sources(VSTConnector PRIVATE src/Main.cpp src/resources/Icons.rc "${CMAKE_CURRENT_BINARY_DIR}/apo/CaptureApo.rc")
target_include_directories(VSTConnector PRIVATE src/resources)
target_link_libraries(VSTConnector PRIVATE vstc_core juce::juce_recommended_lto_flags)
vstc_enable_warnings(VSTConnector)

if(VSTC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(VSTC_BUILD_BENCH)
    add_subdirectory(tests/bench)
endif()

# Package only the app component, excluding JUCE development files.
install(TARGETS VSTConnector RUNTIME DESTINATION . COMPONENT app)
install(FILES docs/ASIO.md LICENSE DESTINATION . COMPONENT app)
install(FILES docs/ARCHITECTURE.md docs/THIRD_PARTY.md docs/CABLES.md DESTINATION docs COMPONENT app)
install(FILES tests/sar/README.md DESTINATION tests/sar COMPONENT app)
install(FILES docs/assets/icon.png docs/assets/download-en.png docs/assets/download-ru.png DESTINATION docs COMPONENT app)

# The portable ZIP keeps both READMEs and the ASIO guide beside the executable.
function(vstc_package_doc source folder)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" text)
    if(source STREQUAL "README.md")
        string(REPLACE "docs/assets/" "docs/" text "${text}")
        string(REPLACE "docs/README.ru.md" "README.ru.md" text "${text}")
        string(REPLACE "docs/ASIO.md" "ASIO.md" text "${text}")
    elseif(source STREQUAL "docs/README.ru.md")
        string(REPLACE "src=\"assets/" "src=\"docs/" text "${text}")
        string(REPLACE "href=\"../" "href=\"" text "${text}")
        string(REPLACE "](../" "](" text "${text}")
        string(REPLACE "](screenshots/" "](docs/screenshots/" text "${text}")
        foreach(doc GUIDE GUIDE.ru TESTING CABLES THIRD_PARTY)
            string(REPLACE "](${doc}.md" "](docs/${doc}.md" text "${text}")
            string(REPLACE "href=\"${doc}.md" "href=\"docs/${doc}.md" text "${text}")
        endforeach()
    else()
        string(REPLACE "](ASIO.md" "](../ASIO.md" text "${text}")
        string(REPLACE "](README.ru.md)" "](../README.ru.md)" text "${text}")
    endif()
    set(output "${CMAKE_CURRENT_BINARY_DIR}/package-docs/${source}")
    file(CONFIGURE OUTPUT "${output}" CONTENT "${text}" @ONLY)
    install(FILES "${output}" DESTINATION "${folder}" COMPONENT app)
endfunction()
vstc_package_doc(README.md .)
vstc_package_doc(docs/README.ru.md .)
vstc_package_doc(docs/GUIDE.md docs)
vstc_package_doc(docs/GUIDE.ru.md docs)
vstc_package_doc(docs/TESTING.md docs)

set(screenshots "docs/screenshots/${PROJECT_VERSION}")
foreach(lang IN ITEMS en ru)
    foreach(page IN ITEMS overview main direct asio asio-mix voice voice-cable settings import folders application-profile application-group virtual-aligned)
        install(FILES "${screenshots}/${page}-${lang}.png" DESTINATION "${screenshots}" COMPONENT app)
    endforeach()
endforeach()
install(FILES third_party/fst/LICENSE DESTINATION licenses RENAME FST.txt COMPONENT app)

set(juce_modules "${juce_SOURCE_DIR}/modules")
set(juce_formats "${juce_modules}/juce_audio_processors_headless/format_types")
install(FILES "${juce_SOURCE_DIR}/LICENSE.md" DESTINATION licenses RENAME JUCE.md COMPONENT app)
install(FILES "${juce_modules}/juce_audio_devices/native/asio/LICENSE.txt" DESTINATION licenses RENAME ASIO.txt COMPONENT app)
install(FILES "${juce_formats}/VST3_SDK/LICENSE.txt" DESTINATION licenses RENAME VST3-SDK.txt COMPONENT app)
install(FILES "${juce_formats}/LV2_SDK/lv2/COPYING" DESTINATION licenses RENAME LV2.txt COMPONENT app)
install(FILES "${juce_modules}/juce_graphics/fonts/harfbuzz/COPYING" DESTINATION licenses RENAME HarfBuzz.txt COMPONENT app)
install(FILES "${juce_modules}/juce_graphics/unicode/sheenbidi/LICENSE" DESTINATION licenses RENAME SheenBidi.txt COMPONENT app)
install(FILES "${juce_modules}/juce_graphics/image_formats/pnglib/LICENSE" DESTINATION licenses RENAME libpng.txt COMPONENT app)
install(FILES "${juce_modules}/juce_graphics/image_formats/jpglib/README" DESTINATION licenses RENAME jpeglib.txt COMPONENT app)
install(FILES "${juce_modules}/juce_core/zip/zlib/README" DESTINATION licenses RENAME zlib.txt COMPONENT app)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_FILE_NAME "VST-Connector-${VSTC_RELEASE}-x64")
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};VSTConnector;app;/")
include(CPack)
