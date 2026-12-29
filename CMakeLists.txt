cmake_minimum_required(VERSION 3.24)
project(KaishonDesktopHUD VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT (/MT) on MSVC so KaishonHUD.exe has zero external DLL / VC++ Redistributable dependencies.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)
cmake_policy(SET CMP0135 NEW)

# Pinned nlohmann/json v3.11.3 (single-header include archive)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/include.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

add_library(kaishon_json INTERFACE)
target_include_directories(kaishon_json INTERFACE "${nlohmann_json_SOURCE_DIR}/include")

# Pure cross-platform core logic library (compiled & unit-tested on both Windows and Linux).
add_library(kaishon_core STATIC
    src/core/config.cpp
    src/core/taskbar_manager.cpp
    src/telemetry/top_process_calc.cpp
    src/audio/fft.cpp
    src/audio/playlist.cpp
    src/widgets/dock_math.cpp
)
target_include_directories(kaishon_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(kaishon_core PUBLIC kaishon_json)

if(MSVC)
    target_compile_options(kaishon_core PRIVATE /W4 /O2 /Gy /utf-8 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /DUNICODE /D_UNICODE)
else()
    target_compile_options(kaishon_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Windows native executable (KaishonHUD.exe)
if(WIN32)
    # Pinned miniaudio 0.11.26 single header
    FetchContent_Declare(
        miniaudio
        URL https://raw.githubusercontent.com/mackron/miniaudio/0.11.26/miniaudio.h
        DOWNLOAD_NO_EXTRACT TRUE
        DOWNLOAD_NAME miniaudio.h
    )
    FetchContent_MakeAvailable(miniaudio)

    add_executable(KaishonHUD WIN32
        src/main.cpp
        src/core/graphics.cpp
        src/core/icon_cache.cpp
        src/core/smart_sleep.cpp
        src/core/tray_manager.cpp
        src/telemetry/sys_monitor.cpp
        src/audio/audio_engine.cpp
        src/widgets/sysmon_window.cpp
        src/widgets/toggle_window.cpp
        src/widgets/music_window.cpp
        src/widgets/right_dock_window.cpp
        src/widgets/bottom_dock_window.cpp
    )

    target_include_directories(KaishonHUD PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${miniaudio_SOURCE_DIR}"
    )

    target_compile_definitions(KaishonHUD PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
    )

    target_link_libraries(KaishonHUD PRIVATE
        kaishon_core
        user32
        shell32
        shlwapi
        dwmapi
        advapi32
        ole32
        comdlg32
        gdi32
        d3d11
        dxgi
        d2d1
        dcomp
        dwrite
        windowscodecs
        pdh
        psapi
        winmm
        uuid
    )

    if(MSVC)
        target_compile_options(KaishonHUD PRIVATE
            /W4
            /utf-8
            $<$<CONFIG:Release>:/O2 /GL /Gy /Gw>
        )
        target_link_options(KaishonHUD PRIVATE
            $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
        )
    endif()
endif()

# Unit tests via CTest
enable_testing()
add_executable(kaishon_unit_tests tests/unit_tests.cpp)
target_link_libraries(kaishon_unit_tests PRIVATE kaishon_core)
if(MSVC)
    target_compile_options(kaishon_unit_tests PRIVATE /W4 /O2 /utf-8)
else()
    target_compile_options(kaishon_unit_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME KaishonUnitTests COMMAND kaishon_unit_tests)
