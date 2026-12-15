@echo off
echo ========================================
echo   Game Helper — Manual Deploy Tool
echo ========================================
echo.

set KO_GAME_DIR=C:\NTTGame\KnightOnlineEn

REM Check if game directory exists
if not exist "%KO_GAME_DIR%" (
    echo [!] Game directory not found: %KO_GAME_DIR%
    echo    Please set the correct path.
    pause
    exit /b 1
)

REM Check if required DLLs exist
set MISSING=0
if not exist "%~dp0ntosext.dll" (
    echo [!] ntosext.dll not found in current directory
    set MISSING=1
)
if not exist "%~dp0netproto.dll" (
    echo [!] netproto.dll not found in current directory
    set MISSING=1
)

if %MISSING%==1 (
    echo [!] Missing DLLs. Build first with build.bat
    pause
    exit /b 1
)

echo [*] Found KO directory: %KO_GAME_DIR%
echo [*] Components found:
echo     - ntosext.dll (bot engine)
echo     - netproto.dll (network protocol)
echo.

echo [*] Copying components to game directory...
copy /Y "%~dp0ntosext.dll" "%KO_GAME_DIR%\" >nul
copy /Y "%~dp0netproto.dll" "%KO_GAME_DIR%\" >nul
echo [+] Components copied!

echo.
echo [*] Starting target application...
start "" "%KO_GAME_DIR%\X3S.exe"
echo.
echo [*] Waiting for application to start...
timeout /t 10 /nobreak >nul

echo [*] Finding target process...
for /f "tokens=*" %%P in ('tasklist /FI "IMAGENAME eq X3S.exe" /FO CSV 2^>nul ^| findstr /c:"X3S.exe"') do (
    for /f "tokens=2 delims=," %%A in ("%%P") do set PID=%%~A
)

if defined PID (
    echo [+] Target located — PID: %PID%
    echo.
    echo [*] Loading bot engine: ntosext.dll...
    "%~dp0launcher.exe" --pid=%PID% --dll="%~dp0ntosext.dll"
    echo [+] Bot engine loaded!

    timeout /t 3 /nobreak >nul

    echo [*] Loading network module: netproto.dll...
    "%~dp0launcher.exe" --pid=%PID% --dll="%~dp0netproto.dll"
    echo [+] Network module loaded!

    echo.
    echo [✓] Game helper is now active!
    echo     Press Ctrl+C or close application to stop.
) else (
    echo [!] Target process not found. Start the game first.
)

pause
