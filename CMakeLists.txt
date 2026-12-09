cmake_minimum_required(VERSION 3.24)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

project(AutoFind VERSION 1.2.3)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # 8 Dec 2026: self-contained Windows build, no VC++ redist needed

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
option(AUTOFIND_COPY_PLUGIN_AFTER_BUILD "Copy built plugins into local plug-in folders" OFF)
option(AUTOFIND_BUILD_TEST "Build the offline test app" OFF)
option(AUTOFIND_BENCH_ONLY "Only build the detection benchmark (fast iteration on the detector)" OFF)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.13
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Signalsmith Stretch 1.4.0 + Signalsmith Linear 0.6.4 (both MIT, vendored unchanged in ThirdParty/, licences alongside).
# Pitch shift (live) and pitch + time stretch (dropped samples). Accelerate on Apple for the FFTs.
add_subdirectory(ThirdParty/signalsmith-linear EXCLUDE_FROM_ALL)
add_subdirectory(ThirdParty/signalsmith-stretch EXCLUDE_FROM_ALL)
foreach(dep signalsmith-stretch signalsmith-linear)
    get_target_property(dep_includes ${dep} INTERFACE_INCLUDE_DIRECTORIES)
    set_target_properties(${dep} PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${dep_includes}")
endforeach()

set(AUTOFIND_DSP_SOURCES Source/Analysis.cpp)

if(AUTOFIND_BENCH_ONLY)
    juce_add_console_app(AutoFindBench PRODUCT_NAME "AutoFindBench")
    target_sources(AutoFindBench PRIVATE Test/BenchMain.cpp ${AUTOFIND_DSP_SOURCES})
    target_compile_definitions(AutoFindBench PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1)
    target_compile_features(AutoFindBench PRIVATE cxx_std_17)
    target_link_libraries(AutoFindBench PRIVATE juce::juce_audio_formats juce::juce_dsp juce::juce_recommended_config_flags)
    return()
endif()

# Audio effect (aufx AFnd Hz99 / VST3 Fx). Stereo (or mono) in/out + an optional stereo SIDE CHAIN input
# (route the music bus in to learn the song key).
juce_add_plugin(AutoFind
    COMPANY_NAME "99Hertz"
    BUNDLE_ID "com.99hertz.autofind"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${AUTOFIND_COPY_PLUGIN_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Hz99
    PLUGIN_CODE AFnd
    FORMATS VST3 AU Standalone
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx "Pitch Shift" Analyzer
    PRODUCT_NAME "AutoFind"
)

juce_add_binary_data(AutoFindData SOURCES
    Resources/Fonts/BarlowCondensed-Bold.ttf
    Resources/Fonts/BarlowCondensed-SemiBold.ttf
    Resources/Fonts/BarlowCondensed-Medium.ttf
    Resources/Fonts/ShareTechMono-Regular.ttf)
set_target_properties(AutoFindData PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(AUTOFIND_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Render.cpp
    ${AUTOFIND_DSP_SOURCES}
    Source/Licence/Licence.cpp
    Source/Licence/tweetnacl.c)
if(APPLE)
    list(APPEND AUTOFIND_SOURCES Source/PromiseDrop.mm)   # Logic region drags (file promises)
else()
    list(APPEND AUTOFIND_SOURCES Source/PromiseDrop_other.cpp)
endif()

target_sources(AutoFind PRIVATE ${AUTOFIND_SOURCES})

target_compile_definitions(AutoFind PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_compile_features(AutoFind PUBLIC cxx_std_17)

target_link_libraries(AutoFind
    PRIVATE AutoFindData juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography signalsmith-stretch
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Offline test: detection on synthetic signals, shift maths, live shift + drop playback, state, free / upgrade gate,
# no allocations in processBlock, UI snapshots, A/B renders, and the Splice benchmark (separate mode). Not shipped.
if(AUTOFIND_BUILD_TEST)
    juce_add_console_app(AutoFindTest PRODUCT_NAME "AutoFindTest")
    target_sources(AutoFindTest PRIVATE Test/Main.cpp ${AUTOFIND_SOURCES})
    target_compile_definitions(AutoFindTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1
        AUTOFIND_TEST=1 JucePlugin_VersionString="1.2.3" JucePlugin_Name="AutoFind" JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_features(AutoFindTest PRIVATE cxx_std_17)
    target_link_libraries(AutoFindTest PRIVATE AutoFindData juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography signalsmith-stretch juce::juce_recommended_config_flags)
endif()
