cmake_minimum_required(VERSION 3.20)

project(ZuCompleluxeLite
    VERSION 0.7.0
    DESCRIPTION "ZuCompleluxe Lite - Lightweight Core Engine Framework & Standalone Patcher for Zuma Deluxe"
    LANGUAGES C RC
)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT WIN32)
    message(FATAL_ERROR "ZuCompleluxe Lite targets Win32 / MinGW x86 only.")
endif()

option(ZUCOMPLELUXE_BUILD_SIDECARS "Build 32-bit Lite sidecar DLL modules" ON)
set(ZUCOMPLELUXE_TARGET_W "1200" CACHE STRING "Default custom viewport width")
set(ZUCOMPLELUXE_TARGET_H "675" CACHE STRING "Default custom viewport height")
set(ZUCOMPLELUXE_VERSION_STR "v0.7" CACHE STRING "Embedded sidecar version string")

include(cmake/sources.cmake)

# Allow windres/RC out-of-source builds to resolve relative res/, bin/, .build/, and assets/ paths.
if(MINGW)
    string(APPEND CMAKE_RC_FLAGS " --include-dir=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
endif()

set(ZC_CORE_SIDECAR_TARGETS "")

function(zc_add_sidecar_dll TARGET_NAME OUT_DIR)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEFS;LIBS" ${ARGN})
    add_library(${TARGET_NAME} SHARED ${ARG_SOURCES})
    set_target_properties(${TARGET_NAME} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "${TARGET_NAME}"
        SUFFIX ".dll"
        RUNTIME_OUTPUT_DIRECTORY "${OUT_DIR}"
        LIBRARY_OUTPUT_DIRECTORY "${OUT_DIR}"
    )
    target_compile_definitions(${TARGET_NAME} PRIVATE ${ARG_DEFS})
    if(MINGW OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${TARGET_NAME} PRIVATE -m32 -O2 -s -Wall -Werror=int-conversion)
        target_link_options(${TARGET_NAME} PRIVATE
            -m32 -static -s
            -Wl,--kill-at
            -Wl,--no-insert-timestamp
            -Wl,--enable-stdcall-fixup
        )
    endif()
    if(ARG_LIBS)
        target_link_libraries(${TARGET_NAME} PRIVATE ${ARG_LIBS})
    endif()
endfunction()

if(ZUCOMPLELUXE_BUILD_SIDECARS)
    set(ZC_LITE_MODULES_OUT "${CMAKE_CURRENT_SOURCE_DIR}/.build/lite_modules")
    set(ZC_MODULES_OUT "${CMAKE_CURRENT_SOURCE_DIR}/bin/modules")

    zc_add_sidecar_dll(zumadllchecker "${ZC_LITE_MODULES_OUT}"
        SOURCES src/zumadllchecker.dll.c
        DEFS ZUCOMPLELUXE_LITE=1 "ZUCOMPLELUXE_VERSION=\"${ZUCOMPLELUXE_VERSION_STR}\"" TARGET_W=${ZUCOMPLELUXE_TARGET_W} TARGET_H=${ZUCOMPLELUXE_TARGET_H}
        LIBS version uxtheme dwmapi gdi32 user32 advapi32 shell32 kernel32
    )
    zc_add_sidecar_dll(zumacustommap "${ZC_MODULES_OUT}"
        SOURCES src/zumacustommap.dll.c
    )
    zc_add_sidecar_dll(zumacplxcredit "${ZC_LITE_MODULES_OUT}"
        SOURCES src/zumacplxcredit.dll.c
        DEFS ZUCOMPLELUXE_LITE=1
    )
    zc_add_sidecar_dll(zumatestingkit "${ZC_LITE_MODULES_OUT}"
        SOURCES src/zumatestingkit.dll.c
    )
    zc_add_sidecar_dll(zumadisplay "${ZC_MODULES_OUT}"
        SOURCES src/zumadisplay.dll.c
        DEFS TARGET_W=${ZUCOMPLELUXE_TARGET_W} TARGET_H=${ZUCOMPLELUXE_TARGET_H}
        LIBS user32 gdi32
    )
    zc_add_sidecar_dll(zumareshandler "${ZC_LITE_MODULES_OUT}"
        SOURCES src/zumareshandler.dll.c
        DEFS TARGET_W=${ZUCOMPLELUXE_TARGET_W} TARGET_H=${ZUCOMPLELUXE_TARGET_H}
        LIBS user32 gdi32
    )
    zc_add_sidecar_dll(zumapriolayer "${ZC_MODULES_OUT}"
        SOURCES src/zumapriolayer.c src/zumapriolayer.def
        LIBS m
    )
    zc_add_sidecar_dll(zumapathattr "${ZC_MODULES_OUT}"
        SOURCES src/zumapathattr.dll.c src/zumapathattr.def
        LIBS m
    )

    list(APPEND ZC_CORE_SIDECAR_TARGETS
        zumadllchecker zumacustommap zumacplxcredit zumatestingkit
        zumadisplay zumareshandler zumapriolayer zumapathattr
    )
endif()

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bin/Zuma_lite.exe")
    message(WARNING "bin/Zuma_lite.exe was not found. Generate it via build_lite.bat using your retail Zuma.exe before building the standalone app resource bundle.")
endif()

add_executable(ZuCompleluxeLite WIN32
    ${ZC_APP_SOURCES}
    ${ZC_APP_HEADERS}
    res/zucompleluxe_lite.rc
)

set_target_properties(ZuCompleluxeLite PROPERTIES
    OUTPUT_NAME "ZuCompleluxe-lite"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_compile_definitions(ZuCompleluxeLite PRIVATE
    ZC_BUILD_LITE
    _WIN32_WINNT=0x0600
)

if(MINGW OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ZuCompleluxeLite PRIVATE -O2 -s)
    target_link_options(ZuCompleluxeLite PRIVATE -s -mwindows)
endif()

target_link_libraries(ZuCompleluxeLite PRIVATE
    user32
    gdi32
    comctl32
    shell32
    ole32
    uuid
    dwmapi
    uxtheme
    wininet
    z
    gdiplus
    shlwapi
    crypt32
    advapi32
)

if(ZC_CORE_SIDECAR_TARGETS)
    add_dependencies(ZuCompleluxeLite ${ZC_CORE_SIDECAR_TARGETS})
endif()
