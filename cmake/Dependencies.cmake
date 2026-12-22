include(FetchContent)

# JUCE 8.0.18-security. The archive is addressed by commit and verified by hash.
# To build offline, pass -DFETCHCONTENT_SOURCE_DIR_JUCE=<path to that revision>.
FetchContent_Declare(juce
    URL      https://github.com/juce-framework/JUCE/archive/e929d107f59a7d14d826236bbe66fcc4ee46fdc8.zip
    URL_HASH SHA256=6464e9825cf5cfcfc778ef4d5cd4a87203b9f40e7d5109ba63add475bed89a7e
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

FetchContent_MakeAvailable(juce)

# JUCE moves the file-name caret by sending Home and End to the desktop.
# Keep the native asynchronous dialog, without triggering system-wide shortcuts.
function(vstc_use_native_chooser_without_keystrokes target)
    set(gui "${juce_SOURCE_DIR}/modules/juce_gui_basics")
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/juce-gui")
    set(chooser "native/juce_FileChooser_windows.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${gui}/${chooser}")
    file(READ "${gui}/${chooser}" original)
    string(REPLACE "focusWorkaround(); return updateHwnd (d);" "return updateHwnd (d);" patched "${original}")
    if(patched STREQUAL original OR patched MATCHES "focusWorkaround\\(\\);")
        message(FATAL_ERROR "Review JUCE's Windows file chooser before updating the dependency.")
    endif()

    # Compile a private copy so even a shared, read-only offline JUCE tree is safe.
    configure_file("${gui}/juce_gui_basics.cpp" "${copy}/juce_gui_basics.cpp" COPYONLY)
    file(CONFIGURE OUTPUT "${copy}/${chooser}" CONTENT "${patched}" @ONLY)
    set_source_files_properties("${gui}/juce_gui_basics.cpp" PROPERTIES HEADER_FILE_ONLY TRUE)
    set_source_files_properties("${copy}/juce_gui_basics.cpp" PROPERTIES INCLUDE_DIRECTORIES "${gui}")
    target_sources(${target} PRIVATE "${copy}/juce_gui_basics.cpp")
endfunction()

# The VST2 interface comes from FST (third_party/fst), an independent GPL-3.0-or-later
# implementation. No Steinberg VST2 SDK file is used or required.

# /W4 for this project's own sources. JUCE silences its modules itself.
function(vstc_enable_warnings target)
    target_link_libraries(${target} PRIVATE juce::juce_recommended_warning_flags)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
endfunction()
