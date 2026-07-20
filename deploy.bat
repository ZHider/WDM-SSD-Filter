@echo off
echo ============================================
echo   SsdFilter Deploy Script (WDM)
echo ============================================
echo.

set CERT_NAME=SsdFilterTest
set TARGET_DISKS=VMware, VMware Virtual S
set TIMESTAMP_URL=http://timestamp.digicert.com

echo [1/5] Signing driver...
signtool sign /v /s PrivateCertStore /n "%CERT_NAME%" /fd SHA256 /tr "%TIMESTAMP_URL%" /td SHA256 KMDFSSDFilter.sys
if errorlevel 1 (
    echo ERROR: Signing failed
    pause & exit /b 1
)
echo OK

echo [2/5] Clean + deploy...
sc delete SsdFilter 2>nul
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter" /f 2>nul
pnputil /delete-driver KMDFSSDFilter.inf 2>nul

copy /Y KMDFSSDFilter.sys C:\Windows\System32\drivers\
if errorlevel 1 (
    echo ERROR: Copy failed
    pause & exit /b 1
)

sc create SsdFilter type= kernel start= boot binPath= \SystemRoot\System32\drivers\KMDFSSDFilter.sys group= "SCSI Class"
if errorlevel 1 (
    echo ERROR: sc create failed
    pause & exit /b 1
)
echo OK

echo [3/5] Configure target + class filter...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters" /v TargetDisks /t REG_MULTI_SZ /d "%TARGET_DISKS%" /f
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters /t REG_MULTI_SZ /d "partmgr\0SsdFilter" /f
echo OK

echo [4/5] Verify...
echo.
sc qc SsdFilter
echo.
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters

echo [5/5] Done. Reboot now.
pause
