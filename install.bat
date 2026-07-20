@echo off
echo ============================================
echo   SsdFilter INSTALL
echo ============================================
echo.

set TARGET_DISKS=VMware, VMware Virtual S

echo [1/4] Clean old...
sc delete SsdFilter
reg delete "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter" /f

echo [2/4] Install...
copy /Y KMDFSSDFilter.sys C:\Windows\System32\drivers\
sc create SsdFilter type= kernel start= boot binPath= \SystemRoot\System32\drivers\KMDFSSDFilter.sys group= "SCSI Class"

echo [3/4] Configure...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters" /v TargetDisks /t REG_MULTI_SZ /d "%TARGET_DISKS%" /f
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SsdFilter\Parameters" /v LogEnabled /t REG_DWORD /d 1 /f
powershell -NoProfile -Command ^"$k='HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}'; $v=(Get-ItemProperty -Path $k -Name UpperFilters -ErrorAction SilentlyContinue).UpperFilters; if ($v -notcontains 'SsdFilter') { $v = @($v) + 'SsdFilter' -ne ''; Set-ItemProperty -Path $k -Name UpperFilters -Value $v -Type MultiString }"

echo [4/4] Verify...
sc qc SsdFilter
echo.
reg query "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e967-e325-11ce-bfc1-08002be10318}" /v UpperFilters
echo.
echo ============================================
echo   Install complete. REBOOT NOW.
echo ============================================
pause
