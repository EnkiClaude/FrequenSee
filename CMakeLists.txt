cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

project(FrequenSee VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AF_BUILD_TESTS "Build the DSP self-test / UI snapshot tool" OFF)
option(AF_COPY_AFTER_BUILD "Install the plugin into the user plugin folders after building" OFF)

# JUCE: use a local checkout with -DAF_JUCE_PATH=/path/to/JUCE, otherwise fetch it.
set(AF_JUCE_PATH "" CACHE PATH "Path to an existing JUCE checkout (optional)")
if(AF_JUCE_PATH)
    add_subdirectory("${AF_JUCE_PATH}" juce EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

set(AF_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND AF_FORMATS AU)
endif()

juce_add_plugin(FrequenSee
    PRODUCT_NAME "FrequenSee"
    COMPANY_NAME "EnkiClaude"
    BUNDLE_ID "com.enkiclaude.frequensee"
    PLUGIN_MANUFACTURER_CODE Enki
    PLUGIN_CODE Frsy
    FORMATS ${AF_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD ${AF_COPY_AFTER_BUILD})

set(AF_SOURCES
    src/PluginProcessor.cpp
    src/PluginEditor.cpp)

target_sources(FrequenSee PRIVATE ${AF_SOURCES})
target_include_directories(FrequenSee PRIVATE src)

set(AF_DEFINITIONS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_compile_definitions(FrequenSee PUBLIC ${AF_DEFINITIONS} JUCE_MODAL_LOOPS_PERMITTED=0)

target_link_libraries(FrequenSee
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(AF_BUILD_TESTS)
    juce_add_console_app(FrequenSeeTests PRODUCT_NAME "FrequenSeeTests")
    target_sources(FrequenSeeTests PRIVATE ${AF_SOURCES} tests/Tests.cpp)
    target_include_directories(FrequenSeeTests PRIVATE src)
    target_compile_definitions(FrequenSeeTests PRIVATE ${AF_DEFINITIONS} AF_TEST_BUILD=1
        JUCE_MODAL_LOOPS_PERMITTED=1)   # the live benchmark runs the message loop itself
    target_link_libraries(FrequenSeeTests PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
