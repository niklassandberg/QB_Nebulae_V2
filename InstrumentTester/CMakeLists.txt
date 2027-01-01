cmake_minimum_required(VERSION 3.22)
project(instrument_tester VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ccache, when installed, keeps compiled files across new or emptied build
# folders (MSYS2: mingw-w64-ucrt-x86_64-ccache).
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

include(FetchContent)
FetchContent_Declare(juce
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 7.0.12
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(juce)

# Nebulae (Code/nebulae), without its Linux backends.
set(PORT ${CMAKE_CURRENT_SOURCE_DIR}/../Code/nebulae/src)
add_library(nebport_sim STATIC
    ${PORT}/util/textnum.cpp
    ${PORT}/util/textfile.cpp
    ${PORT}/util/fatal.cpp
    ${PORT}/util/globals.cpp
    ${PORT}/util/classlogger.cpp
    ${PORT}/config/configsettings.cpp
    ${PORT}/config/nconfig.cpp
    ${PORT}/host/nebio.cpp
    ${PORT}/controls/inputs.cpp
    ${PORT}/controls/control.cpp
    ${PORT}/controls/digitaldata.cpp
    ${PORT}/controls/encoderpages.cpp
    ${PORT}/config/settings.cpp
    ${PORT}/util/wavewriter.cpp
    ${PORT}/host/nebmixer.cpp
    ${PORT}/config/nebconfig.cpp
    ${PORT}/controls/buttoncombos.cpp
    ${PORT}/controls/controlhandler.cpp
    ${PORT}/controls/controlhandlerEncoders.cpp
    ${PORT}/controls/controlhandlerCsound.cpp
    ${PORT}/controls/controlhandlerSC.cpp
    ${PORT}/engines/conductor.cpp
    ${PORT}/host/filehandler.cpp
    ${PORT}/ui/configpage.cpp
    ${PORT}/ui/ui.cpp
    ${PORT}/config/livemode.cpp
    ${PORT}/host/nebulaehost.cpp
    ${PORT}/config/bootinstr.cpp
    ${PORT}/engines/engineoptions.cpp
    ${PORT}/engines/engine.cpp
    ${PORT}/engines/scengine.cpp
    ${PORT}/engines/pdengine.cpp
    ${PORT}/engines/programengine.cpp
    ${PORT}/engines/csoundengine.cpp
    ${PORT}/engines/engineset.cpp
    ${PORT}/enginemix/enginefader.cpp
    ${PORT}/nebulae.cpp
    ${PORT}/ui/loopprofile.cpp
    ${PORT}/controls/calibration.cpp
    ${PORT}/engines/pdconvert.cpp
    ${PORT}/engines/csoundlib.cpp
    ${PORT}/host/posix_compat_win.cpp)
target_include_directories(nebport_sim PUBLIC ${PORT})

juce_add_gui_app(InstrumentTester PRODUCT_NAME "Nebulae Instrument Tester")
target_sources(InstrumentTester PRIVATE
    src/Main.cpp
    src/SimNebio.cpp
    ../Code/nebio/src/targets.cpp
    src/Panel.cpp
    src/NebulaeThread.cpp
    src/SimHost.cpp
    src/Platform.cpp)
target_compile_definitions(InstrumentTester PRIVATE
    JUCE_WEB_BROWSER=0
    NEB_REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/.."
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:InstrumentTester,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:InstrumentTester,JUCE_VERSION>")
target_link_libraries(InstrumentTester PRIVATE
    nebport_sim
    juce::juce_gui_basics
    juce::juce_osc
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
if(MINGW)
    # One exe that runs without MSYS2's runtime DLLs on the PATH.
    target_link_options(InstrumentTester PRIVATE -static)
endif()
if(WIN32)
    target_link_libraries(InstrumentTester PRIVATE iphlpapi)
endif()
