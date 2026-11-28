cmake_minimum_required(VERSION 3.20)
project(arcanum LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# JSON: системный nlohmann_json, если установлен, иначе зафиксированная версия из интернета.
find_package(nlohmann_json 3.2.0 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
  FetchContent_MakeAvailable(json)
endif()

# FFT, WAV и сокеты свои (без FFTW/libsndfile/Asio): проект собирается одинаково
# на macOS, Windows и Linux без установки библиотек.
add_library(arcanum_core
  src/audio/wav.cpp
  src/audio/udp_receiver.cpp
  src/audio/serial_frames.cpp
  src/net/serial_port.cpp
  src/dsp/fft.cpp
  src/localization/gcc_phat.cpp
  src/localization/clap_localizer.cpp
  src/config/config.cpp
  src/ranging/range_client.cpp
  src/ranging/range_scanner.cpp
  src/ranging/scan_io.cpp
  src/ranging/change_detector.cpp
  src/ranging/plan_svg.cpp)
target_include_directories(arcanum_core PUBLIC include)
target_link_libraries(arcanum_core PUBLIC nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(arcanum_core PUBLIC ws2_32)
endif()
if(MSVC)
  target_compile_options(arcanum_core PUBLIC /W4)
else()
  target_compile_options(arcanum_core PUBLIC -Wall -Wextra)
endif()

add_executable(record_wav src/apps/record_wav.cpp)
target_link_libraries(record_wav PRIVATE arcanum_core)
add_executable(range_cli src/apps/range_cli.cpp)
target_link_libraries(range_cli PRIVATE arcanum_core)
add_executable(arcanum_serial src/apps/arcanum_serial.cpp)
target_link_libraries(arcanum_serial PRIVATE arcanum_core)
add_executable(analyze_wav src/apps/analyze_wav.cpp)
target_link_libraries(analyze_wav PRIVATE arcanum_core)

option(ARCANUM_BUILD_TESTS "Build unit tests" ON)
if(ARCANUM_BUILD_TESTS)
  enable_testing()
  find_package(GTest QUIET)
  if(NOT GTest_FOUND)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
  endif()
  add_executable(core_tests tests/core_tests.cpp tests/range_tests.cpp tests/serial_tests.cpp)
  target_link_libraries(core_tests PRIVATE arcanum_core GTest::gtest_main)
  target_compile_definitions(core_tests PRIVATE ARCANUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME core_tests COMMAND core_tests)
endif()
