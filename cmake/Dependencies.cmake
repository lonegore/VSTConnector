include(FetchContent)

# JUCE 8.0.18-security. The archive is addressed by commit and verified by hash.
# To build offline, pass -DFETCHCONTENT_SOURCE_DIR_JUCE=<path to that revision>.
FetchContent_Declare(juce
    URL      https://github.com/juce-framework/JUCE/archive/e929d107f59a7d14d826236bbe66fcc4ee46fdc8.zip
    URL_HASH SHA256=6464e9825cf5cfcfc778ef4d5cd4a87203b9f40e7d5109ba63add475bed89a7e
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)

FetchContent_MakeAvailable(juce)

# The VST2 interface comes from FST (third_party/fst), an independent GPL-3.0-or-later
# implementation. No Steinberg VST2 SDK file is used or required.

# /W4 for this project's own sources. JUCE silences its modules itself.
function(vstc_enable_warnings target)
    target_link_libraries(${target} PRIVATE juce::juce_recommended_warning_flags)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
endfunction()
