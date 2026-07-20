@echo off
cd /d %~dp0
echo ============================================
echo   SsdFilter UPDATE (in-place)
echo ============================================
echo.
echo WARNING: Replaces driver on live system.
echo REBOOT required for changes to take effect.
echo.
set /p OK="Continue? [y/N]: "
if /i not "%OK%"=="y" exit /b

echo [1/1] Replace driver...
copy /Y KMDFSSDFilter.sys C:\Windows\System32\drivers\

echo [2/2] Verify...
dir C:\Windows\System32\drivers\KMDFSSDFilter.sys
echo.
echo ============================================
echo   Update complete. REBOOT NOW.
echo ============================================
pause
