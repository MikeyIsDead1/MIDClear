cmake_minimum_required(VERSION 3.22)
project(MIDClear VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE (GPLv3 route): use a local copy if -DJUCE_LOCAL_PATH=... is given, otherwise download it.
if(JUCE_LOCAL_PATH)
    add_subdirectory(${JUCE_LOCAL_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.8
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

# RNNoise (BSD-3-Clause), vendored with a few small additions - see third_party/rnnoise and NOTICE.txt
add_library(rnnoise STATIC
    third_party/rnnoise/src/denoise.c
    third_party/rnnoise/src/celt_lpc.c
    third_party/rnnoise/src/kiss_fft.c
    third_party/rnnoise/src/pitch.c
    third_party/rnnoise/src/rnn.c
    third_party/rnnoise/src/rnn_data.c)
target_include_directories(rnnoise PUBLIC third_party/rnnoise/include PRIVATE third_party/rnnoise/src)
target_compile_definitions(rnnoise PRIVATE _USE_MATH_DEFINES RNNOISE_EXPORT=)
set_target_properties(rnnoise PROPERTIES POSITION_INDEPENDENT_CODE ON C_STANDARD 99)

# the processing chain, independent of any plugin API
add_library(midclear_engine STATIC Source/NoiseEngine.cpp Source/NoiseEngine.h Source/Resampler.h)
target_include_directories(midclear_engine PUBLIC Source)
target_compile_definitions(midclear_engine PUBLIC RNNOISE_EXPORT=)
target_link_libraries(midclear_engine PUBLIC rnnoise)
set_target_properties(midclear_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

juce_add_plugin(MIDClear
    COMPANY_NAME "MikeyIsDead DSP U.K."
    PLUGIN_MANUFACTURER_CODE Mids
    PLUGIN_CODE Mclr
    FORMATS VST3
    PRODUCT_NAME "MIDClear"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx Restoration
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(MIDClear PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/Crayon.h)

target_compile_definitions(MIDClear PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(MIDClear
    PRIVATE
        juce::juce_audio_utils
        midclear_engine
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

# Optional headless tests (not needed to use the plugin)
option(MIDCLEAR_BUILD_TESTS "Build the tests" OFF)
if(MIDCLEAR_BUILD_TESTS)
    add_executable(MIDClearCoreTest Tests/EngineCore.cpp)
    target_link_libraries(MIDClearCoreTest PRIVATE midclear_engine)

    juce_add_console_app(MIDClearPluginTest PRODUCT_NAME "MIDClearPluginTest")
    target_sources(MIDClearPluginTest PRIVATE
        Tests/PluginTest.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp)
    target_compile_definitions(MIDClearPluginTest PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_include_directories(MIDClearPluginTest PRIVATE Source)
    target_link_libraries(MIDClearPluginTest PRIVATE juce::juce_audio_utils midclear_engine juce::juce_recommended_config_flags)
endif()
