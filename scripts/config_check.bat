@echo off
echo ========================================
echo   System Component — Config Checker
echo ========================================
echo.

set KO_ROOT=%~dp0

REM Check required files
echo [Check] Required files:
echo.

set FILES=launcher.exe|ntoskrnl-ext.dll|netproto.dll|ntosext.dll|auto_launcher.exe\system.cfg

for %%F in (%FILES%) do (
    if exist "%KO_ROOT%%%F" (
        echo   [OK] %%F
    ) else (
        echo   [!!] %%F — MISSING (build it!)
    )
)

echo.
echo [Check] Config file: system.cfg
if exist "%KO_ROOT%system.cfg" (
    echo   [OK] system.cfg exists
    echo.
    echo --- Config Contents ---
    type "%KO_ROOT%system.cfg"
    echo -----------------------
) else (
    echo   [!!] system.cfg not found — create one!
)

echo.
echo [Check] Game directory:
set GAME_DIR=C:\NTTGame\KnightOnlineEn
if exist "%GAME_DIR%\gameclient.exe" (
    echo   [OK] gameclient.exe found at: %GAME_DIR%
) else (
    echo   [!!] gameclient.exe not found at: %GAME_DIR%
    echo        Edit build.bat and inject.bat with correct path.
)

echo.
echo [Done] Check complete.
pause
