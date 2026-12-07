cmake_minimum_required(VERSION 3.25)

project(DuncansWatchdog VERSION 0.1.0 LANGUAGES CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "Duncan's Watchdog wird mit MSVC (Visual Studio) gebaut.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statische C-Laufzeit: die fertige .exe braucht keine VC-Redistributable-DLLs.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(DuncansWatchdog WIN32
    src/main.cpp
    src/Common.h
    src/Log.h
    src/Log.cpp
    src/Json.h
    src/Json.cpp
    src/WhitelistManager.h
    src/WhitelistManager.cpp
    src/WatchdogEngine.h
    src/WatchdogEngine.cpp
    src/DogGraphics.h
    src/DogGraphics.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/resource.rc
    src/app.manifest          # CMake bettet das Manifest direkt in die .exe ein
)

target_compile_definitions(DuncansWatchdog PRIVATE
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00
    WATCHDOG_VERSION=L"${PROJECT_VERSION}"
)

target_compile_options(DuncansWatchdog PRIVATE /W4 /utf-8 /permissive- /Zc:__cplusplus)

# Nur Standard-Windows-Bibliotheken.
target_link_libraries(DuncansWatchdog PRIVATE
    advapi32 iphlpapi wintrust crypt32 gdiplus shell32 ole32 user32 gdi32 dwmapi ws2_32 shlwapi
)

set_target_properties(DuncansWatchdog PROPERTIES
    OUTPUT_NAME "DuncansWatchdog"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/bin/Debug"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/bin/Release"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
)
