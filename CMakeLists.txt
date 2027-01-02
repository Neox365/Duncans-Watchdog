cmake_minimum_required(VERSION 3.25)

project(DuncansWatchdog VERSION 0.4.8 LANGUAGES CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "Duncan's Watchdog wird mit MSVC (Visual Studio) gebaut.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statische C-Laufzeit: die fertige .exe braucht keine VC-Redistributable-DLLs.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Programm-Icon beim Bauen aus der Hunde-Vektorgrafik erzeugen
add_executable(IconErzeugen tools/IconErzeugen.cpp src/DogGraphics.cpp)
target_include_directories(IconErzeugen PRIVATE src)
target_compile_definitions(IconErzeugen PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(IconErzeugen PRIVATE /utf-8)
target_link_libraries(IconErzeugen PRIVATE gdiplus ole32 user32 gdi32)

set(HUND_ICON "${CMAKE_BINARY_DIR}/generiert/hund.ico")
add_custom_command(OUTPUT "${HUND_ICON}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/generiert"
    COMMAND IconErzeugen "${HUND_ICON}"
    DEPENDS IconErzeugen
    VERBATIM)
set_source_files_properties(src/resource.rc PROPERTIES OBJECT_DEPENDS "${HUND_ICON}")

add_executable(DuncansWatchdog WIN32
    "${HUND_ICON}"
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
    src/Geraete.h
    src/Prozessliste.h
    src/Geraete.cpp
    src/Installer.h
    src/Installer.cpp
    src/Herkunft.h
    src/Herkunft.cpp
    src/Befehle.h
    src/Befehle.cpp
    src/Quarantaene.h
    src/Quarantaene.cpp
    src/UpdateSchluessel.h
    src/Updater.h
    src/Updater.cpp
    src/MainWindowHilfe.cpp
    src/Erklaerung.h
    src/Erklaerung.cpp
    src/Statistik.h
    src/Statistik.cpp
    src/Hash.h
    src/Hash.cpp
    src/Verstecke.h
    src/Verstecke.cpp
    src/Wachposten.h
    src/Wachposten.cpp
    src/MainWindowGassi.cpp
    src/MainWindowRundgang.cpp
    src/MainWindowSchnueffeln.cpp
    src/Schnueffler.h
    src/Schnueffler.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/MainWindowIntern.h
    src/MainWindowBausteine.cpp
    src/MainWindowAnsichten.cpp
    src/MainWindowDialoge.cpp
    src/MainWindowStatus.cpp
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
    advapi32 iphlpapi wintrust crypt32 gdiplus shell32 ole32 user32 gdi32 dwmapi ws2_32 shlwapi taskschd oleaut32 bcrypt winhttp version netapi32 wbemuuid
)
target_include_directories(DuncansWatchdog PRIVATE "${CMAKE_BINARY_DIR}/generiert")

target_link_options(DuncansWatchdog PRIVATE /DEPENDENTLOADFLAG:0x800)

set_target_properties(DuncansWatchdog PROPERTIES
    OUTPUT_NAME "DuncansWatchdog"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/bin/Debug"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/bin/Release"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
)
