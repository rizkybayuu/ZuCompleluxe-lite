@echo off
setlocal EnableDelayedExpansion
set "SCRIPT_PATH=%~f0"
cd /d "%~dp0"

REM =======================================================================
REM 0. Check non-interactive / CI flag & parameters
REM =======================================================================
set "NON_INTERACTIVE=0"
set "CLI_ZUMA_DIR="
set "CLI_CUSTOM_W="
set "CLI_CUSTOM_H="

:ParseArgs
if "%~1"=="" goto DoneParseArgs
if /i "%~1"=="/yes" (
    set "NON_INTERACTIVE=1"
    shift
    goto ParseArgs
)
if /i "%~1"=="-y" (
    set "NON_INTERACTIVE=1"
    shift
    goto ParseArgs
)
if /i "%~1"=="/y" (
    set "NON_INTERACTIVE=1"
    shift
    goto ParseArgs
)
if /i "%~1"=="--non-interactive" (
    set "NON_INTERACTIVE=1"
    shift
    goto ParseArgs
)
if /i "%~1"=="-w" (
    set "CLI_CUSTOM_W=%~2"
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="--width" (
    set "CLI_CUSTOM_W=%~2"
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="-h" (
    set "CLI_CUSTOM_H=%~2"
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="--height" (
    set "CLI_CUSTOM_H=%~2"
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="--res" (
    for /f "tokens=1,2 delims=xX" %%a in ("%~2") do (
        set "CLI_CUSTOM_W=%%a"
        set "CLI_CUSTOM_H=%%b"
    )
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="--dir" (
    set "CLI_ZUMA_DIR=%~2"
    shift
    shift
    goto ParseArgs
)
if /i "%~1"=="-d" (
    set "CLI_ZUMA_DIR=%~2"
    shift
    shift
    goto ParseArgs
)
if "!CLI_ZUMA_DIR!"=="" (
    set "CLI_ZUMA_DIR=%~1"
    shift
    goto ParseArgs
)
shift
goto ParseArgs
:DoneParseArgs

if defined CI set "NON_INTERACTIVE=1"
if "!NON_INTERACTIVE!"=="1" set "ZUMA_KEEP_OPEN=1"

REM =======================================================================
REM 0.1 Keep Console Open Check (for Explorer double-click only)
REM =======================================================================
if not defined ZUMA_KEEP_OPEN (
    set "ZUMA_KEEP_OPEN=1"
    cmd /k "call "%SCRIPT_PATH%" %*"
    exit /b
)

REM 1. Terminate game if running to prevent file locks
taskkill /f /im Zuma.exe >nul 2>&1

echo =======================================================
echo    ZuCompleluxe v0.6.2 Lite - 1-Click Game Patcher ^& Builder
echo    Direct Installation Folder Patcher - Lite Edition
echo =======================================================
echo.

REM =======================================================================
REM [PRIORITY 0] Target Zuma Deluxe Folder Selection
REM =======================================================================
set "TARGET_ZUMA_DIR="
set "CLI_TARGET_EXE="

REM Check CLI argument first
if not "!CLI_ZUMA_DIR!"=="" (
    if exist "!CLI_ZUMA_DIR!\Zuma.exe" (
        set "TARGET_ZUMA_DIR=!CLI_ZUMA_DIR!"
    ) else if exist "!CLI_ZUMA_DIR!\*" (
        set "TARGET_ZUMA_DIR=!CLI_ZUMA_DIR!"
    ) else if exist "!CLI_ZUMA_DIR!" (
        for %%F in ("!CLI_ZUMA_DIR!") do (
            set "TARGET_ZUMA_DIR=%%~dpF"
            set "CLI_TARGET_EXE=%%~nxF"
        )
    )
)

REM If not provided via CLI, launch modern File Explorer dialog (interactive mode only)
if "!TARGET_ZUMA_DIR!"=="" if "!NON_INTERACTIVE!"=="0" (
    echo [PROMPT] Opening folder selection dialog...
    echo Please select your Zuma Deluxe installation folder in File Explorer and click "Patch Folder".
    echo.
    if exist "builder\select_folder.ps1" (
        for /f "usebackq delims=" %%f in (`powershell -NoProfile -ExecutionPolicy Bypass -File "builder\select_folder.ps1"`) do (
            set "TARGET_ZUMA_DIR=%%f"
        )
    ) else if exist "builder\select_folder.py" (
        for /f "usebackq delims=" %%f in (`python "builder\select_folder.py"`) do (
            set "TARGET_ZUMA_DIR=%%f"
        )
    )
)

if not "!TARGET_ZUMA_DIR!"=="" goto HaveTargetDir

REM Fallback prompt if GUI was closed or cancelled
if "!NON_INTERACTIVE!"=="1" (
    echo [ERROR] No Zuma directory specified in non-interactive mode.
    exit /b 1
)
echo [PROMPT] Enter Zuma Deluxe installation folder path or press Enter to cancel:
set /p USER_INPUT_PATH="> "
if "!USER_INPUT_PATH!"=="" (
    echo [CANCELLED] Operation cancelled by user.
    pause
    exit /b 1
)
set "USER_INPUT_PATH=!USER_INPUT_PATH:"=!"
if "!USER_INPUT_PATH:~-1!"=="\" set "USER_INPUT_PATH=!USER_INPUT_PATH:~0,-1!"
if "!USER_INPUT_PATH:~-1!"=="/" set "USER_INPUT_PATH=!USER_INPUT_PATH:~0,-1!"
set "TARGET_ZUMA_DIR=!USER_INPUT_PATH!"

:HaveTargetDir
REM Strip trailing slashes safely
if "!TARGET_ZUMA_DIR:~-1!"=="\" set "TARGET_ZUMA_DIR=!TARGET_ZUMA_DIR:~0,-1!"
if "!TARGET_ZUMA_DIR:~-1!"=="/" set "TARGET_ZUMA_DIR=!TARGET_ZUMA_DIR:~0,-1!"

if not exist "!TARGET_ZUMA_DIR!\*" (
    echo.
    echo ===================================================================
    echo  [ERROR] Invalid folder or path not found:
    echo  "!TARGET_ZUMA_DIR!"
    echo ===================================================================
    echo.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)

echo [OK] Target Folder : "!TARGET_ZUMA_DIR!"
echo.

REM =======================================================================
REM [PRIORITY 1] Adaptive Python Environment & Dependencies Setup
REM Bootstrapped early so executable discovery & unpack tools can execute
REM =======================================================================
set "BUILD_TMP=.build"
if not exist "!BUILD_TMP!" mkdir "!BUILD_TMP!" >nul 2>&1

call builder\bootstrap.bat ensure_python
if errorlevel 1 (
    echo [ERROR] Failed to prepare Python environment.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)

call builder\bootstrap.bat ensure_pydeps
if errorlevel 1 (
    echo [ERROR] Failed to verify Python build dependencies.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

REM =======================================================================
REM [PRIORITY 2] Discover Target Executable (Option C Adaptive Discovery)
REM =======================================================================
set "TARGET_EXE_NAME="
if not "!CLI_TARGET_EXE!"=="" (
    if exist "!TARGET_ZUMA_DIR!\!CLI_TARGET_EXE!" set "TARGET_EXE_NAME=!CLI_TARGET_EXE!"
)

if "!TARGET_EXE_NAME!"=="" (
    set "FIND_ARGS="!TARGET_ZUMA_DIR!""
    if "!NON_INTERACTIVE!"=="1" set "FIND_ARGS=!FIND_ARGS! --non-interactive"
    del /f /q "!BUILD_TMP!\target_exe.txt" >nul 2>&1
    "!PYTHON_BIN!" "builder\find_target_exe.py" !FIND_ARGS! > "!BUILD_TMP!\target_exe.txt"
    if exist "!BUILD_TMP!\target_exe.txt" (
        set /p TARGET_EXE_NAME=<"!BUILD_TMP!\target_exe.txt"
        del /f /q "!BUILD_TMP!\target_exe.txt" >nul 2>&1
    )
)

if "!TARGET_EXE_NAME!"=="" (
    echo.
    echo ===================================================================
    echo  [ERROR] No valid Zuma Deluxe executable found in:
    echo  "!TARGET_ZUMA_DIR!"
    echo ===================================================================
    echo.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)

taskkill /f /im "!TARGET_EXE_NAME!" >nul 2>&1
echo [OK] Target Executable : "!TARGET_EXE_NAME!"
echo.

REM =======================================================================
REM [PRIORITY 2.5] Target Game Resolution Selection
REM Default: 640x480 (Vanilla baseline unless overridden by CLI flags or prompt)
REM =======================================================================
set "CUSTOM_W=640"
set "CUSTOM_H=480"
if defined CLI_CUSTOM_W set "CUSTOM_W=!CLI_CUSTOM_W!"
if defined CLI_CUSTOM_H set "CUSTOM_H=!CLI_CUSTOM_H!"

if "!NON_INTERACTIVE!"=="1" (
    if not defined CLI_CUSTOM_W (
        echo [ERROR] Non-interactive build requires explicit resolution flags: -w 1200 -h 675 ^(or --res 1200x675^).
        echo [ERROR] Omission of resolution flags risks silent regression to 640x480.
        echo [ERROR] Official build command:
        echo         !SCRIPT_NAME! --dir "!TARGET_ZUMA_DIR!" --non-interactive -w 1200 -h 675
        exit /b 1
    )
    if not defined CLI_CUSTOM_H (
        echo [ERROR] Non-interactive build requires explicit resolution flags: -w 1200 -h 675 ^(or --res 1200x675^).
        echo [ERROR] Omission of resolution flags risks silent regression to 640x480.
        echo [ERROR] Official build command:
        echo         !SCRIPT_NAME! --dir "!TARGET_ZUMA_DIR!" --non-interactive -w 1200 -h 675
        exit /b 1
    )
)

if "!NON_INTERACTIVE!"=="0" if not defined CLI_CUSTOM_W if not defined CLI_CUSTOM_H (
    echo -------------------------------------------------------
    echo  [RESOLUTION] Target Game Resolution
    echo -------------------------------------------------------
    echo  1. Vanilla Default ^(640x480^) [Default]
    echo  2. Zuma Compleluxe Standard ^(1200x675^)
    echo  3. Custom Resolution
    echo.
    set "RES_CHOICE="
    set /p "RES_CHOICE=Select resolution option [1-3, default=1]: "
    if "!RES_CHOICE!"=="2" (
        set "CUSTOM_W=1200"
        set "CUSTOM_H=675"
    ) else if "!RES_CHOICE!"=="3" (
        set /p "CUSTOM_W=Enter width  [min 480, default=1200]: "
        if "!CUSTOM_W!"=="" set "CUSTOM_W=1200"
        set /p "CUSTOM_H=Enter height [min 320, default=675]: "
        if "!CUSTOM_H!"=="" set "CUSTOM_H=675"
    ) else (
        set "CUSTOM_W=640"
        set "CUSTOM_H=480"
    )
)

REM Enforce strict minimum resolution limit: 480x320
if !CUSTOM_W! LSS 480 (
    echo [WARNING] Requested width !CUSTOM_W! is below minimum allowed ^(480x320^). Clamping to 480.
    set "CUSTOM_W=480"
)
if !CUSTOM_H! LSS 320 (
    echo [WARNING] Requested height !CUSTOM_H! is below minimum allowed ^(480x320^). Clamping to 320.
    set "CUSTOM_H=320"
)

set "CUSTOM_RES=0"
if not "!CUSTOM_W!"=="640" set "CUSTOM_RES=1"
if not "!CUSTOM_H!"=="480" set "CUSTOM_RES=1"

if "!CUSTOM_RES!"=="1" (
    echo [RESOLUTION] Target: !CUSTOM_W!x!CUSTOM_H! ^(Custom resolution engine enabled^)
) else (
    echo [RESOLUTION] Target: 640x480 ^(Vanilla default - Custom resolution skipped^)
)
echo.

REM =======================================================================
REM [PRIORITY 3] Single-Backup Architecture & Idempotency Management
REM modules\bak\ contains strictly ONE backup file: modules\bak\Zuma.exe
REM Decompression to uncompressed baseline is strictly an ephemeral
REM build-time step in .build\temp_unpacked.exe, purged upon build completion.
REM =======================================================================
set "BAK_DIR=!TARGET_ZUMA_DIR!\modules\bak"
if not exist "!BAK_DIR!" mkdir "!BAK_DIR!" >nul 2>&1

REM Migrate legacy backups if present to single-backup standard
if exist "!TARGET_ZUMA_DIR!\Zuma.exe.bak" (
    if not exist "!BAK_DIR!\Zuma.exe" move /y "!TARGET_ZUMA_DIR!\Zuma.exe.bak" "!BAK_DIR!\Zuma.exe" >nul
    if exist "!TARGET_ZUMA_DIR!\Zuma.exe.bak" del /f /q "!TARGET_ZUMA_DIR!\Zuma.exe.bak" >nul
)
if exist "!BAK_DIR!\Zuma.exe.orig" (
    if not exist "!BAK_DIR!\Zuma.exe" move /y "!BAK_DIR!\Zuma.exe.orig" "!BAK_DIR!\Zuma.exe" >nul
    if exist "!BAK_DIR!\Zuma.exe.orig" del /f /q "!BAK_DIR!\Zuma.exe.orig" >nul
)
if exist "!BAK_DIR!\!TARGET_EXE_NAME!.orig" (
    if not exist "!BAK_DIR!\Zuma.exe" move /y "!BAK_DIR!\!TARGET_EXE_NAME!.orig" "!BAK_DIR!\Zuma.exe" >nul
    if exist "!BAK_DIR!\!TARGET_EXE_NAME!.orig" del /f /q "!BAK_DIR!\!TARGET_EXE_NAME!.orig" >nul
)
if exist "!BAK_DIR!\Zuma.base.exe" del /f /q "!BAK_DIR!\Zuma.base.exe" >nul

set "BAK_ORIG=!BAK_DIR!\Zuma.exe"

REM Check if single backup already exists
if exist "!BAK_ORIG!" (
    echo [BACKUP] Using existing immutable backup: "!BAK_ORIG!"
) else (
    REM Check if target is already patched with ZuCompleluxe sections
    "!PYTHON_BIN!" -c "import pefile,sys; pe=pefile.PE(sys.argv[1], fast_load=True); names=[s.Name.rstrip(b'\0').decode('latin1', 'ignore') for s in pe.sections]; pe.close(); sys.exit(0 if any(n in names for n in ('.zldr','.zdata','.zcol','.zcm','.zcc','.ztk')) else 1)" "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" >nul 2>&1
    if not errorlevel 1 (
        echo.
        echo ===================================================================
        echo  [ERROR] Target executable '!TARGET_EXE_NAME!' is already patched with
        echo         ZuCompleluxe sections ^(.zldr/.zdata^), and no clean backup
        echo         was found in modules\bak\Zuma.exe.
        echo.
        echo         Cannot create vanilla baseline from an already patched binary.
        echo         Please restore your original game executable and retry.
        echo ===================================================================
        echo.
        if "!NON_INTERACTIVE!"=="0" pause
        exit /b 1
    )

    echo [BACKUP] Creating single original backup: !TARGET_EXE_NAME! -^> "!BAK_ORIG!" ...
    copy /y "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" "!BAK_ORIG!" >nul
)

REM Ephemeral uncompressed baseline in .build: !BUILD_TMP!\temp_unpacked.exe
set "SRC_VANILLA=!BUILD_TMP!\temp_unpacked.exe"
echo [BASELINE] Establishing ephemeral uncompressed baseline...
"!PYTHON_BIN!" "builder\ensure_unpacked.py" "!BAK_ORIG!" --out "!SRC_VANILLA!"
set "UNPACK_CODE=!ERRORLEVEL!"

if !UNPACK_CODE! EQU 2 (
    echo [INFO] UPX compressed binary detected. Bootstrapping UPX tool...
    call builder\bootstrap.bat ensure_upx
    if errorlevel 1 (
        echo [ERROR] Failed to obtain UPX tool.
        if "!NON_INTERACTIVE!"=="0" pause
        exit /b 1
    )
    echo [RETRY] Decompressing baseline executable...
    "!PYTHON_BIN!" "builder\ensure_unpacked.py" "!BAK_ORIG!" --out "!SRC_VANILLA!"
    set "UNPACK_CODE=!ERRORLEVEL!"
)

if !UNPACK_CODE! NEQ 0 (
    echo.
    echo ===================================================================
    echo  [ERROR] Failed to establish clean baseline executable ^(code: !UNPACK_CODE!^).
    if !UNPACK_CODE! EQU 2 echo  UPX decompression failed ^(header may be modified or scrubbed^).
    if !UNPACK_CODE! EQU 3 echo  Unsupported packer or invalid post-unpack structure.
    echo ===================================================================
    echo.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)

for %%A in ("!SRC_VANILLA!") do set "ZUMA_SIZE=%%~zA"
echo [INFO] Vanilla baseline confirmed: !ZUMA_SIZE! bytes.
echo.

REM =======================================================================
REM [PRIORITY 4] Adaptive 32-bit Compiler Detection
REM Probes GCC 32-bit -> Zig CC fallback -> w64devkit i686 portable
REM =======================================================================
call builder\bootstrap.bat detect_compiler
if errorlevel 1 (
    echo [ERROR] Failed to locate or prepare a 32-bit compiler.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

REM =======================================================================
REM [PRIORITY 3] Initialize Target Modules Directory
REM =======================================================================
if not exist "!TARGET_ZUMA_DIR!\modules" (
    echo [INFO] Creating directory: "!TARGET_ZUMA_DIR!\modules"
    mkdir "!TARGET_ZUMA_DIR!\modules"
)

REM =======================================================================
REM [PRIORITY 4] Building Sidecar DLLs (Lite: 8 Sidecars)
REM Purge excluded sidecars from target modules directory so installation is strictly Lite
for %%D in (zumawebpbg.dll zumawebpsprite.dll zumaextrapath.dll zumaextracolor.dll) do (
    if exist "!TARGET_ZUMA_DIR!\modules\%%D" del /f /q "!TARGET_ZUMA_DIR!\modules\%%D" >nul 2>&1
    if exist "!TARGET_ZUMA_DIR!\%%D" del /f /q "!TARGET_ZUMA_DIR!\%%D" >nul 2>&1
)
for %%D in (zumadllchecker.dll zumacustommap.dll zumacplxcredit.dll zumatestingkit.dll zumadisplay.dll zumareshandler.dll zumapriolayer.dll zumapathattr.dll) do (
    if exist "!TARGET_ZUMA_DIR!\%%D" del /f /q "!TARGET_ZUMA_DIR!\%%D" >nul 2>&1
)

set "DLL_STATUS_zumawebpbg.dll=skipped (omitted in lite)"
set "DLL_STATUS_zumawebpsprite.dll=skipped (omitted in lite)"
set "DLL_STATUS_zumaextrapath.dll=skipped (omitted in lite)"
set "DLL_STATUS_zumaextracolor.dll=skipped (omitted in lite)"

echo -------------------------------------------------------
echo  [FILE 1/8] Building zumadllchecker.dll - Lite Diagnostic Gatekeeper ...
echo -------------------------------------------------------
set "OUT=zumadllchecker.dll"
set "SRC=src\zumadllchecker.dll.c"
set "EXPORT=ZDC_RunChecker"
set "XFLAGS=-DZUCOMPLELUXE_LITE=1 -DTARGET_W=!CUSTOM_W! -DTARGET_H=!CUSTOM_H!"
set "LIBS=-lversion -luxtheme -ldwmapi -lgdi32 -luser32 -ladvapi32 -lshell32 -lkernel32"
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumadllchecker.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 2/8] Building zumacustommap.dll - Gauntlet Custom Map Sidecar ...
echo -------------------------------------------------------
set "OUT=zumacustommap.dll"
set "SRC=src\zumacustommap.dll.c"
set "EXPORT=zcm_AdjustCount"
set "XFLAGS="
set "LIBS="
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumacustommap.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 3/8] Building zumacplxcredit.dll - Developer Credits Sidecar ...
echo -------------------------------------------------------
set "OUT=zumacplxcredit.dll"
set "SRC=src\zumacplxcredit.dll.c"
set "EXPORT=ZCC_GetCreditsTable"
set "XFLAGS=-DZUCOMPLELUXE_LITE=1"
set "LIBS="
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumacplxcredit.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 4/8] Building zumatestingkit.dll - Developer Testing Kit Sidecar ...
echo -------------------------------------------------------
set "OUT=zumatestingkit.dll"
set "SRC=src\zumatestingkit.dll.c"
set "EXPORT=ZTK_IsActive"
set "XFLAGS="
set "LIBS="
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumatestingkit.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 5/8] Building zumadisplay.dll - Display ^& Window Driver ...
echo -------------------------------------------------------
set "OUT=zumadisplay.dll"
set "SRC=src\zumadisplay.dll.c"
set "EXPORT=ZDISP_IsActive"
set "XFLAGS=-DTARGET_W=!CUSTOM_W! -DTARGET_H=!CUSTOM_H!"
set "LIBS=-luser32 -lgdi32"
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumadisplay.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 6/8] Building zumareshandler.dll - Resolution ^& UI Layout Patcher ...
echo -------------------------------------------------------
set "OUT=zumareshandler.dll"
set "SRC=src\zumareshandler.dll.c"
set "EXPORT=ZRH_IsActive"
set "XFLAGS=-DTARGET_W=!CUSTOM_W! -DTARGET_H=!CUSTOM_H!"
set "LIBS=-luser32 -lgdi32"
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumareshandler.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.
echo -------------------------------------------------------
echo  [FILE 7/8] Building zumapriolayer.dll - High-Priority Layer ^& Earthquake Engine ...
echo -------------------------------------------------------
set "OUT=zumapriolayer.dll"
set "SRC=src\zumapriolayer.c src\zumapriolayer.def"
set "EXPORT=ZPL_Init"
set "XFLAGS="
set "LIBS=-lm"
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumapriolayer.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

echo -------------------------------------------------------
echo  [FILE 8/8] Building zumapathattr.dll - Curve Engine ^& Teleport Driver ...
echo -------------------------------------------------------
set "OUT=zumapathattr.dll"
set "SRC=src\zumapathattr.dll.c src\zumapathattr.def"
set "EXPORT=ZPA_IsActive"
set "XFLAGS="
set "LIBS=-lm"
call builder\bootstrap.bat compile_dll
if errorlevel 1 (
    echo [ERROR] zumapathattr.dll build failed.
    if "!NON_INTERACTIVE!"=="0" pause
    exit /b 1
)
echo.

REM =======================================================================
echo -------------------------------------------------------
echo  [LITE] Omitted Feature Sidecars in Lite Edition:
echo  - zumawebpbg.dll / zumawebpsprite.dll (Animated WebP Engine)
echo  - zumaextrapath.dll (Multi-Path Subsystem)
echo  - zumaextracolor.dll (12-Ball Color Palettes)
echo -------------------------------------------------------
echo.

REM [PRIORITY 5] Synthesizing and Patching Executable
REM =======================================================================
echo -------------------------------------------------------
echo  Patching !TARGET_EXE_NAME! into "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" ...
echo -------------------------------------------------------
set "PATCH_LOG=!BUILD_TMP!\patch.log"
del /f /q "!PATCH_LOG!" >nul 2>&1
set "ALL_OK=1"

REM 1. Inject static sidecar imports into .zdata
echo [PATCH 1/6] Injecting static sidecar imports into .zdata ...
"!PYTHON_BIN!" "builder\patch_imports.py" "!SRC_VANILLA!" "!BUILD_TMP!\Zuma.exe" --lite >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_imports.py"
    goto PatchFailed
)
echo [OK] Static sidecar imports injected successfully.

REM 6. Custom Map Gauntlet support via .zcm and zumacustommap.dll
echo [PATCH 2/6] Applying Custom Map Gauntlet support via .zcm and zumacustommap.dll ...
"!PYTHON_BIN!" "builder\patch_custommap.py" "!BUILD_TMP!\Zuma.exe" "!BUILD_TMP!\Zuma.exe" >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_custommap.py"
    goto PatchFailed
)
echo [OK] Custom Map Gauntlet support applied successfully.

