cmake_minimum_required(VERSION 3.22)
project(ArabicTuner VERSION 0.1.0)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

FetchContent_Declare(
    rubberband
    GIT_REPOSITORY https://github.com/breakfastquay/rubberband.git
    GIT_TAG v4.0.0
    GIT_SHALLOW TRUE)
FetchContent_GetProperties(rubberband)
if(NOT rubberband_POPULATED)
    FetchContent_Populate(rubberband)
endif()

juce_add_plugin(ArabicTuner
    COMPANY_NAME "ArabicTuner"
    PLUGIN_MANUFACTURER_CODE Arbt
    PLUGIN_CODE Atun
    FORMATS VST3
    PRODUCT_NAME "Arabic Tuner"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE)

target_sources(ArabicTuner PRIVATE
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    ${rubberband_SOURCE_DIR}/single/RubberBandSingle.cpp)

target_include_directories(ArabicTuner PRIVATE
    ${rubberband_SOURCE_DIR}
    ${rubberband_SOURCE_DIR}/rubberband)

target_compile_features(ArabicTuner PRIVATE cxx_std_17)

target_compile_definitions(ArabicTuner
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    PRIVATE
        USE_BQRESAMPLER
        NO_THREAD_CHECKS
        NO_TIMING
        NOMINMAX)

target_link_libraries(ArabicTuner PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)
