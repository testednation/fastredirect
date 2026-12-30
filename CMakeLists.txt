cmake_minimum_required(VERSION 3.16)
project(FastRedirect LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT DEFINED FR_BITS)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(FR_BITS 64)
        set(FR_ARCH "x64")
        set(FR_SUBSYSTEM_VER "5.02")
    else()
        set(FR_BITS 32)
        set(FR_ARCH "x86")
        set(FR_SUBSYSTEM_VER "5.01")
    endif()
endif()

message(STATUS "FastRedirect build: arch=${FR_ARCH} bits=${FR_BITS} subsystem=${FR_SUBSYSTEM_VER}")

# Common XP-safe compile & link options (zero Vista+ static imports)
function(fr_apply_xp_flags target is_gui)
    target_include_directories(${target} PRIVATE
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/third_party/minhook/include"
    )
    if(MINGW)
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type
            -fno-rtti
        )
        target_link_options(${target} PRIVATE
            -static-libgcc
            -static-libstdc++
            -Wl,--nxcompat
            -Wl,--dynamicbase
        )
        if(is_gui)
            target_link_options(${target} PRIVATE "-Wl,--subsystem,windows:${FR_SUBSYSTEM_VER}")
        else()
            target_link_options(${target} PRIVATE "-Wl,--subsystem,console:${FR_SUBSYSTEM_VER}")
        endif()
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /W3 /GR- /utf-8)
    endif()
endfunction()

# Vendored MinHook static library (x86/x64 inline trampoline hooks)
set(MINHOOK_SOURCES
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
)
if(FR_BITS EQUAL 64)
    list(APPEND MINHOOK_SOURCES third_party/minhook/src/hde/hde64.c)
else()
    list(APPEND MINHOOK_SOURCES third_party/minhook/src/hde/hde32.c)
endif()

add_library(minhook STATIC ${MINHOOK_SOURCES})
target_include_directories(minhook PUBLIC "${CMAKE_SOURCE_DIR}/third_party/minhook/include")
if(MINGW)
    target_compile_options(minhook PRIVATE -Wno-unused-parameter -Wno-cast-function-type)
endif()

# Core shared static library
add_library(fr_common STATIC
    src/common/os_loader.cpp
    src/common/config.cpp
    src/common/logger.cpp
    src/common/safety.cpp
    src/common/cpu_isa_redirect.cpp
)
fr_apply_xp_flags(fr_common FALSE)
target_link_libraries(fr_common PUBLIC kernel32 user32 advapi32)

# PE inspector, scanner, UltraFind MFT/parallel indexer, UltraSearch query engine, and static PE patcher
add_library(fr_pe STATIC
    src/pe/pe_inspector.cpp
    src/pe/pe_patcher.cpp
    src/search/ultrafind.cpp
    src/search/ultrasearch.cpp
)
fr_apply_xp_flags(fr_pe FALSE)
target_link_libraries(fr_pe PUBLIC fr_common)

# Suspended-launch injector, IFEO integration, and proxy deployer
add_library(fr_injector STATIC
    src/injector/injector.cpp
)
fr_apply_xp_flags(fr_injector FALSE)
target_link_libraries(fr_injector PUBLIC fr_pe)

# Bitness-matched injector helper executable (fr_inject32.exe / fr_inject64.exe)
add_executable(fr_inject${FR_BITS}
    src/injector/inject_helper.cpp
)
fr_apply_xp_flags(fr_inject${FR_BITS} FALSE)
target_link_libraries(fr_inject${FR_BITS} PRIVATE fr_injector shell32)

# Drop-in version.dll proxy
add_library(version_proxy SHARED
    src/proxy/version_proxy.cpp
    src/proxy/version.def
)
set_target_properties(version_proxy PROPERTIES
    PREFIX ""
    OUTPUT_NAME "version"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/proxy"
)
fr_apply_xp_flags(version_proxy TRUE)
if(MINGW)
    target_link_options(version_proxy PRIVATE -Wl,--enable-stdcall-fixup)
endif()
target_link_libraries(version_proxy PRIVATE kernel32)

# Synthetic legacy sample targets for end-to-end verification
add_executable(legacy_gdi_app${FR_BITS} WIN32 tests/samples/legacy_gdi_app.cpp)
fr_apply_xp_flags(legacy_gdi_app${FR_BITS} TRUE)
target_link_libraries(legacy_gdi_app${FR_BITS} PRIVATE kernel32 user32 gdi32)

