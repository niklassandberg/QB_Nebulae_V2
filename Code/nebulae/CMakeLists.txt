cmake_minimum_required(VERSION 3.16)
project(nebulae CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
add_compile_options(-Wall -Wextra)
# ccache, when installed and not chosen already (the Pi's build scripts do).
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

# The port (W): no hardware, everything outside goes through nebio_api.h.
add_library(nebport STATIC
    src/util/textnum.cpp
    src/util/textfile.cpp
    src/util/fatal.cpp
    src/util/globals.cpp
    src/util/classlogger.cpp
    src/config/configsettings.cpp
    src/config/nconfig.cpp
    src/host/nebio.cpp
    src/controls/inputs.cpp
    src/controls/control.cpp
    src/controls/digitaldata.cpp
    src/controls/encoderpages.cpp
    src/config/settings.cpp
    src/util/wavewriter.cpp
    src/host/nebmixer.cpp
    src/config/nebconfig.cpp
    src/controls/buttoncombos.cpp
    src/controls/controlhandler.cpp
    src/controls/controlhandlerEncoders.cpp
    src/controls/controlhandlerCsound.cpp
    src/engines/conductor.cpp
    src/host/filehandler.cpp
    src/ui/configpage.cpp
    src/ui/ui.cpp
    src/config/livemode.cpp
    src/host/nebulaehost.cpp
    src/config/bootinstr.cpp
    src/engines/engineoptions.cpp
    src/engines/engine.cpp
    src/engines/scengine.cpp
    src/engines/pdengine.cpp
    src/engines/programengine.cpp
    src/engines/csoundengine.cpp
    src/engines/engineset.cpp
    src/enginemix/enginefader.cpp
    src/nebulae.cpp
    src/ui/loopprofile.cpp
    src/controls/calibration.cpp
    src/engines/pdconvert.cpp
    src/engines/csoundlib.cpp
    src/util/logger.cpp
    src/controls/controlhandlerSC.cpp)
target_include_directories(nebport PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(nebport PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

# The tests: not on the Pi (build_nebulae.sh), where only the programs are built.
option(NEB_TESTS "Build the tests" ON)
if(NEB_TESTS)

# Runs a scenario against Nebulae and writes or checks its trace.
add_executable(scenario_runner tests/cpp/runner.cpp tests/cpp/value.cpp)
target_link_libraries(scenario_runner PRIVATE nebport)

# Plain C++ unit tests.
add_executable(unit_tests tests/cpp/unit_tests.cpp tests/cpp/value.cpp)
target_link_libraries(unit_tests PRIVATE nebport)
target_compile_definitions(unit_tests PRIVATE
    NEB_WEB_CONFIGSETTINGS="${CMAKE_CURRENT_SOURCE_DIR}/../web/NebFile/configsettings.py")

# ctest: the unit tests, and every scenario against its expected trace
# (tests/expected/, recorded from the Python originals).
enable_testing()
add_test(NAME unit_tests COMMAND unit_tests)
file(GLOB SCENARIOS ${CMAKE_CURRENT_SOURCE_DIR}/tests/scenarios/*.txt)
foreach(sc ${SCENARIOS})
    get_filename_component(name ${sc} NAME_WE)
    add_test(NAME scenario_${name}
             COMMAND scenario_runner ${sc} --expect ${CMAKE_CURRENT_SOURCE_DIR}/tests/expected/${name}.txt
             WORKING_DIRECTORY /tmp)
endforeach()

# ConfigSettings under threads (also run it in a -fsanitize=thread build).
add_executable(thread_tests tests/cpp/thread_tests.cpp)
target_link_libraries(thread_tests PRIVATE nebport)
add_test(NAME thread_tests COMMAND thread_tests)

# 1V/oct: the pitch encoder and CV as the pitch channel gives them.
add_executable(pitch_tests tests/cpp/pitch_tests.cpp tests/cpp/value.cpp)
target_link_libraries(pitch_tests PRIVATE nebport)
add_test(NAME pitch_tests COMMAND pitch_tests)

add_executable(combo_tests tests/cpp/combo_tests.cpp)
target_link_libraries(combo_tests PRIVATE nebport)
add_test(NAME combo_tests COMMAND combo_tests)

# The test builds' input injection (a FIFO: not on Windows).
if(UNIX)
    add_executable(inject_tests tests/cpp/inject_tests.cpp tests/cpp/value.cpp src/host/inject.cpp)
    target_link_libraries(inject_tests PRIVATE nebport)
    add_test(NAME inject_tests COMMAND inject_tests)
endif()

# nebio's input and LED logic, without its hardware (libgpiod, SPI, I2C).
add_executable(nebio_tests ../nebio/tests/nebio_tests.cpp ../nebio/src/inputlogic.cpp
                           ../nebio/src/ledlogic.cpp ../nebio/src/targets.cpp)
target_include_directories(nebio_tests PRIVATE ../nebio/src ../nebio/include)
target_link_libraries(nebio_tests PRIVATE Threads::Threads)
add_test(NAME nebio_tests COMMAND nebio_tests)
endif()

# The programs of the Pi: nebulae, bootleds and check_calibration,
# on nebio (Code/nebio: libgpiod, liblo), libasound and libjack. Skipped where those
# are missing.
find_package(PkgConfig)
if(PkgConfig_FOUND)
    pkg_check_modules(GPIOD IMPORTED_TARGET libgpiod>=2.0)
    pkg_check_modules(LIBLO IMPORTED_TARGET liblo)
    pkg_check_modules(ALSA IMPORTED_TARGET alsa)
    pkg_check_modules(JACK IMPORTED_TARGET jack)
endif()
if(GPIOD_FOUND AND LIBLO_FOUND AND ALSA_FOUND AND JACK_FOUND)
    add_subdirectory(../nebio nebio)
    add_library(nebport_pi STATIC src/host/real_backends.cpp src/host/pihost.cpp src/host/fileloader.cpp
                src/host/stick.cpp src/host/kernelswitch.cpp src/enginemix/jackenginemix.cpp
                src/engines/computepriority.cpp)
    target_link_libraries(nebport_pi PUBLIC nebport nebio PkgConfig::ALSA PkgConfig::JACK)
    foreach(program nebulae bootleds check_calibration)
        add_executable(${program} src/main_${program}.cpp)
        target_link_libraries(${program} PRIVATE nebport_pi)
    endforeach()
    # Test builds: the panel's inputs from a script (inject.h). Never in a release.
    option(NEB_INJECT "Inputs injected from /tmp/neb_inject (tests only)" OFF)
    if(NEB_INJECT)
        target_sources(nebulae PRIVATE src/host/inject.cpp)
        target_compile_definitions(nebulae PRIVATE NEB_INJECT)
    endif()
else()
    message(STATUS "No libgpiod, liblo, alsa or jack: the Pi programs are not built")
endif()
