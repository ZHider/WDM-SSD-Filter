@echo off
echo Compiling readlog.exe...
cl /nologo /O2 /W3 readlog.c /link kernel32.lib
if errorlevel 1 (echo FAILED & pause) else echo OK — readlog.exe
