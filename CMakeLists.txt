cmake_minimum_required(VERSION 3.20)

# Verified host target environment (Task 1):
#   Cyberpunk 2077 2.50 (FileVersion: 3.0.88.46235)
#   RED4ext v1.31.1 | RadioXL v0.11.0 | AudioXL v0.11.1 | Codeware v1.21.6
#   Runtime compatibility: RED4EXT_RUNTIME_INDEPENDENT
project(YandexWave VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(YANDEX_WAVE_BUILD_PLUGIN "Build the RED4ext YandexWave.dll plugin" OFF)

if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/nlohmann_json/CMakeLists.txt")
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install OFF CACHE BOOL "" FORCE)
    add_subdirectory(
        "${CMAKE_SOURCE_DIR}/third_party/nlohmann_json"
        "${CMAKE_BINARY_DIR}/third_party/nlohmann_json"
        EXCLUDE_FROM_ALL
    )
else()
    include(FetchContent)
    FetchContent_Declare(
        nlohmann_json
        GIT_REPOSITORY https://github.com/nlohmann/json.git
        GIT_TAG v3.11.3
        GIT_SHALLOW TRUE
    )
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/third_party/Catch2/CMakeLists.txt")
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    add_subdirectory(
        "${CMAKE_SOURCE_DIR}/third_party/Catch2"
        "${CMAKE_BINARY_DIR}/third_party/Catch2"
        EXCLUDE_FROM_ALL
    )
else()
    include(FetchContent)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.7.1
        GIT_SHALLOW TRUE
    )
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(Catch2)
endif()

add_library(yandex_wave_core STATIC
    src/core/Config.cpp
    src/core/Logger.cpp
    src/core/YandexProtocol.cpp
    src/core/YandexMusicClient.cpp
    src/core/Mp3FrameSanitizer.cpp
    src/core/AudioStreamServer.cpp
    src/core/WaveController.cpp
)

target_include_directories(yandex_wave_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_features(yandex_wave_core PUBLIC cxx_std_20)

target_compile_definitions(yandex_wave_core
    PUBLIC
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(yandex_wave_core
        PUBLIC
            /utf-8
        PRIVATE
            /W4
    )
endif()

target_link_libraries(yandex_wave_core
    PUBLIC
        nlohmann_json::nlohmann_json
        winhttp
        ws2_32
        bcrypt
)

if(YANDEX_WAVE_BUILD_PLUGIN)
    message(STATUS "YANDEX_WAVE_BUILD_PLUGIN is enabled (plugin target will be wired in Task 6).")
endif()

enable_testing()

add_executable(yandex_wave_tests
    tests/test_config_logger.cpp
    tests/test_yandex_protocol.cpp
    tests/test_yandex_client.cpp
    tests/test_mp3_and_stream_server.cpp
    tests/test_wave_controller.cpp
)

target_link_libraries(yandex_wave_tests
    PRIVATE
        yandex_wave_core
        Catch2::Catch2WithMain
)

if(MSVC)
    target_compile_options(yandex_wave_tests PRIVATE /W4)
endif()

include(Catch)
catch_discover_tests(yandex_wave_tests)
