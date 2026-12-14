cmake_minimum_required(VERSION 3.20)
project(JamTUI VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(JAMTUI_BUILD_APP   "Build the application (needs libcurl/OpenSSL, Boost, an audio backend)" ON)
option(JAMTUI_BUILD_TESTS "Build unit tests (Catch2)" ON)
option(JAMTUI_SYSTEM_CURL "Use the system libcurl for cpr instead of building curl from source" OFF)
set(JAMTUI_SANITIZE "" CACHE STRING
    "Build with sanitizers (GCC/Clang), e.g. address,undefined or thread. Empty = off. Use a separate build dir.")

# Sanitizers check the program while it runs: AddressSanitizer catches use-after-free, buffer
# overflows and leaks, UndefinedBehaviorSanitizer catches UB (signed overflow, bad casts...),
# ThreadSanitizer catches data races. Set globally so dependencies are instrumented too.
if(JAMTUI_SANITIZE)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "JAMTUI_SANITIZE needs GCC or Clang")
  endif()
  add_compile_options(-fsanitize=${JAMTUI_SANITIZE} -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=${JAMTUI_SANITIZE})
endif()

include(FetchContent)
find_package(Threads REQUIRED)

# Warnings for our own code only.
add_library(jamtui_warnings INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # -Wno-missing-field-initializers: aggregates like Track{id, title, ...} may leave trailing
  # members (cover_url) at their defaults on purpose.
  target_compile_options(jamtui_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wno-missing-field-initializers)
elseif(MSVC)
  target_compile_options(jamtui_warnings INTERFACE /W4)
endif()

# ---------------------------------------------------------------------------
# nlohmann/json - JSON parsing (needed by the core library)
# ---------------------------------------------------------------------------
FetchContent_Declare(nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG        v3.11.3
  GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(nlohmann_json)

# ---------------------------------------------------------------------------
# jamtui_core: pure logic. NO network, NO audio, NO threads, NO Boost.
# Everything here is unit-tested in isolation.
# ---------------------------------------------------------------------------
add_library(jamtui_core STATIC
  src/core/play_queue.cpp
  src/core/track_filter.cpp
  src/core/parsing.cpp
  src/core/spectrum.cpp
  src/core/image.cpp
  src/core/config_text.cpp
  src/core/library.cpp
  src/core/lyrics.cpp
  src/core/icy.cpp)
target_include_directories(jamtui_core PUBLIC include)
target_compile_features(jamtui_core PUBLIC cxx_std_23)
target_link_libraries(jamtui_core PUBLIC nlohmann_json::nlohmann_json PRIVATE jamtui_warnings)

# ---------------------------------------------------------------------------
# jamtui_app: AppController (state, queue, rules). Depends only on core: the sound card and the
# thread pool are injected through the ports in core/ports.hpp, so it is unit-tested with fakes.
# ---------------------------------------------------------------------------
add_library(jamtui_app STATIC src/app/AppController.cpp)
target_link_libraries(jamtui_app PUBLIC jamtui_core Threads::Threads PRIVATE jamtui_warnings)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(JAMTUI_BUILD_TESTS)
  FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG        v3.5.4
    GIT_SHALLOW    TRUE)
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)

  include(CTest)
  include(Catch)

  add_executable(jamtui_tests
    tests/test_queue.cpp
    tests/test_track.cpp
    tests/test_state_provider.cpp
    tests/test_parsing.cpp
    tests/test_controller.cpp
    tests/test_visuals.cpp
    tests/test_library.cpp)
  target_link_libraries(jamtui_tests PRIVATE jamtui_core jamtui_app Catch2::Catch2WithMain jamtui_warnings)
  catch_discover_tests(jamtui_tests)
endif()

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
if(JAMTUI_BUILD_APP)
  if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)  # use BoostConfig.cmake shipped with Boost (silences the dev warning)
  endif()
  find_package(Boost 1.74 REQUIRED COMPONENTS program_options)  # Asio is header-only (Boost::headers)

  # --- cpr: HTTPS client (needs OpenSSL dev files; curl is built from source unless JAMTUI_SYSTEM_CURL) ---
  set(CPR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  if(JAMTUI_SYSTEM_CURL)
    set(CPR_USE_SYSTEM_CURL ON CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(cpr
    GIT_REPOSITORY https://github.com/libcpr/cpr.git
    GIT_TAG        1.10.5
    GIT_SHALLOW    TRUE)

  # --- FTXUI: terminal UI ---
  set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(ftxui
    GIT_REPOSITORY https://github.com/ArthurSonzogni/FTXUI.git
    GIT_TAG        v6.1.9
    GIT_SHALLOW    TRUE)

  # --- miniaudio: single header, fetched without running its own CMake ---
  FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG        0.11.21
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  this-dir-does-not-exist)

  FetchContent_MakeAvailable(cpr ftxui miniaudio)

  # --- stb_image: single header for decoding album covers (JPEG/PNG), pinned by commit and hash ---
  set(JAMTUI_STB_DIR ${CMAKE_BINARY_DIR}/_deps/stb)
  if(NOT EXISTS ${JAMTUI_STB_DIR}/stb_image.h)
    file(DOWNLOAD
      https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/stb_image.h
      ${JAMTUI_STB_DIR}/stb_image.h
      EXPECTED_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
      TLS_VERIFY ON)
  endif()

  # Network layer: providers (Jamendo, Deezer) on top of cpr.
  add_library(jamtui_net STATIC
    src/net/http.cpp
    src/net/JamendoProvider.cpp
    src/net/DeezerProvider.cpp
    src/net/AnyProvider.cpp
    src/net/cover.cpp
    src/net/IcyStream.cpp
    src/net/RadioProvider.cpp
    src/net/lyrics.cpp)
  target_include_directories(jamtui_net SYSTEM PRIVATE ${JAMTUI_STB_DIR})
  target_link_libraries(jamtui_net PUBLIC jamtui_core PRIVATE cpr::cpr jamtui_warnings)

  # Audio layer: miniaudio wrapper. The big header is a SYSTEM include so its warnings stay quiet.
  add_library(jamtui_audio STATIC src/audio/AudioPlayer.cpp)
  target_include_directories(jamtui_audio SYSTEM PRIVATE ${miniaudio_SOURCE_DIR})
  target_link_libraries(jamtui_audio PUBLIC jamtui_core PRIVATE Threads::Threads ${CMAKE_DL_LIBS} jamtui_warnings)

  # Runtime: Boost.Asio timer + worker pool.
  add_library(jamtui_runtime STATIC src/runtime/Scheduler.cpp)
  target_include_directories(jamtui_runtime PUBLIC include)
  target_link_libraries(jamtui_runtime PUBLIC Boost::headers Threads::Threads PRIVATE jamtui_warnings)

  # Terminal UI (FTXUI): reads Snapshot, calls AppController; no logic of its own.
  add_library(jamtui_ui STATIC src/ui/MainWindow.cpp src/ui/Theme.cpp src/ui/Visuals.cpp)
  target_link_libraries(jamtui_ui PUBLIC jamtui_app PRIVATE
    ftxui::screen ftxui::dom ftxui::component jamtui_warnings)

  add_executable(jamtui src/main.cpp)
  target_link_libraries(jamtui PRIVATE
    jamtui_core jamtui_app jamtui_net jamtui_audio jamtui_runtime jamtui_ui
    Boost::program_options
    jamtui_warnings)
endif()
