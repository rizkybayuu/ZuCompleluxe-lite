cmake_minimum_required(VERSION 3.20)

project(ZuCompleluxeLite
    VERSION 0.7.3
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
set(ZUCOMPLELUXE_VERSION_STR "v0.7.3" CACHE STRING "Embedded sidecar version string")

include(cmake/sources.cmake)

# Allow windres/RC out-of-source builds to resolve relative res/, bin/, .build/, and assets/ paths.
if(MINGW)
    string(APPEND CMAKE_RC_FLAGS " --include-dir=\"${CMAKE_CURRENT_SOURCE_DIR}\" --include-dir=\"${CMAKE_CURRENT_SOURCE_DIR}/.build\"")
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
    zc_add_sidecar_dll(zumapriority "${ZC_MODULES_OUT}"
        SOURCES src/zumapriority.c src/zumapriority.def
        LIBS m
    )
    target_include_directories(zumapriority PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    zc_add_sidecar_dll(zumablends "${ZC_MODULES_OUT}"
        SOURCES src/zumablends.c src/zumablends.def
        LIBS m
    )
    target_include_directories(zumablends PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    zc_add_sidecar_dll(zumapathattr "${ZC_MODULES_OUT}"
        SOURCES src/zumapathattr.dll.c src/zumapathattr.def
        LIBS m
    )
    target_include_directories(zumapathattr PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    zc_add_sidecar_dll(zumaextraoption "${ZC_MODULES_OUT}"
        SOURCES src/zumaextraoption.c src/zumaextraoption.def
    )
    target_include_directories(zumaextraoption PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    zc_add_sidecar_dll(zumacolorblind "${ZC_MODULES_OUT}"
        SOURCES src/zumacolorblind.c src/zumacolorblind.def
        LIBS m
    )
    target_include_directories(zumacolorblind PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    list(APPEND ZC_CORE_SIDECAR_TARGETS
        zumadllchecker zumacustommap zumacplxcredit zumatestingkit
        zumadisplay zumareshandler zumapriority zumablends zumapathattr
        zumaextraoption zumacolorblind
    )
endif()

add_executable(zc_fullgame_gen builder/zc_fullgame_gen.c)
set_target_properties(zc_fullgame_gen PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
if(MINGW OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(zc_fullgame_gen PRIVATE -O2 -s -Wall -Wextra -Werror)
    target_link_options(zc_fullgame_gen PRIVATE -s)
endif()
target_link_libraries(zc_fullgame_gen PRIVATE z)

set(ZC_FULLGAME_RC "${CMAKE_CURRENT_SOURCE_DIR}/.build/fullgame_lite.rc")
set(ZC_FULLGAME_INC "${CMAKE_CURRENT_SOURCE_DIR}/.build/zc_fullgame_lite.inc")
file(GLOB_RECURSE ZC_FULLGAME_ASSET_INPUTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/full-game/*")
add_custom_command(
    OUTPUT "${ZC_FULLGAME_RC}" "${ZC_FULLGAME_INC}"
    COMMAND $<TARGET_FILE:zc_fullgame_gen> lite
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS zc_fullgame_gen ${ZC_FULLGAME_ASSET_INPUTS}
    COMMENT "Generating adaptive Lite Full-Game manifest (.build/fullgame_lite.rc, .build/zc_fullgame_lite.inc)"
    VERBATIM
)
add_custom_target(ZcFullGameGen DEPENDS "${ZC_FULLGAME_RC}" "${ZC_FULLGAME_INC}")

add_executable(zc_zdll_pack builder/zc_zdll_pack.c)
set_target_properties(zc_zdll_pack PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
if(MINGW OR CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(zc_zdll_pack PRIVATE -O2 -s -Wall -Wextra -Werror)
    target_link_options(zc_zdll_pack PRIVATE -s)
endif()
target_link_libraries(zc_zdll_pack PRIVATE z)

set(ZC_PACKED_LITE_MODULES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.build/packed_lite_modules")
set(ZC_LITE_SPECIFIC_MODULES
    zumadllchecker zumacplxcredit zumatestingkit zumareshandler
)
set(ZC_LITE_SHARED_MODULES
    zumacustommap zumadisplay zumapriority zumablends zumapathattr zumaextraoption zumacolorblind
)
set(ZC_PACKED_ZDLL_OUTPUTS "")

foreach(_mod IN LISTS ZC_LITE_SPECIFIC_MODULES)
    set(_in_dll "${CMAKE_CURRENT_SOURCE_DIR}/.build/lite_modules/${_mod}.dll")
    set(_out_zdll "${ZC_PACKED_LITE_MODULES_DIR}/${_mod}.zdll")
    set(_cmd_deps zc_zdll_pack)
    if(TARGET ${_mod})
        set(_in_dll "$<TARGET_FILE:${_mod}>")
        list(APPEND _cmd_deps ${_mod})
    else()
        list(APPEND _cmd_deps "${_in_dll}")
    endif()
    add_custom_command(
        OUTPUT "${_out_zdll}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ZC_PACKED_LITE_MODULES_DIR}"
        COMMAND $<TARGET_FILE:zc_zdll_pack> pack "${_in_dll}" "${_out_zdll}"
        DEPENDS ${_cmd_deps}
        COMMENT "Packing ${_mod}.dll -> .build/packed_lite_modules/${_mod}.zdll"
        VERBATIM
    )
    list(APPEND ZC_PACKED_ZDLL_OUTPUTS "${_out_zdll}")
endforeach()

foreach(_mod IN LISTS ZC_LITE_SHARED_MODULES)
    set(_in_dll "${CMAKE_CURRENT_SOURCE_DIR}/bin/modules/${_mod}.dll")
    set(_out_zdll "${ZC_PACKED_LITE_MODULES_DIR}/${_mod}.zdll")
    set(_cmd_deps zc_zdll_pack)
    if(TARGET ${_mod})
        set(_in_dll "$<TARGET_FILE:${_mod}>")
        list(APPEND _cmd_deps ${_mod})
    else()
        list(APPEND _cmd_deps "${_in_dll}")
    endif()
    add_custom_command(
        OUTPUT "${_out_zdll}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ZC_PACKED_LITE_MODULES_DIR}"
        COMMAND $<TARGET_FILE:zc_zdll_pack> pack "${_in_dll}" "${_out_zdll}"
        DEPENDS ${_cmd_deps}
        COMMENT "Packing ${_mod}.dll -> .build/packed_lite_modules/${_mod}.zdll"
        VERBATIM
    )
    list(APPEND ZC_PACKED_ZDLL_OUTPUTS "${_out_zdll}")
endforeach()

add_custom_target(ZcPackZdlls DEPENDS ${ZC_PACKED_ZDLL_OUTPUTS})

add_executable(ZuCompleluxeLite WIN32
    ${ZC_APP_SOURCES}
    ${ZC_APP_HEADERS}
    res/zucompleluxe_lite.rc
)

set_source_files_properties(res/zucompleluxe_lite.rc PROPERTIES
    OBJECT_DEPENDS "${ZC_PACKED_ZDLL_OUTPUTS};${ZC_FULLGAME_RC};${ZC_FULLGAME_INC}"
)

target_include_directories(ZuCompleluxeLite PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/.build")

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
    advapi32
)

add_dependencies(ZuCompleluxeLite ZcPackZdlls ZcFullGameGen ${ZC_CORE_SIDECAR_TARGETS})

add_custom_command(TARGET ZuCompleluxeLite POST_BUILD
    COMMAND $<TARGET_FILE:zc_zdll_pack> stamp $<TARGET_FILE:ZuCompleluxeLite>
    COMMENT "Stamping PE TimeDateStamp and CheckSum on $<TARGET_FILE_NAME:ZuCompleluxeLite>"
    VERBATIM
)
