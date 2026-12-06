cmake_minimum_required(VERSION 3.22)
project(OrbitBoardFX VERSION 0.8.0 LANGUAGES C CXX)
set(ORBIT_JUCE_DIR "" CACHE PATH "Path to a JUCE 8 source checkout")
if(NOT EXISTS "${ORBIT_JUCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Set ORBIT_JUCE_DIR to your JUCE 8 source tree")
endif()
add_subdirectory("${ORBIT_JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
juce_add_plugin(OrbitBoardFX
    COMPANY_NAME "Auraframe Labs"
    BUNDLE_ID com.auraframelabs.orbitboardfx
    PLUGIN_MANUFACTURER_CODE AuFr
    PLUGIN_CODE OBfx
    FORMATS VST3
    PRODUCT_NAME "Orbit Board FX"
    VST3_CATEGORIES Fx
    VST3_AUTO_MANIFEST FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(OrbitBoardFX PRIVATE Plugin.cpp)
target_compile_features(OrbitBoardFX PRIVATE cxx_std_17)
target_compile_definitions(OrbitBoardFX PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(OrbitBoardFX PRIVATE juce::juce_audio_processors juce::juce_gui_basics
    PUBLIC juce::juce_recommended_config_flags)
