cmake_minimum_required(VERSION 3.22)

# Universal binary (Apple Silicon + Intel). Must be set before project().
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(Z1 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # for clangd / IDE diagnostics

if(MSVC)
    # M_PI in <cmath>, sources in UTF-8 (comments and strings), large translation units.
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)
    add_compile_options(/utf-8 /bigobj)
endif()

option(Z1_BUILD_TESTS "Build unit tests" ON)
option(Z1_BUILD_CLI   "Build the z1-cli headless tool" ON)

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
juce_add_plugin(Z1
    COMPANY_NAME                "Zazart"
    COMPANY_WEBSITE             "https://github.com/"
    BUNDLE_ID                   "com.zazart.z1"
    PLUGIN_MANUFACTURER_CODE    Zazr
    PLUGIN_CODE                 Z1__
    PRODUCT_NAME                "Z1"
    DESCRIPTION                 "Z1 Music Workstation"
    ICON_BIG                    "${CMAKE_SOURCE_DIR}/assets/icon.png"   # z1-snapshot --icon assets/icon.png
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

target_sources(Z1 PRIVATE
    src/plugin/Z1Processor.cpp
    src/plugin/Z1Editor.cpp
    src/ui/PanelControls.cpp
    src/ui/LcdDisplay.cpp
    src/ui/KeyboardView.cpp
    src/ui/PanelView.cpp
    src/ui/AboutBox.cpp)

# Own standalone application: settings in ~/Library/Application Support/Zazart/Z1.
target_sources(Z1_Standalone PRIVATE src/plugin/Z1StandaloneApp.cpp)
target_compile_definitions(Z1_Standalone PRIVATE JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)

target_compile_definitions(Z1 PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Z1
    PRIVATE
        z1_core
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(Z1_BUILD_CLI)
    add_subdirectory(tools/z1-cli)
    add_subdirectory(tools/z1-snapshot)
    add_subdirectory(tools/z1-bench)
endif()

if(Z1_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
