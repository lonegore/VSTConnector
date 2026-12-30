# --- Test effects -----------------------------------------------------------
set(TEST_EFFECTS_DIR "${CMAKE_CURRENT_BINARY_DIR}/effects")

function(vstc_add_raw_effect target source)
    add_library(${target} MODULE ${source})
    target_include_directories(${target} SYSTEM PRIVATE ../third_party/fst)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN ${ARGN})
    vstc_enable_warnings(${target})
    set_target_properties(${target} PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${TEST_EFFECTS_DIR}/vst2")
endfunction()

vstc_add_raw_effect(TestGain effects/TestEffectVst2.cpp)
vstc_add_raw_effect(CrashingPlugin effects/BrokenPlugin.cpp BROKEN_PLUGIN_CRASHES)
vstc_add_raw_effect(HangingPlugin effects/BrokenPlugin.cpp BROKEN_PLUGIN_HANGS)

juce_add_plugin(TestGainVst3
    PRODUCT_NAME "Test Gain"
    COMPANY_NAME "Test Vendor"
    BUNDLE_ID "org.vstconnector.testgain"
    PLUGIN_MANUFACTURER_CODE VstC
    PLUGIN_CODE Tst3
    FORMATS VST3)
target_sources(TestGainVst3 PRIVATE effects/TestEffectVst3.cpp)
target_compile_definitions(TestGainVst3 PUBLIC
    JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(TestGainVst3 PRIVATE juce::juce_audio_processors)
target_compile_definitions(TestGainVst3_VST3 PRIVATE GetPluginFactory=makeTestFactory)
target_sources(TestGainVst3_VST3 PRIVATE effects/TestFactory.cpp)

get_target_property(TEST_VST3_ARTEFACT TestGainVst3_VST3 JUCE_PLUGIN_ARTEFACT_FILE)

# --- Test runner ------------------------------------------------------------
# The same effect with another place for its sessions, so that it never meets the installed one.
vstc_add_capture_apo(TestCaptureApo tests/CaptureTestRoute.cpp)

add_executable(CapturePeer CapturePeer.cpp)
target_include_directories(CapturePeer PRIVATE ../src)
target_compile_definitions(CapturePeer PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN TEST_APO_DLL=L"$<TARGET_FILE:TestCaptureApo>")
target_link_libraries(CapturePeer PRIVATE audiomediatypecrt ole32 uuid advapi32)
target_link_options(CapturePeer PRIVATE /NODEFAULTLIB:atls.lib)
add_dependencies(CapturePeer TestCaptureApo)
vstc_enable_warnings(CapturePeer)

# Explicit diagnostic build only. No registration, application resource or install rule.
vstc_add_capture_apo(VstcStreamProbe src/apo/StreamProbe.cpp)
set_target_properties(VstcStreamProbe PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_compile_definitions(VstcStreamProbe PRIVATE VSTC_STREAM_PROBE)
target_compile_definitions(CapturePeer PRIVATE STREAM_PROBE_DLL=L"$<TARGET_FILE:VstcStreamProbe>" STREAM_DLL=L"$<TARGET_FILE:VstcStreamApo>")

add_executable(vstc_stream_check EXCLUDE_FROM_ALL StreamCheck.cpp StreamEffects.cpp ../src/audio/StreamAudio.cpp)
target_include_directories(vstc_stream_check PRIVATE ../src)
target_compile_definitions(vstc_stream_check PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
    PROBE_HOST=L"$<TARGET_FILE:CapturePeer>" VSTC_STREAM_TEST TEST_APP_PATH="$<TARGET_FILE:VSTConnector>"
    TEST_VST2_PATH="$<TARGET_FILE:TestGain>" TEST_VST3_PATH="${TEST_VST3_ARTEFACT}")
target_link_libraries(vstc_stream_check PRIVATE vstc_core advapi32 tdh)
add_dependencies(vstc_stream_check CapturePeer VstcStreamProbe TestGain TestGainVst3_VST3 VSTConnector)
vstc_enable_warnings(vstc_stream_check)

add_executable(vstc_tests
    TestMain.cpp
    TestSupport.cpp
    AppTests.cpp
    AsioTests.cpp
    CaptureTests.cpp
    ImportTests.cpp
    PluginFormatTests.cpp
    ProcessTests.cpp
    ScannerTests.cpp
    SignalTests.cpp
    StateTests.cpp
    UpdateTests.cpp
    UiTests.cpp)

# The effect inside the program is also inside the tests; they install it into a registry key of their own.
target_sources(vstc_tests PRIVATE "${CMAKE_BINARY_DIR}/apo/CaptureApo.rc")
set_source_files_properties("${CMAKE_BINARY_DIR}/apo/CaptureApo.rc" PROPERTIES OBJECT_DEPENDS "${capture_apo}")

target_link_libraries(vstc_tests PRIVATE vstc_core)
target_compile_definitions(vstc_tests PRIVATE
    TEST_VST2_DIR="${TEST_EFFECTS_DIR}/vst2"
    TEST_VST3_PATH="${TEST_VST3_ARTEFACT}"
    TEST_CAPTURE_PEER="$<TARGET_FILE:CapturePeer>"
    TEST_APP_PATH="$<TARGET_FILE:VSTConnector>")
vstc_enable_warnings(vstc_tests)
add_dependencies(vstc_tests TestGain CrashingPlugin HangingPlugin TestGainVst3_VST3 VSTConnector CapturePeer)

# One CTest entry per category, so that they can run in parallel.
foreach(category IN ITEMS App Asio Capture Import PluginFormats Process Scanner Signal State Ui)
    add_test(NAME ${category} COMMAND vstc_tests ${category})
    set_tests_properties(${category} PROPERTIES TIMEOUT 120)
endforeach()

# These suites open native editor windows and can steal keyboard focus from one another.
set_tests_properties(App PluginFormats Ui PROPERTIES RESOURCE_LOCK desktop_focus)

# A second program instance sends a message to every JUCE window and waits for the answers. Other
# test programs that are busy would hold it up. Capture also checks timed transfers across seven rings.
set_tests_properties(Process Capture PROPERTIES RUN_SERIAL TRUE)

# Only the in-memory SAR pair runs in CTest. The manual host can publish Windows audio devices.
add_executable(vstc_sar_tests sar/SarTests.cpp)
target_include_directories(vstc_sar_tests PRIVATE ../src)
target_compile_definitions(vstc_sar_tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
vstc_enable_warnings(vstc_sar_tests)
add_test(NAME Sar COMMAND vstc_sar_tests)
set_tests_properties(Sar PROPERTIES TIMEOUT 15)

add_executable(vstc_sar_host EXCLUDE_FROM_ALL sar/SarHost.cpp)
target_include_directories(vstc_sar_host PRIVATE ../src)
target_compile_definitions(vstc_sar_host PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(vstc_sar_host PRIVATE cfgmgr32 winmm)
vstc_enable_warnings(vstc_sar_host)

add_executable(vstc_sar_probe EXCLUDE_FROM_ALL sar/SarProbe.cpp)
target_include_directories(vstc_sar_probe PRIVATE ../src)
target_compile_definitions(vstc_sar_probe PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(vstc_sar_probe PRIVATE ole32)
vstc_enable_warnings(vstc_sar_probe)

add_executable(vstc_sar_engine EXCLUDE_FROM_ALL sar/SarEngine.cpp)
target_link_libraries(vstc_sar_engine PRIVATE vstc_core)
vstc_enable_warnings(vstc_sar_engine)
