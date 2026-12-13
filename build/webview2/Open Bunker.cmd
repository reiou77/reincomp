@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not exist "WebView2\msedgewebview2.exe" (
    echo Extract the complete WebView2 folder beside this file.
    pause
    exit /b 1
)
set "WEBVIEW2_BROWSER_EXECUTABLE_FOLDER=%~dp0WebView2"
rem Fixed Version 120+ needs app container read and execute access on Windows 10.
for /f "tokens=4-6 delims=.[] " %%A in ('ver') do if "%%A"=="10" if %%C LSS 22000 (
    "%SystemRoot%\System32\icacls.exe" "WebView2" /grant "*S-1-15-2-1:(OI)(CI)(RX)" "*S-1-15-2-2:(OI)(CI)(RX)" >nul
)
for %%G in ("Nier Reincarnation.exe" "NierReincarnation.exe" "reincomp.exe" "launcher.exe") do (
    if exist "%%~G" (
        start "" "%~dp0%%~G" -launcher
        exit /b 0
    )
)
echo Extract this ZIP beside the game EXE. See WebView2.txt for other filenames.
pause
exit /b 1
