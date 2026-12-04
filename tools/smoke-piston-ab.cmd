@echo off
rem Boot the piston-ab test server, run "/litab probe" from the console, then stop it.
rem ASCII only. Output goes to ..\piston-ab-out.txt (UTF-8 emitted by BDS).

cd /d "%~dp0..\..\LLBDS-26.60"
if errorlevel 1 exit /b 1

(
  echo litab diag
  ping -n 12 127.0.0.1 >nul
  echo stop
) | bedrock_server_mod.exe > "%~dp0..\piston-ab-out.txt" 2>&1

exit /b %ERRORLEVEL%

