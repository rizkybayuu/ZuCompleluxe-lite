cmake_minimum_required(VERSION 3.16)
project(ZuCompleluxeLinuxCompat LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(ZUCOMPLELUXE_EDITION_LITE "Build Lite edition limits (13 DLLs incl. ExtraColor/ExtraCurve; WebP/Overlay/Transition omitted)" OFF)

set(ZC_COMPAT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(ZC_REPO_ROOT   "${CMAKE_CURRENT_SOURCE_DIR}/../..")

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

pkg_check_modules(SDL2     REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(GLES2    REQUIRED IMPORTED_TARGET glesv2)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
if(NOT ZUCOMPLELUXE_EDITION_LITE)
    pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp)
endif()
pkg_check_modules(JPEG     REQUIRED IMPORTED_TARGET libjpeg)
pkg_check_modules(PNG      REQUIRED IMPORTED_TARGET libpng)
pkg_check_modules(ZLIB     REQUIRED IMPORTED_TARGET zlib)

find_path(GIF_INCLUDE_DIR gif_lib.h)
find_library(GIF_LIBRARY NAMES gif libgif)
if(NOT GIF_INCLUDE_DIR OR NOT GIF_LIBRARY)
    message(FATAL_ERROR
        "giflib development headers/library not found.\n"
        "  Void Linux:    sudo xbps-install -S giflib-devel\n"
        "  Debian/Ubuntu: sudo apt install libgif-dev")
endif()

set(ZC_COMMON_COMPILE_OPTS
    -O2 -fno-strict-aliasing
    -fstack-protector-strong -ffunction-sections -fdata-sections
    -Wall -Wextra
    -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable
    -Wno-sign-compare -Wno-missing-field-initializers
)

set(ZC_COMMON_LINK_OPTS
    -Wl,-z,relro,-z,now -Wl,--gc-sections
)

set(ZC_COMMON_INCLUDE_DIRS
    "${ZC_COMPAT_ROOT}/common/win32_pe_compat"
    "${ZC_COMPAT_ROOT}/common"
    "${ZC_COMPAT_ROOT}/native_runtime"
    "${ZC_COMPAT_ROOT}/android/jni"
    "${ZC_COMPAT_ROOT}/android/patcher/jni"
    "${ZC_REPO_ROOT}/src/app"
)

# ---------------------------------------------------------------------------
# Target 1: zucompleluxe-runner (Static ELF64 AOT + Win32 Shim + SDL2 + OpenMPT)
# ---------------------------------------------------------------------------
add_executable(zucompleluxe-runner
    "${ZC_COMPAT_ROOT}/common/zc_vfs.c"
    "${ZC_COMPAT_ROOT}/common/zc_curv.c"
    "${ZC_COMPAT_ROOT}/common/zc_ico_extract.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_native_cpu.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_elf_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_arm64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_x86_64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_aot_compiler.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_aot_loader.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_arm64_jit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_guest_resolver.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_pe_loader_native.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_x86_patch_exec.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_win32_native.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_native_runner.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_native_blitter_inject.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_audio_sdl2.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_font_atlas_ft.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zuma_linux_checker_ui.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zuma_linux_error_ui.c"
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_clay_gles.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zuma_linux_runner.c"
)

if(NOT ZUCOMPLELUXE_EDITION_LITE)
    target_sources(zucompleluxe-runner PRIVATE
        "${ZC_COMPAT_ROOT}/native_runtime/zc_native_webp_inject.c"
    )
endif()

target_include_directories(zucompleluxe-runner PRIVATE ${ZC_COMMON_INCLUDE_DIRS})
target_compile_definitions(zucompleluxe-runner PRIVATE
    _GNU_SOURCE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
)
target_compile_options(zucompleluxe-runner PRIVATE ${ZC_COMMON_COMPILE_OPTS})
target_link_options(zucompleluxe-runner PRIVATE ${ZC_COMMON_LINK_OPTS})
target_link_libraries(zucompleluxe-runner PRIVATE
    PkgConfig::SDL2
    PkgConfig::GLES2
    PkgConfig::FREETYPE
    PkgConfig::JPEG
    PkgConfig::PNG
    PkgConfig::ZLIB
    Threads::Threads
    dl
    m
)
if(NOT ZUCOMPLELUXE_EDITION_LITE)
    target_link_libraries(zucompleluxe-runner PRIVATE PkgConfig::WEBP)
endif()

# ---------------------------------------------------------------------------
# Target 2: zucompleluxe-patcher (PE Patcher + Image Scaler + AOT ELF Emitter)
# ---------------------------------------------------------------------------
add_executable(zucompleluxe-patcher
    "${ZC_COMPAT_ROOT}/common/zc_vfs.c"
    "${ZC_COMPAT_ROOT}/common/zc_curv.c"
    "${ZC_COMPAT_ROOT}/common/zc_ico_extract.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_image_scaler.c"
    "${ZC_REPO_ROOT}/src/app/zc_proc_assets.c"
    "${ZC_REPO_ROOT}/src/app/zc_ach_assets.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_pe_patcher.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_elf_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_arm64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_x86_64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_aot_compiler.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_core.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_upx.c"
    "${ZC_REPO_ROOT}/src/app/zc_site_resolver.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages_ext.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_verifier.c"
    "${ZC_REPO_ROOT}/src/app/zc_x86.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_zuma_appimage_builder.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zuma_linux_patcher.c"
)

target_include_directories(zucompleluxe-patcher PRIVATE
    ${ZC_COMMON_INCLUDE_DIRS}
    "${GIF_INCLUDE_DIR}"
)
target_compile_definitions(zucompleluxe-patcher PRIVATE
    _GNU_SOURCE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
)
target_compile_options(zucompleluxe-patcher PRIVATE ${ZC_COMMON_COMPILE_OPTS})
target_link_options(zucompleluxe-patcher PRIVATE ${ZC_COMMON_LINK_OPTS})
target_link_libraries(zucompleluxe-patcher PRIVATE
    PkgConfig::JPEG
    PkgConfig::PNG
    PkgConfig::ZLIB
    "${GIF_LIBRARY}"
    Threads::Threads
    dl
    m
)

# ---------------------------------------------------------------------------
# Target 3: zucompleluxe-gui (Clay GLES2 Desktop Patcher GUI matching Windows)
# ---------------------------------------------------------------------------
add_executable(zucompleluxe-gui
    "${ZC_COMPAT_ROOT}/common/zc_vfs.c"
    "${ZC_COMPAT_ROOT}/common/zc_curv.c"
    "${ZC_COMPAT_ROOT}/common/zc_ico_extract.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_image_scaler.c"
    "${ZC_REPO_ROOT}/src/app/zc_proc_assets.c"
    "${ZC_REPO_ROOT}/src/app/zc_ach_assets.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_pe_patcher.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_elf_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_arm64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_x86_64_emit.c"
    "${ZC_COMPAT_ROOT}/native_runtime/zc_aot_compiler.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_core.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_upx.c"
    "${ZC_REPO_ROOT}/src/app/zc_site_resolver.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages_ext.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_verifier.c"
    "${ZC_REPO_ROOT}/src/app/zc_x86.c"
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_clay_gles.c"
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_patcher_clay_app.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_font_atlas_ft.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_linux_updater.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_zuma_appimage_builder.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zuma_linux_gui.c"
)

target_include_directories(zucompleluxe-gui PRIVATE
    ${ZC_COMMON_INCLUDE_DIRS}
    "${ZC_COMPAT_ROOT}/android/patcher/jni"
    "${GIF_INCLUDE_DIR}"
)
target_compile_definitions(zucompleluxe-gui PRIVATE
    _GNU_SOURCE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
)
target_compile_options(zucompleluxe-gui PRIVATE ${ZC_COMMON_COMPILE_OPTS})
target_link_options(zucompleluxe-gui PRIVATE ${ZC_COMMON_LINK_OPTS})
target_link_libraries(zucompleluxe-gui PRIVATE
    PkgConfig::SDL2
    PkgConfig::GLES2
    PkgConfig::FREETYPE
    PkgConfig::JPEG
    PkgConfig::PNG
    PkgConfig::ZLIB
    "${GIF_LIBRARY}"
    Threads::Threads
    dl
    m
)
