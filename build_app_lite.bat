@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"

REM Close previous running instances if any
taskkill /f /im ZuCompleluxe-lite.exe >nul 2>&1

echo =======================================================
echo    ZuCompleluxe v0.9.0.1 Lite - Native Standalone App Builder
echo    Zero Python Runtime - Self-Contained Binary
echo =======================================================
echo.

if not exist ".build" mkdir ".build" >nul 2>&1
if not exist "res" mkdir "res" >nul 2>&1
del /f /q .build\zucompleluxe_lite_res.o >nul 2>&1

REM Setup GCC Toolchain PATH
set "TOOLCHAIN_BIN="
if exist "tools\w64devkit\bin\gcc.exe" (
    set "TOOLCHAIN_BIN=%~dp0tools\w64devkit\bin"
    set "PATH=%~dp0tools\w64devkit\bin;!PATH!"
) else if exist "..\ZuCompleluxe\tools\w64devkit\bin\gcc.exe" (
    set "TOOLCHAIN_BIN=%~dp0..\ZuCompleluxe\tools\w64devkit\bin"
    set "PATH=%~dp0..\ZuCompleluxe\tools\w64devkit\bin;!PATH!"
)

where gcc.exe >nul 2>&1
if errorlevel 1 (
    echo [ERROR] GCC compiler not found in tools\w64devkit or system PATH.
    if "%~1"=="" pause
    exit /b 1
)

where windres.exe >nul 2>&1
if errorlevel 1 (
    echo [ERROR] windres resource compiler not found.
    if "%~1"=="" pause
    exit /b 1
)

echo [0/4] Rebuilding Lite sidecar modules and .zdll packer...
if not exist ".build\lite_modules" mkdir ".build\lite_modules" >nul 2>&1
if not exist ".build\packed_lite_modules" mkdir ".build\packed_lite_modules" >nul 2>&1

gcc.exe -O2 -s -Wall -Wextra -Werror builder\zc_zdll_pack.c -o .build\zc_zdll_pack.exe -lz
if errorlevel 1 (
    echo [ERROR] Failed to build zc_zdll_pack helper
    if "%~1"=="" pause
    exit /b 1
)

if exist "builder\libwebp\lib\libwebpdecoder.a" (
    gcc.exe -O2 -s -Wall -Wextra -Werror -DZC_HAS_WEBP -Isrc -Ibuilder\libwebp\include builder\zc_fullgame_gen.c src\zumawebp_player.c -o .build\zc_fullgame_gen.exe builder\libwebp\lib\libwebpdemux.a builder\libwebp\lib\libwebpdecoder.a -lz
) else if exist "..\ZuCompleluxe\builder\libwebp\lib\libwebpdecoder.a" (
    gcc.exe -O2 -s -Wall -Wextra -Werror -DZC_HAS_WEBP -Isrc -I..\ZuCompleluxe\src -I..\ZuCompleluxe\builder\libwebp\include builder\zc_fullgame_gen.c ..\ZuCompleluxe\src\zumawebp_player.c -o .build\zc_fullgame_gen.exe ..\ZuCompleluxe\builder\libwebp\lib\libwebpdemux.a ..\ZuCompleluxe\builder\libwebp\lib\libwebpdecoder.a -lz
) else (
    gcc.exe -O2 -s -Wall -Wextra -Werror builder\zc_fullgame_gen.c -o .build\zc_fullgame_gen.exe -lz
)
if errorlevel 1 (
    echo [ERROR] Failed to build zc_fullgame_gen helper
    if "%~1"=="" pause
    exit /b 1
)
.build\zc_fullgame_gen.exe lite
if errorlevel 1 (
    echo [ERROR] Failed to generate adaptive Lite Full-Game manifest
    if "%~1"=="" pause
    exit /b 1
)

gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -DZUCOMPLELUXE_LITE=1 -DZUCOMPLELUXE_VERSION="\"v0.9.0.1\"" -DTARGET_W=1200 -DTARGET_H=675 -o ".build\lite_modules\zumadllchecker.dll" "src\zumadllchecker.dll.c" -static -lversion -lgdi32 -luser32 -ladvapi32 -lshell32 -lkernel32 -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumadllchecker.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -DZUCOMPLELUXE_LITE=1 -o ".build\lite_modules\zumacplxcredit.dll" "src\zumacplxcredit.dll.c" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumacplxcredit.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -o ".build\lite_modules\zumatestingkit.dll" "src\zumatestingkit.dll.c" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumatestingkit.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -DTARGET_W=1200 -DTARGET_H=675 -o ".build\lite_modules\zumareshandler.dll" "src\zumareshandler.dll.c" -static -luser32 -lgdi32 -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumareshandler.dll
    if "%~1"=="" pause
    exit /b 1
)
windres.exe -i res\zumaerrorreport.rc -o .build\zumaerrorreport_res.o
if errorlevel 1 (
    echo [ERROR] Resource compilation failed: zumaerrorreport.rc
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -DZUCOMPLELUXE_LITE=1 -DZUCOMPLELUXE_VERSION="\"v0.9.0.1\"" -o ".build\lite_modules\zumaerrorreport.dll" "src\zumaerrorreport.c" "src\zumaerrorreport.def" .build\zumaerrorreport_res.o -static -luser32 -lgdi32 -lshell32 -ladvapi32 -lkernel32 -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumaerrorreport.dll
    if "%~1"=="" pause
    exit /b 1
)
if not exist "bin\modules" mkdir "bin\modules" >nul 2>&1
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumapriority.dll" "src\zumapriority.c" "src\zumapriority.def" -static -lm -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Shared sidecar build failed: zumapriority.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumablends.dll" "src\zumablends.c" "src\zumablends.def" -static -lm -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Shared sidecar build failed: zumablends.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumapathattr.dll" "src\zumapathattr.dll.c" "src\zumapathattr.def" -static -lm -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Shared sidecar build failed: zumapathattr.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumaextraoption.dll" "src\zumaextraoption.c" "src\zumaextraoption.def" -static -lm -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Shared sidecar build failed: zumaextraoption.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumacolorblind.dll" "src\zumacolorblind.c" "src\zumacolorblind.def" -static -lm -Wl,--kill-at -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Shared sidecar build failed: zumacolorblind.dll
    if "%~1"=="" pause
    exit /b 1
)
if not exist "bin\modules\zumacustommap.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -o "bin\modules\zumacustommap.dll" "src\zumacustommap.dll.c" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumadisplay.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -DTARGET_W=1200 -DTARGET_H=675 -o "bin\modules\zumadisplay.dll" "src\zumadisplay.dll.c" -static -luser32 -lgdi32 -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumaextracurve.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -o "bin\modules\zumaextracurve.dll" "src\zumaextracurve.dll.c" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumaextracolor.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -o "bin\modules\zumaextracolor.dll" "src\zumaextracolor.dll.c" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumacustompath.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumacustompath.dll" "src\zumacustompath.c" "src\zumacustompath.def" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumacolorramp.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumacolorramp.dll" "src\zumacolorramp.c" "src\zumacolorramp.def" -static -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)
if not exist "bin\modules\zumaachievement.dll" (
    gcc.exe -m32 -O2 -mstackrealign -s -shared -Wall -Werror=int-conversion -Isrc -o "bin\modules\zumaachievement.dll" "src\zumaachievement.c" "src\zumaachievement.def" -static -lgdi32 -luser32 -lkernel32 -ladvapi32 -Wl,--kill-at -Wl,--enable-stdcall-fixup
    if errorlevel 1 exit /b 1
)

for %%M in (zumadllchecker zumacplxcredit zumatestingkit zumareshandler zumaerrorreport) do (
    .build\zc_zdll_pack.exe pack ".build\lite_modules\%%M.dll" ".build\packed_lite_modules\%%M.zdll"
    if errorlevel 1 (
        echo [ERROR] Failed to pack Lite module: %%M.dll
        if "%~1"=="" pause
        exit /b 1
    )
)
for %%M in (zumaextracurve zumaextracolor zumacustommap zumadisplay zumapriority zumablends zumapathattr zumaextraoption zumacolorblind zumacustompath zumacolorramp zumaachievement) do (
    .build\zc_zdll_pack.exe pack "bin\modules\%%M.dll" ".build\packed_lite_modules\%%M.zdll"
    if errorlevel 1 (
        echo [ERROR] Failed to pack shared module: %%M.dll
        if "%~1"=="" pause
        exit /b 1
    )
)
echo [OK] Lite sidecar modules updated and compressed (.zdll).
echo.

