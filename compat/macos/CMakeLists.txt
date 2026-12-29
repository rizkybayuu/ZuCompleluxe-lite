cmake_minimum_required(VERSION 3.16)
project(ZuCompleluxeMacOSCompat LANGUAGES C OBJC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(ZUCOMPLELUXE_EDITION_LITE "Build Lite edition limits (17 DLLs; WebP/Overlay/Transition omitted)" OFF)
set(ZC_MACOS_DEPS_DIR "" CACHE PATH "Optional custom deps prefix (include/ and lib/)")
set(ZC_MACOS_MIN_VER "10.9" CACHE STRING "Minimum macOS deployment target (10.9 for x86_64/Universal, 11.0 for arm64)")

set(ZC_COMPAT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(ZC_REPO_ROOT   "${CMAKE_CURRENT_SOURCE_DIR}/../..")

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)

pkg_check_modules(SDL2     REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
if(NOT ZUCOMPLELUXE_EDITION_LITE)
    pkg_check_modules(WEBP REQUIRED IMPORTED_TARGET libwebp)
endif()
pkg_check_modules(JPEG     REQUIRED IMPORTED_TARGET libjpeg)
pkg_check_modules(PNG      REQUIRED IMPORTED_TARGET libpng)
pkg_check_modules(ZLIB     REQUIRED IMPORTED_TARGET zlib)

set(ZC_GIF_HINTS_INC /opt/homebrew/include /usr/local/include /opt/local/include)
set(ZC_GIF_HINTS_LIB /opt/homebrew/lib /usr/local/lib /opt/local/lib)
if(ZC_MACOS_DEPS_DIR)
    list(PREPEND ZC_GIF_HINTS_INC "${ZC_MACOS_DEPS_DIR}/include")
    list(PREPEND ZC_GIF_HINTS_LIB "${ZC_MACOS_DEPS_DIR}/lib")
endif()
find_path(GIF_INCLUDE_DIR gif_lib.h HINTS ${ZC_GIF_HINTS_INC})
find_library(GIF_LIBRARY NAMES gif libgif HINTS ${ZC_GIF_HINTS_LIB})
if(NOT GIF_INCLUDE_DIR OR NOT GIF_LIBRARY)
    message(FATAL_ERROR "giflib not found. Install via: brew install giflib or set ZC_MACOS_DEPS_DIR")
endif()

set(ZC_COMMON_COMPILE_OPTS
    -O2 -fno-strict-aliasing
    -Wall -Wextra
    -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable
    -Wno-sign-compare -Wno-missing-field-initializers
    -Wno-deprecated-declarations
    -mmacosx-version-min=${ZC_MACOS_MIN_VER}
)

set(ZC_COMMON_LINK_OPTS
    -Wl,-dead_strip
    -mmacosx-version-min=${ZC_MACOS_MIN_VER}
)

set(ZC_APPLE_FRAMEWORKS
    "-framework Cocoa"
    "-framework OpenGL"
    "-framework CoreAudio"
    "-framework AudioToolbox"
    "-framework Security"
)

set(ZC_COMMON_INCLUDE_DIRS
    "${ZC_COMPAT_ROOT}/common/win32_pe_compat"
    "${ZC_COMPAT_ROOT}/common"
    "${ZC_COMPAT_ROOT}/native_runtime"
    "${ZC_COMPAT_ROOT}/android/jni"
    "${ZC_COMPAT_ROOT}/android/patcher/jni"
    "${ZC_COMPAT_ROOT}/linux"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${ZC_REPO_ROOT}/src/app"
)

# ---------------------------------------------------------------------------
# Target 1: zucompleluxe-runner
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
    "${ZC_COMPAT_ROOT}/linux/zc_audio_sdl2.c"
    "${ZC_COMPAT_ROOT}/linux/zc_font_atlas_ft.c"
    "${ZC_COMPAT_ROOT}/linux/zuma_linux_checker_ui.c"
    "${ZC_COMPAT_ROOT}/linux/zuma_linux_error_ui.c"
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_clay_gles.c"
    "${ZC_COMPAT_ROOT}/linux/zuma_linux_runner.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_bridge.m"
)

if(NOT ZUCOMPLELUXE_EDITION_LITE)
    target_sources(zucompleluxe-runner PRIVATE
        "${ZC_COMPAT_ROOT}/native_runtime/zc_native_webp_inject.c"
    )
endif()

target_include_directories(zucompleluxe-runner PRIVATE ${ZC_COMMON_INCLUDE_DIRS})
target_compile_definitions(zucompleluxe-runner PRIVATE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
)
target_compile_options(zucompleluxe-runner PRIVATE ${ZC_COMMON_COMPILE_OPTS})
target_link_options(zucompleluxe-runner PRIVATE ${ZC_COMMON_LINK_OPTS})
target_link_libraries(zucompleluxe-runner PRIVATE
    PkgConfig::SDL2
    PkgConfig::FREETYPE
    PkgConfig::JPEG
    PkgConfig::PNG
    PkgConfig::ZLIB
    Threads::Threads
    m
    ${ZC_APPLE_FRAMEWORKS}
)
if(NOT ZUCOMPLELUXE_EDITION_LITE)
    target_link_libraries(zucompleluxe-runner PRIVATE PkgConfig::WEBP)
endif()

# ---------------------------------------------------------------------------
# Target 2: zucompleluxe-patcher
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
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_app_builder.c"
    "${ZC_COMPAT_ROOT}/linux/zuma_linux_patcher.c"
)

target_include_directories(zucompleluxe-patcher PRIVATE ${ZC_COMMON_INCLUDE_DIRS} "${GIF_INCLUDE_DIR}")
target_compile_definitions(zucompleluxe-patcher PRIVATE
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
    m
)

# ---------------------------------------------------------------------------
# Target 3: zucompleluxe-gui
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
    "${ZC_COMPAT_ROOT}/linux/zc_font_atlas_ft.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_bridge.m"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_app_builder.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_updater.c"
    "${ZC_COMPAT_ROOT}/linux/zuma_linux_gui.c"
)

set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/zc_macos_bridge.m" PROPERTIES
    COMPILE_FLAGS "-fobjc-arc"
)

target_include_directories(zucompleluxe-gui PRIVATE ${ZC_COMMON_INCLUDE_DIRS} "${GIF_INCLUDE_DIR}")
target_compile_definitions(zucompleluxe-gui PRIVATE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
)
target_compile_options(zucompleluxe-gui PRIVATE ${ZC_COMMON_COMPILE_OPTS})
target_link_options(zucompleluxe-gui PRIVATE ${ZC_COMMON_LINK_OPTS})
target_link_libraries(zucompleluxe-gui PRIVATE
    PkgConfig::SDL2
    PkgConfig::FREETYPE
    PkgConfig::JPEG
    PkgConfig::PNG
    PkgConfig::ZLIB
    "${GIF_LIBRARY}"
    Threads::Threads
    m
    ${ZC_APPLE_FRAMEWORKS}
)
