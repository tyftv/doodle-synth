# Knob + sound-quality audit for the Doodle Synth engine (not part of the plugin build).
#   cmake -S tools/audit -B build-audit -DCMAKE_BUILD_TYPE=Release && cmake --build build-audit
#   ./build-audit/Audit_artefacts/Release/Audit ui/default.json audit     # every knob: does it change the sound?
#   ./build-audit/Audit_artefacts/Release/Audit ui/default.json quality   # aliasing, zipper noise, mono tightness, volume
#   ./build-audit/Audit_artefacts/Release/Audit ui/default.json robust    # extreme settings, odd block sizes, reverb tail
cmake_minimum_required(VERSION 3.22)
project(Audit VERSION 0.1)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.9 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)
juce_add_console_app(Audit)
target_sources(Audit PRIVATE main.cpp)
target_include_directories(Audit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../Source)
target_compile_definitions(Audit PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(Audit PRIVATE juce::juce_dsp juce::juce_audio_processors juce::juce_audio_formats)
