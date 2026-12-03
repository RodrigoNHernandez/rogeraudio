cmake_minimum_required(VERSION 3.22)

project(Roger VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "" FORCE)
endif()

option(ROGER_BUILD_TESTS "Build the offline engine test" OFF)

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.6
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_binary_data(RogerAssets SOURCES
    Assets/Poppins-Italic.ttf
    Assets/Poppins-SemiBoldItalic.ttf)

juce_add_plugin(Roger
    COMPANY_NAME "Roher Audio"
    PLUGIN_MANUFACTURER_CODE Rohr
    PLUGIN_CODE Rogr
    FORMATS VST3
    BUNDLE_ID com.roheraudio.roger
    PRODUCT_NAME "Roger"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    VST3_CATEGORIES Fx Analyzer
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(Roger PRIVATE
    Source/SpectrumEngine.cpp
    Source/ReferenceData.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(Roger PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Roger
    PRIVATE
        RogerAssets
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(ROGER_BUILD_TESTS)
    juce_add_console_app(EngineTest PRODUCT_NAME "EngineTest")
    target_sources(EngineTest PRIVATE
        Tests/EngineTest.cpp
        Source/SpectrumEngine.cpp
        Source/ReferenceData.cpp)
    target_include_directories(EngineTest PRIVATE Source)
    target_compile_definitions(EngineTest PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)
    target_link_libraries(EngineTest
        PRIVATE juce::juce_dsp juce::juce_audio_formats
        PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(ProcessorTest PRODUCT_NAME "ProcessorTest")
    target_sources(ProcessorTest PRIVATE
        Tests/ProcessorTest.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/SpectrumEngine.cpp
        Source/ReferenceData.cpp)
    target_include_directories(ProcessorTest PRIVATE Source)
    target_compile_definitions(ProcessorTest PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0)
    target_link_libraries(ProcessorTest
        PRIVATE RogerAssets juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
