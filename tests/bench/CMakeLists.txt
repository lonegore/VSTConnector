# Compares the JUCE audio layer with WasapiStream. Not part of the product.
add_executable(vstc_audio_bench AudioLayerBench.cpp)
target_link_libraries(vstc_audio_bench PRIVATE vstc_core juce::juce_audio_devices)
target_compile_definitions(vstc_audio_bench PRIVATE JUCE_WASAPI=1 JUCE_DIRECTSOUND=0 JUCE_ASIO=0)
vstc_enable_warnings(vstc_audio_bench)

# Shows which plugin of a profile makes loading slow. Not part of the product.
add_executable(vstc_load_bench PluginLoadBench.cpp)
target_link_libraries(vstc_load_bench PRIVATE vstc_core)
vstc_enable_warnings(vstc_load_bench)

# Shows whether the host of a cable-free microphone answers in time. Not part of the product.
add_executable(vstc_capture_bench CaptureBench.cpp ../TestSupport.cpp)
target_include_directories(vstc_capture_bench PRIVATE ..)
target_link_libraries(vstc_capture_bench PRIVATE vstc_core)
vstc_enable_warnings(vstc_capture_bench)

# Checks an enabled microphone on this computer with a test tone. Not part of the product.
add_executable(vstc_capture_live CaptureLive.cpp ../TestSupport.cpp)
target_include_directories(vstc_capture_live PRIVATE ..)
target_link_libraries(vstc_capture_live PRIVATE vstc_core)
vstc_enable_warnings(vstc_capture_live)

add_executable(vstc_route_bench RouteBench.cpp ../TestSupport.cpp)
target_include_directories(vstc_route_bench PRIVATE ..)
target_link_libraries(vstc_route_bench PRIVATE vstc_core)
vstc_enable_warnings(vstc_route_bench)