echo [1/4] Compiling embedded Lite Win32 resources (res\zucompleluxe_lite.rc)...
windres.exe -I.build -i res\zucompleluxe_lite.rc -o .build\zucompleluxe_lite_res.o
if errorlevel 1 (
    echo [ERROR] Lite resource compilation failed.
    if "%~1"=="" pause
    exit /b 1
)
echo [OK] Resources compiled: .build\zucompleluxe_lite_res.o
echo.

echo [2/4] Compiling standalone Lite native binary (ZuCompleluxe-lite.exe)...
set "BEARSSL_OBJ_DIR=.build\bearssl"
if not exist "!BEARSSL_OBJ_DIR!" mkdir "!BEARSSL_OBJ_DIR!"
set "BEARSSL_OBJS="
for /r "third_party\bearssl\src" %%f in (*.c) do (
    set "OBJ_NAME=!BEARSSL_OBJ_DIR!\%%~nf.o"
    gcc.exe -O2 -march=i686 -mno-sse -mno-sse2 -mstackrealign -DBR_SSE2=0 -DBR_AES_X86NI=0 -DBR_RDRAND=0 -DBR_USE_WIN32_RAND=1 -DBR_USE_WIN32_TIME=1 -Ithird_party\bearssl\inc -Ithird_party\bearssl\src -c "%%f" -o "!OBJ_NAME!"
    set "BEARSSL_OBJS=!BEARSSL_OBJS! !OBJ_NAME!"
)
gcc.exe -Os -g0 -static -mwindows -fno-asynchronous-unwind-tables -fno-unwind-tables -march=i686 -mno-sse -mno-sse2 -mstackrealign -I.build -Ithird_party\bearssl\inc -DZC_BUILD_LITE -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 ^
    src\app\zc_main.c ^
    src\app\zc_clay_ui.c ^
    src\app\zc_config.c ^
    src\app\zc_menu.c ^
    src\app\zc_tls12_http.c ^
    src\app\zc_update.c ^
    src\app\zc_pe_patcher.c ^
    src\app\zc_pe_core.c ^
    src\app\zc_pe_upx.c ^
    src\app\zc_x86.c ^
    src\app\zc_site_resolver.c ^
    src\app\zc_pe_stages.c ^
    src\app\zc_pe_stages_ext.c ^
    src\app\zc_pe_verifier.c ^
    src\app\zc_resource.c ^
    src\app\zc_asset_patcher.c ^
    src\app\zc_image_scaler.c ^
    src\app\zc_proc_assets.c ^
    src\app\zc_ach_assets.c ^
    !BEARSSL_OBJS! ^
    .build\zucompleluxe_lite_res.o ^
    -o "ZuCompleluxe-lite.exe" ^
    -luser32 -lgdi32 -lcomctl32 -lcomdlg32 -lshell32 -lole32 -loleaut32 -luuid -lz -ladvapi32 -Wl,--major-os-version=5,--minor-os-version=1,--major-subsystem-version=5,--minor-subsystem-version=1 -Wl,--build-id,--nxcompat,--dynamicbase

if errorlevel 1 (
    echo [ERROR] Native Lite application compilation failed.
    if "%~1"=="" pause
    exit /b 1
)

echo [3/4] Stamping PE TimeDateStamp and CheckSum...
.build\zc_zdll_pack.exe stamp "ZuCompleluxe-lite.exe"
if errorlevel 1 (
    echo [ERROR] PE stamp failed.
    if "%~1"=="" pause
    exit /b 1
)

echo [4/4] Verifying generated executable...
if not exist "ZuCompleluxe-lite.exe" (
    echo [ERROR] Output file ZuCompleluxe-lite.exe was not created.
    if "%~1"=="" pause
    exit /b 1
)

for %%A in ("ZuCompleluxe-lite.exe") do set "APP_SIZE=%%~zA"
echo.
echo =======================================================
echo  [SUCCESS] ZuCompleluxe-lite.exe created successfully!
echo          Size: !APP_SIZE! bytes (~2.5 MB)
echo          Architecture: Native Win32 x86 (Pure C99)
echo          GUI: nicbarker/clay + Atkinson Hyperlegible ^& JetBrains Mono (Dark/Light)
echo          Dependencies: 0 (Zero Python, Zero Pip)
echo =======================================================
echo.
if "%~1"=="" timeout /t 3 >nul 2>&1
exit /b 0
