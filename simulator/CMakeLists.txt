cmake_minimum_required(VERSION 3.22)
project(nebulae_sim VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include(FetchContent)
FetchContent_Declare(juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 7.0.12
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(juce)

# The C++ port of Nebulae (cpp_port), without its Linux backends.
set(PORT ${CMAKE_CURRENT_SOURCE_DIR}/../cpp_port/src)
add_library(nebport_sim STATIC
    ${PORT}/pyvalue.cpp
    ${PORT}/textfile.cpp
    ${PORT}/fatal.cpp
    ${PORT}/globals.cpp
    ${PORT}/classlogger.cpp
    ${PORT}/configsettings.cpp
    ${PORT}/nconfig.cpp
    ${PORT}/nebio.cpp
    ${PORT}/inputs.cpp
    ${PORT}/control.cpp
    ${PORT}/digitaldata.cpp
    ${PORT}/encoderpages.cpp
    ${PORT}/settings.cpp
    ${PORT}/wavewriter.cpp
    ${PORT}/nebmixer.cpp
    ${PORT}/nebconfig.cpp
    ${PORT}/controlhandler.cpp
    ${PORT}/controlhandlerEncoders.cpp
    ${PORT}/controlhandlerSC.cpp
    ${PORT}/conductor.cpp
    ${PORT}/filehandler.cpp
    ${PORT}/scripts.cpp
    ${PORT}/ui.cpp
    ${PORT}/nebulae.cpp
    ${PORT}/loopprofile.cpp
    ${PORT}/calibration.cpp
    ${PORT}/pdconvert.cpp
    ${PORT}/csoundlib.cpp
    ${PORT}/posix_compat_win.cpp)
target_include_directories(nebport_sim PUBLIC ${PORT})

juce_add_gui_app(NebulaeSim PRODUCT_NAME "Nebulae Sim")
target_sources(NebulaeSim PRIVATE
    src/Main.cpp
    src/SimNebio.cpp
    src/Panel.cpp
    src/NebulaeThread.cpp
    src/SimHost.cpp
    src/Platform.cpp)
target_compile_definitions(NebulaeSim PRIVATE
    JUCE_WEB_BROWSER=0
    NEB_REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/.."
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:NebulaeSim,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:NebulaeSim,JUCE_VERSION>")
target_link_libraries(NebulaeSim PRIVATE
    nebport_sim
    juce::juce_gui_basics
    juce::juce_osc
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
if(MINGW)
    # One exe that runs without MSYS2's runtime DLLs on the PATH.
    target_link_options(NebulaeSim PRIVATE -static)
endif()
if(WIN32)
    target_link_libraries(NebulaeSim PRIVATE iphlpapi)
endif()