REM 7. Developer Credits via .zcc and zumacplxcredit.dll
echo [PATCH 3/6] Applying Developer Credits support via .zcc and zumacplxcredit.dll ...
"!PYTHON_BIN!" "builder\patch_zccredit.py" "!BUILD_TMP!\Zuma.exe" "!BUILD_TMP!\Zuma.exe" >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_zccredit.py"
    goto PatchFailed
)
echo [OK] Developer Credits support applied successfully.

REM 8. Developer Testing Kit via .ztk and zumatestingkit.dll
echo [PATCH 4/6] Applying Developer Testing Kit support via .ztk and zumatestingkit.dll ...
"!PYTHON_BIN!" "builder\patch_testingkit.py" "!BUILD_TMP!\Zuma.exe" "!BUILD_TMP!\Zuma.exe" >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_testingkit.py"
    goto PatchFailed
)
echo [OK] Developer Testing Kit support applied successfully.

REM 5. High-Priority Sprite & Cutout Layer + Earthquake Bake Caves via .zprio and zumapriolayer.dll
echo [PATCH 5/6] Applying High-Priority Layer ^& Earthquake Bake via .zprio and zumapriolayer.dll ...
"!PYTHON_BIN!" "builder\patch_priolayer.py" "!BUILD_TMP!\Zuma.exe" "!BUILD_TMP!\Zuma.exe" >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_priolayer.py"
    goto PatchFailed
)
echo [OK] High-Priority Layer ^& Earthquake Bake applied successfully.

