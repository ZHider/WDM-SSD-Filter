@echo off
echo ============================================
echo   SsdFilter UNINSTALL
echo ============================================
echo.

echo [1/3] Remove UpperFilters...
reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters /f

echo [2/3] Delete service + driver...
sc delete SsdFilter 2>nul
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter" /f 2>nul
del C:\Windows\System32\drivers\KMDFSSDFilter.sys 2>nul
pnputil /delete-driver KMDFSSDFilter.inf 2>nul

echo [3/3] Verify...
sc query SsdFilter 2>nul && echo WARNING: Service still exists

echo.
echo ============================================
echo   Uninstall complete. REBOOT NOW.
echo ============================================
pause
