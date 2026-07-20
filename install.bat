@echo off
echo ============================================
echo   SsdFilter INSTALL
echo ============================================
echo.

set TARGET_DISKS=VMware, VMware Virtual S

echo [1/4] Clean old...
sc delete SsdFilter 2>nul
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter" /f 2>nul
pnputil /delete-driver KMDFSSDFilter.inf 2>nul

echo [2/4] Install...
copy /Y KMDFSSDFilter.sys C:\Windows\System32\drivers\ >nul
sc create SsdFilter type= kernel start= boot binPath= \SystemRoot\System32\drivers\KMDFSSDFilter.sys group= "SCSI Class"
pnputil /add-driver KMDFSSDFilter.inf

echo [3/4] Configure...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters" /v TargetDisks /t REG_MULTI_SZ /d "%TARGET_DISKS%" /f >nul
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters /t REG_MULTI_SZ /d "partmgr\0SsdFilter" /f >nul

echo [4/4] Verify...
sc qc SsdFilter
echo.
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters
echo.
echo ============================================
echo   Install complete. REBOOT NOW.
echo ============================================
pause
