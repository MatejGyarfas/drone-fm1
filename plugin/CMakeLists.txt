# SPDX-License-Identifier: GPL-3.0-only
# DRONE as a VST3 plugin: the firmware (../firmware/src/dinghy.c) behind plugin/drone_core.h, in a JUCE shell.
#   cmake -S plugin -B build/plugin -DCMAKE_BUILD_TYPE=Release && cmake --build build/plugin -j8
#   -> build/plugin/Drone_artefacts/Release/VST3/DRONE.vst3
cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
project(Drone VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.15 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(Drone
    COMPANY_NAME "DRONE"
    PLUGIN_MANUFACTURER_CODE Drne
    PLUGIN_CODE Drn1
    FORMATS VST3
    PRODUCT_NAME "DRONE"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(Drone PRIVATE PluginProcessor.cpp drone_core.c)
set_source_files_properties(drone_core.c PROPERTIES COMPILE_OPTIONS "-w")
target_include_directories(Drone PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ../firmware/hal ../firmware/src ../firmware/gen)
target_compile_definitions(Drone PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(Drone PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

# a check, not part of the plugin: loads the built DRONE.vst3 as a host would, plays it, saves a picture of its window
#   build/plugin/DroneHostTest_artefacts/Release/DroneHostTest <DRONE.vst3> <out.wav> <out.png>
juce_add_console_app(DroneHostTest PRODUCT_NAME "DroneHostTest")
target_sources(DroneHostTest PRIVATE host_test.cpp)
target_compile_definitions(DroneHostTest PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DroneHostTest PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

# another check: the plugin's own window, drawn without a host (a host's snapshot cannot see into it)
#   build/plugin/DroneWindowTest_artefacts/Release/DroneWindowTest out.png
juce_add_console_app(DroneWindowTest PRODUCT_NAME "DroneWindowTest")
target_sources(DroneWindowTest PRIVATE window_test.cpp PluginProcessor.cpp drone_core.c)
target_include_directories(DroneWindowTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ../firmware/hal ../firmware/src ../firmware/gen)
target_compile_definitions(DroneWindowTest PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DroneWindowTest PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
