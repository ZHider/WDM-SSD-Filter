@echo off
cd /d %~dp0
echo ============================================
echo   SsdFilter UNINSTALL
echo ============================================
echo.

set CLASS_KEY=HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}

echo [1/3] Remove SsdFilter from UpperFilters (keeps partmgr)...
powershell -NoProfile -Command ^"$k='%CLASS_KEY%'; $v=(Get-ItemProperty -Path $k -Name UpperFilters -ErrorAction SilentlyContinue).UpperFilters; if ($v) { $new = @($v ^| Where-Object { $_ -ne 'SsdFilter' }); if ($new.Count -eq 0) { Remove-ItemProperty -Path $k -Name UpperFilters -Force } else { Set-ItemProperty -Path $k -Name UpperFilters -Value $new -Type MultiString } }; Write-Host 'UpperFilters after:' $new"

echo [2/3] Delete service + driver files...
sc delete SsdFilter
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter" /f
del C:\Windows\System32\drivers\KMDFSSDFilter.sys

echo [3/3] Verify...
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters
sc query SsdFilter

echo.
echo ============================================
echo   Uninstall complete. REBOOT NOW.
echo ============================================
pause