REM 6. Resolution ^& Viewport Config via .zres and zumareshandler.dll
echo [PATCH 6/6] Applying Resolution ^& Viewport Config ^(!CUSTOM_W!x!CUSTOM_H!^) via .zres and zumareshandler.dll ...
"!PYTHON_BIN!" "builder\patch_customres.py" "!BUILD_TMP!\Zuma.exe" "!BUILD_TMP!\Zuma.exe" -W !CUSTOM_W! -H !CUSTOM_H! >"!PATCH_LOG!" 2>&1
if errorlevel 1 (
    set "FAILED_PATCH_STEP=builder\patch_customres.py"
    goto PatchFailed
)
echo [OK] Resolution ^& Viewport Config applied successfully.

REM Deploy patched executable to target folder
copy /y "!BUILD_TMP!\Zuma.exe" "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" >nul
if errorlevel 1 (
    set "FAILED_PATCH_STEP=copy Zuma.exe to !TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!"
    goto PatchFailed
)
echo [OK] Patched !TARGET_EXE_NAME! successfully deployed to "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!"
echo.
goto PatchAssets

:PatchFailed
echo.
echo ===================================================================
echo  [ERROR] Binary patching failed at step: !FAILED_PATCH_STEP!
if exist "!PATCH_LOG!" (
    echo  Detailed log follows:
    echo ---------------------------------------------------------------
    type "!PATCH_LOG!"
    echo ---------------------------------------------------------------
)
echo ===================================================================
echo.
set "ALL_OK=0"
goto BuildSummary