add_executable(hardcoded_white_app${FR_BITS} WIN32 tests/samples/hardcoded_white_app.cpp)
fr_apply_xp_flags(hardcoded_white_app${FR_BITS} TRUE)
target_link_libraries(hardcoded_white_app${FR_BITS} PRIVATE kernel32 user32 gdi32)

add_executable(legacy_console_app${FR_BITS} tests/samples/legacy_console_app.cpp)
fr_apply_xp_flags(legacy_console_app${FR_BITS} FALSE)
target_link_libraries(legacy_console_app${FR_BITS} PRIVATE kernel32)

add_executable(avx2_sample_app${FR_BITS} tests/samples/avx2_sample_app.cpp)
fr_apply_xp_flags(avx2_sample_app${FR_BITS} FALSE)
if(MINGW)
    target_compile_options(avx2_sample_app${FR_BITS} PRIVATE -mavx2 -mfma -mbmi -mbmi2 -mf16c)
elseif(MSVC)
    target_compile_options(avx2_sample_app${FR_BITS} PRIVATE /arch:AVX2)
endif()
target_link_libraries(avx2_sample_app${FR_BITS} PRIVATE kernel32)

# Tiered GPU Backends + Theme Engine + Virtual-DPI + Layout Engine + Crash Watchdog (shared by runtime DLL, console renderer, and GUI)
add_library(fr_engine STATIC
    src/runtime/theme_engine.cpp
    src/runtime/dpi_mapper.cpp
    src/runtime/layout_engine.cpp
    src/runtime/gdi_translator.cpp
    src/runtime/watchdog.cpp
    src/backends/backend_factory.cpp
    src/backends/backend_dcomp_d2d.cpp
    src/backends/backend_d2d_win7.cpp
    src/backends/backend_d3d9_xp.cpp
)
fr_apply_xp_flags(fr_engine TRUE)
target_link_libraries(fr_engine PUBLIC fr_common gdi32 ole32)

# Core Runtime DLL (fr_runtime32.dll / fr_runtime64.dll) exporting FR_Bootstrap @1
add_library(fr_runtime${FR_BITS} SHARED
    src/runtime/dllmain.cpp
    src/runtime/hooks_win32.cpp
    src/runtime/fr_runtime.def
)
set_target_properties(fr_runtime${FR_BITS} PROPERTIES
    PREFIX ""
    OUTPUT_NAME "fr_runtime${FR_BITS}"
)
fr_apply_xp_flags(fr_runtime${FR_BITS} TRUE)
if(MINGW)
    target_link_options(fr_runtime${FR_BITS} PRIVATE -Wl,--enable-stdcall-fixup)
endif()
target_link_libraries(fr_runtime${FR_BITS} PRIVATE fr_engine minhook)

# Legacy Console GPU Renderer, DOS/Win16 Delegator & Ecosystem/Shell Integrations
add_library(fr_console STATIC
    src/console/console_renderer.cpp
    src/console/dos_delegator.cpp
    src/integrations/integrations.cpp
    src/integrations/shell_integration.cpp
    src/integrations/downloader.cpp
    src/integrations/watcher.cpp
)
fr_apply_xp_flags(fr_console FALSE)
target_link_libraries(fr_console PUBLIC fr_engine fr_injector)

# CLI Tool (fastredirect.exe for x64, fastredirect32.exe for x86)
if(FR_BITS EQUAL 64)
    set(CLI_NAME "fastredirect")
    set(GUI_NAME "fastredirect_ui")
else()
    set(CLI_NAME "fastredirect32")
    set(GUI_NAME "fastredirect_ui32")
endif()

add_executable(${CLI_NAME}
    src/cli/main.cpp
    src/resources/fastredirect.rc
)
fr_apply_xp_flags(${CLI_NAME} FALSE)
target_link_libraries(${CLI_NAME} PRIVATE fr_console shell32)

# Native Win32 GUI Manager (fastredirect_ui.exe / fastredirect_ui32.exe)
add_executable(${GUI_NAME} WIN32
    src/gui/main_gui.cpp
    src/gui/fluent_ui.cpp
    src/resources/fastredirect.rc
)
fr_apply_xp_flags(${GUI_NAME} TRUE)
target_link_libraries(${GUI_NAME} PRIVATE fr_console comctl32 comdlg32 shell32 ole32)

# Unit tests
add_executable(fr_unit_tests
    tests/unit/test_core.cpp
)
fr_apply_xp_flags(fr_unit_tests FALSE)
target_link_libraries(fr_unit_tests PRIVATE fr_console minhook)
