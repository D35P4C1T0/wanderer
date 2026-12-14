cmake_minimum_required(VERSION 3.22)
project(Wanderer VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(formats VST3)
if(APPLE)
    list(APPEND formats AU)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND formats LV2)
endif()

# A cross-built manifest helper must run on the target OS.
set(auto_manifest TRUE)
if(CMAKE_CROSSCOMPILING)
    set(auto_manifest FALSE)
endif()

juce_add_plugin(Wanderer
    COMPANY_NAME "Wanderer Audio"
    BUNDLE_ID audio.wanderer.saturation
    PLUGIN_MANUFACTURER_CODE Wndr PLUGIN_CODE WSat
    PRODUCT_NAME "Wanderer Saturation"
    FORMATS ${formats}
    LV2URI "https://wanderer.audio/plugins/saturation"
    VST3_AUTO_MANIFEST ${auto_manifest}
    VST3_CATEGORIES Fx Distortion)
target_sources(Wanderer PRIVATE Plugin.cpp)
if(MSVC)
    set_source_files_properties(Plugin.cpp PROPERTIES COMPILE_OPTIONS "/fp:strict")
else()
    set_source_files_properties(Plugin.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()
target_compile_definitions(Wanderer PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(Wanderer PRIVATE juce::juce_audio_processors juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)
if(APPLE)
    foreach(format VST3 AU)
        add_custom_command(TARGET Wanderer_${format} POST_BUILD
            COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:Wanderer_${format}>" VERBATIM)
    endforeach()
endif()

option(WANDERER_TESTS "Build plugin checks" OFF)
if(WANDERER_TESTS)
    juce_add_console_app(WandererCheck PRODUCT_NAME "Wanderer Check")
    target_sources(WandererCheck PRIVATE tests/PluginCheck.cpp)
    target_link_libraries(WandererCheck PRIVATE Wanderer juce::juce_audio_processors)
    enable_testing()
    add_test(NAME plugin COMMAND WandererCheck)
endif()