:PatchAssets
REM =======================================================================
REM [PRIORITY 6] Patching Assets, Colors & XML Definitions
REM =======================================================================
echo -------------------------------------------------------
echo  Patching Game XMLs and Assets (Lite: 6 Colors Max) ...
echo -------------------------------------------------------
if exist "builder\patch_assets.py" (
    "!PYTHON_BIN!" "builder\patch_assets.py" "!TARGET_ZUMA_DIR!" --lite >"!BUILD_TMP!\patch_assets.log" 2>&1
    if errorlevel 1 (
        echo [ERROR] Asset patch failed! Detailed log from !BUILD_TMP!\patch_assets.log:
        echo -------------------------------------------------------
        type "!BUILD_TMP!\patch_assets.log"
        echo -------------------------------------------------------
        set "ALL_OK=0"
    ) else (
        echo [OK] Game XMLs and color assets updated successfully.
    )
) else (
    echo [ERROR] builder\patch_assets.py not found!
    set "ALL_OK=0"
)
echo.

if "!CUSTOM_RES!"=="1" (
    echo -------------------------------------------------------
    echo  Generating Scaled Assets for !CUSTOM_W!x!CUSTOM_H! into imagescustomres ...
    echo -------------------------------------------------------
    if exist "builder\patch_customres_assets.py" (
        "!PYTHON_BIN!" "builder\patch_customres_assets.py" "!TARGET_ZUMA_DIR!" -W !CUSTOM_W! -H !CUSTOM_H! >"!BUILD_TMP!\patch_customres_assets.log" 2>&1
        if errorlevel 1 (
            echo [ERROR] Custom resolution asset generation failed! Detailed log from !BUILD_TMP!\patch_customres_assets.log:
            echo -------------------------------------------------------
            type "!BUILD_TMP!\patch_customres_assets.log"
            echo -------------------------------------------------------
            set "ALL_OK=0"
        ) else (
            echo [OK] Scaled visual assets generated into "!TARGET_ZUMA_DIR!\imagescustomres".
        )
    ) else (
        echo [ERROR] builder\patch_customres_assets.py not found!
        set "ALL_OK=0"
    )
    echo.
)

REM =======================================================================
REM [PRIORITY 7] Verification Summary & Integrity Check
REM =======================================================================
:BuildSummary
call builder\bootstrap.bat print_summary

if exist "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" if exist "builder\verify_pe.py" (
    echo.
    echo [INFO] Running PE structural verification...
    "!PYTHON_BIN!" "builder\verify_pe.py" "!TARGET_ZUMA_DIR!\!TARGET_EXE_NAME!" "!SRC_VANILLA!" "!TARGET_ZUMA_DIR!" --lite
    if errorlevel 1 set "ALL_OK=0"
)

if exist "!BUILD_TMP!" rmdir /s /q "!BUILD_TMP!" >nul 2>&1

echo =======================================================
if "!ALL_OK!"=="1" (
    echo.
    echo  [SUCCESS] Zuma Deluxe successfully patched in:
    echo          "!TARGET_ZUMA_DIR!"
    echo.
) else (
    echo.
    echo  [WARNING] Some files or checks failed. Check log above.
    echo.
)

if "!NON_INTERACTIVE!"=="0" pause
exit /b 0
