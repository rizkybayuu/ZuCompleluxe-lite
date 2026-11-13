@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0"

REM Close previous running instances if any
taskkill /f /im ZuCompleluxe-lite.exe >nul 2>&1

echo =======================================================
echo    ZuCompleluxe v0.7 Lite - Native Standalone App Builder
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

echo [0/3] Rebuilding Lite core sidecar modules (.build\lite_modules\...)...
if not exist ".build\lite_modules" mkdir ".build\lite_modules" >nul 2>&1
gcc.exe -m32 -O2 -s -shared -Wall -Werror=int-conversion -DZUCOMPLELUXE_LITE=1 -DZUCOMPLELUXE_VERSION="\"v0.7\"" -DTARGET_W=1200 -DTARGET_H=675 -o ".build\lite_modules\zumadllchecker.dll" "src\zumadllchecker.dll.c" -static -lversion -luxtheme -ldwmapi -lgdi32 -luser32 -ladvapi32 -lshell32 -lkernel32 -Wl,--kill-at -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumadllchecker.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -s -shared -Wall -Werror=int-conversion -DZUCOMPLELUXE_LITE=1 -o ".build\lite_modules\zumacplxcredit.dll" "src\zumacplxcredit.dll.c" -static -Wl,--kill-at -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumacplxcredit.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -s -shared -Wall -Werror=int-conversion -o ".build\lite_modules\zumatestingkit.dll" "src\zumatestingkit.dll.c" -static -Wl,--kill-at -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumatestingkit.dll
    if "%~1"=="" pause
    exit /b 1
)
gcc.exe -m32 -O2 -s -shared -Wall -Werror=int-conversion -DTARGET_W=1200 -DTARGET_H=675 -o ".build\lite_modules\zumareshandler.dll" "src\zumareshandler.dll.c" -static -luser32 -lgdi32 -Wl,--kill-at -Wl,--no-insert-timestamp -Wl,--enable-stdcall-fixup
if errorlevel 1 (
    echo [ERROR] Lite sidecar build failed: zumareshandler.dll
    if "%~1"=="" pause
    exit /b 1
)
if not exist "bin\Zuma_full.exe" (
    if not exist "bin\modules" mkdir "bin\modules" >nul 2>&1
    copy /y ".build\lite_modules\*.dll" "bin\modules\" >nul 2>&1
)
echo [OK] Lite sidecar modules updated in .build\lite_modules\.
echo.

echo [1/3] Compiling embedded Lite Win32 resources (res\zucompleluxe_lite.rc)...
windres.exe -i res\zucompleluxe_lite.rc -o .build\zucompleluxe_lite_res.o
if errorlevel 1 (
    echo [ERROR] Lite resource compilation failed.
    if "%~1"=="" pause
    exit /b 1
)
echo [OK] Resources compiled: .build\zucompleluxe_lite_res.o
echo.

echo [2/3] Compiling standalone Lite native binary (ZuCompleluxe-lite.exe)...
gcc.exe -O2 -s -mwindows -DZC_BUILD_LITE -D_WIN32_WINNT=0x0600 ^
    src\app\zc_main.c ^
    src\app\zc_clay_ui.c ^
    src\app\zc_config.c ^
    src\app\zc_menu.c ^
    src\app\zc_update.c ^
    src\app\zc_pe_patcher.c ^
    src\app\zc_pe_core.c ^
    src\app\zc_pe_verifier.c ^
    src\app\zc_resource.c ^
    src\app\zc_asset_patcher.c ^
    src\app\zc_image_scaler.c ^
    .build\zucompleluxe_lite_res.o ^
    -o "ZuCompleluxe-lite.exe" ^
    -luser32 -lgdi32 -lcomctl32 -lshell32 -lole32 -luuid -ldwmapi -luxtheme -lwininet -lz -lgdiplus -lshlwapi -lcrypt32 -ladvapi32

if errorlevel 1 (
    echo [ERROR] Native Lite application compilation failed.
    if "%~1"=="" pause
    exit /b 1
)

echo [3/3] Verifying generated executable...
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
