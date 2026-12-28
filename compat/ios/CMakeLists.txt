cmake_minimum_required(VERSION 3.20)
project(ZuCompleluxeiOS LANGUAGES C OBJC)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(ZUCOMPLELUXE_EDITION_LITE "Build Lite edition (17 DLLs; WebP/Overlay/Transition omitted)" OFF)
set(ZC_IOS_DEPS_DIR "" CACHE PATH "Prefix containing static iOS libs (include/ and lib/)")

set(ZC_COMPAT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(ZC_REPO_ROOT   "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(ZUCOMPLELUXE_EDITION_LITE)
    set(ZC_APP_NAME "ZuCompleluxe-lite")
    set(ZC_DISPLAY_NAME "ZuCompleluxe Lite")
    set(ZC_BUNDLE_ID "com.rizkybayuu.zucompleluxe.lite")
else()
    set(ZC_APP_NAME "ZuCompleluxe")
    set(ZC_DISPLAY_NAME "ZuCompleluxe")
    set(ZC_BUNDLE_ID "com.rizkybayuu.zucompleluxe")
endif()

set(ZC_IOS_SOURCES
    "${ZC_COMPAT_ROOT}/common/zc_vfs.c"
    "${ZC_COMPAT_ROOT}/common/zc_curv.c"
    "${ZC_COMPAT_ROOT}/common/zc_ico_extract.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_image_scaler.c"
    "${ZC_COMPAT_ROOT}/common/zc_android_pe_patcher.c"
    "${ZC_REPO_ROOT}/src/app/zc_proc_assets.c"
    "${ZC_REPO_ROOT}/src/app/zc_ach_assets.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_core.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_upx.c"
    "${ZC_REPO_ROOT}/src/app/zc_site_resolver.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_stages_ext.c"
    "${ZC_REPO_ROOT}/src/app/zc_pe_verifier.c"
    "${ZC_REPO_ROOT}/src/app/zc_x86.c"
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
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_clay_gles.c"
    "${ZC_COMPAT_ROOT}/android/patcher/jni/zc_patcher_clay_app.c"
    "${ZC_COMPAT_ROOT}/linux/zc_font_atlas_ft.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_ios_audio.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_ios_glview.m"
    "${CMAKE_CURRENT_SOURCE_DIR}/zc_ios_appdelegate.m"
    "${CMAKE_CURRENT_SOURCE_DIR}/main.m"
)

if(NOT ZUCOMPLELUXE_EDITION_LITE)
    list(APPEND ZC_IOS_SOURCES "${ZC_COMPAT_ROOT}/native_runtime/zc_native_webp_inject.c")
endif()

add_executable(${ZC_APP_NAME} MACOSX_BUNDLE ${ZC_IOS_SOURCES})

set(ZC_APP_EXEC "${ZC_APP_NAME}")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/Info.plist" @ONLY)

set_target_properties(${ZC_APP_NAME} PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${ZC_BUNDLE_ID}"
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
    XCODE_ATTRIBUTE_ENABLE_BITCODE "NO"
)

target_include_directories(${ZC_APP_NAME} PRIVATE
    "${ZC_COMPAT_ROOT}/common/win32_pe_compat"
    "${ZC_COMPAT_ROOT}/common"
    "${ZC_COMPAT_ROOT}/native_runtime"
    "${ZC_COMPAT_ROOT}/android/jni"
    "${ZC_COMPAT_ROOT}/android/patcher/jni"
    "${ZC_COMPAT_ROOT}/linux"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${ZC_REPO_ROOT}/src/app"
    "${ZC_IOS_DEPS_DIR}/include"
    "${ZC_IOS_DEPS_DIR}/include/freetype2"
)

target_compile_definitions(${ZC_APP_NAME} PRIVATE
    ZUCOMPLELUXE_EDITION_LITE=$<BOOL:${ZUCOMPLELUXE_EDITION_LITE}>
    GLES_SILENCE_DEPRECATION=1
)

target_compile_options(${ZC_APP_NAME} PRIVATE
    -O2 -fno-strict-aliasing
    -Wall -Wextra
    -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable
    -Wno-sign-compare -Wno-missing-field-initializers
    -Wno-deprecated-declarations
    $<$<COMPILE_LANGUAGE:OBJC>:-fobjc-arc>
)

set(ZC_IOS_STATIC_LIBS
    "${ZC_IOS_DEPS_DIR}/lib/libfreetype.a"
    "${ZC_IOS_DEPS_DIR}/lib/libpng.a"
    "${ZC_IOS_DEPS_DIR}/lib/libjpeg.a"
    "${ZC_IOS_DEPS_DIR}/lib/libgif.a"
    z
    m
)
if(NOT ZUCOMPLELUXE_EDITION_LITE AND EXISTS "${ZC_IOS_DEPS_DIR}/lib/libwebp.a")
    list(APPEND ZC_IOS_STATIC_LIBS "${ZC_IOS_DEPS_DIR}/lib/libwebp.a")
    if(EXISTS "${ZC_IOS_DEPS_DIR}/lib/libwebpdemux.a")
        list(APPEND ZC_IOS_STATIC_LIBS "${ZC_IOS_DEPS_DIR}/lib/libwebpdemux.a")
    endif()
    if(EXISTS "${ZC_IOS_DEPS_DIR}/lib/libsharpyuv.a")
        list(APPEND ZC_IOS_STATIC_LIBS "${ZC_IOS_DEPS_DIR}/lib/libsharpyuv.a")
    endif()
endif()

target_link_libraries(${ZC_APP_NAME} PRIVATE
    ${ZC_IOS_STATIC_LIBS}
    "-framework UIKit"
    "-framework Foundation"
    "-framework QuartzCore"
    "-framework OpenGLES"
    "-framework AudioToolbox"
    "-framework AVFoundation"
    "-framework CoreGraphics"
    "-weak_framework UniformTypeIdentifiers"
)
