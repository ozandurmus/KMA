@echo off
echo ========================================
echo   System Component Build Script v3.0
echo ========================================
echo.

set KO_ROOT=%~dp0

echo [1/6] Setting up Visual Studio environment...
set VS_2022="C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\Tools\VsDevCmd.bat"
set VS_2019="C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\Common7\Tools\VsDevCmd.bat"

call "%VS_2022%" -arch=x86 2>nul || call "%VS_2019%" -arch=x86 2>nul || echo [!] Using default MSBuild

echo [2/6] Building launcher.exe...
msbuild "%KO_ROOT%ko_injector\ko_injector.vcxproj" /p:Configuration=Release /p:Platform=Win32 /t:Build /m /v:minimal
if errorlevel 1 echo [!] launcher build failed & goto :error
echo [+] launcher.exe OK!

echo [3/6] Building ntoskrnl-ext.dll...
msbuild "%KO_ROOT%ntos_bypass\ntos_bypass.vcxproj" /p:Configuration=Release /p:Platform=Win32 /t:Build /m /v:minimal
if errorlevel 1 echo [!] bypass build failed & goto :error
echo [+] ntoskrnl-ext.dll OK!

echo [4/6] Building netproto.dll...
msbuild "%KO_ROOT%ntos_engine\ntos_engine.vcxproj" /p:Configuration=Release /p:Platform=Win32 /t:Build /m /v:minimal
if errorlevel 1 echo [!] engine build failed & goto :error
echo [+] netproto.dll OK!

echo [5/6] Building ntosext.dll...
msbuild "%KO_ROOT%ntos_bot\ntos_bot.vcxproj" /p:Configuration=Release /p:Platform=Win32 /t:Build /m /v:minimal
if errorlevel 1 echo [!] bot build failed & goto :error
echo [+] ntosext.dll OK!

echo [6/6] Building auto_launcher.exe...
msbuild "%KO_ROOT%ntos_auto_launcher\ntos_auto_launcher.vcxproj" /p:Configuration=Release /p:Platform=Win32 /t:Build /m /v:minimal
if errorlevel 1 echo [!] auto_launcher build failed & goto :error
echo [+] auto_launcher.exe OK!

echo.
echo ========================================
echo   Build Complete! (5 modules)
echo ========================================
echo.
echo Output:
echo   ko_injector\Release\launcher.exe
echo   ntos_bypass\Release\ntoskrnl-ext.dll
echo   ntos_engine\Release\netproto.dll
echo   ntos_bot\Release\ntosext.dll
echo   ntos_auto_launcher\Release\auto_launcher.exe
echo.
echo Copy all DLLs + EXEs to:
echo   C:\NTTGame\KnightOnlineEn\
echo.
pause
exit /b 0

:error
echo.
echo Build FAILED!
pause
exit /b 1
