cmake_minimum_required(VERSION 3.22)

# Universal binary (Apple Silicon + Intel). Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(ZA0 VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # for clangd / IDE diagnostics

if(MSVC)
    # M_PI in <cmath>, sources in UTF-8 (comments and strings), large translation units.
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
    add_compile_options(/utf-8 /bigobj)
endif()

option(ZA0_BUILD_TESTS "Build unit tests" ON)
option(ZA0_BUILD_CLI   "Build the za0-cli headless tool" ON)

# ---------------------------------------------------------------------------
# JUCE 9.0.5
# Override with -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE to use a local copy.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.5
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# Emulation core: pure C++17, no JUCE dependency (shared by plugin, CLI, tests)
# ---------------------------------------------------------------------------
add_subdirectory(src)

# ---------------------------------------------------------------------------
# Plugin: VST3 / AU / Standalone
# ---------------------------------------------------------------------------
juce_add_plugin(ZA0
    COMPANY_NAME                "Zazart"
    COMPANY_WEBSITE             "https://github.com/"
    BUNDLE_ID                   "com.zazart.za0"
    PLUGIN_MANUFACTURER_CODE    Zazr
    PLUGIN_CODE                 Za0_
    PRODUCT_NAME                "ZA0"
    DESCRIPTION                 "ZA0 Music Workstation"
    ICON_BIG                    "${CMAKE_SOURCE_DIR}/assets/icon.png"   # za0-snapshot --icon assets/icon.png
    FORMATS                     VST3 AU Standalone
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           TRUE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES             Instrument Synth
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    MICROPHONE_PERMISSION_ENABLED FALSE
    COPY_PLUGIN_AFTER_BUILD     FALSE)

target_sources(ZA0 PRIVATE
    src/plugin/Za0Processor.cpp
    src/plugin/Za0Editor.cpp
    src/plugin/SupportFolder.cpp
    src/ui/PanelControls.cpp
    src/ui/LcdDisplay.cpp
    src/ui/KeyboardView.cpp
    src/ui/PanelView.cpp
    src/ui/AboutBox.cpp)

# Own standalone application: settings in ~/Library/Application Support/Zazart/ZA0.
target_sources(ZA0_Standalone PRIVATE src/plugin/Za0StandaloneApp.cpp)
target_compile_definitions(ZA0_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

target_compile_definitions(ZA0 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(ZA0
    PRIVATE
        za0_core
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(ZA0_BUILD_CLI)
    add_subdirectory(tools/za0-cli)
    add_subdirectory(tools/za0-snapshot)
    add_subdirectory(tools/za0-bench)
endif()

if(ZA0_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
