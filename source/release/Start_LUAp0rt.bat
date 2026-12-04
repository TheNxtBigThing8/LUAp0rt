@echo off
rem ==========================================================================
rem  Start LUAp0rt 1.0 -- double-click to start.
rem  Sends LUAp0rt to a PS5 that is already running the Lua loader inside the
rem  host application (see README.md). It first checks that the files in
rem  the payload folder are the LUAp0rt 1.0 files, then asks you to type SEND.
rem  It sends once and never retries by itself.
rem  Needs Python 3.8 or newer. Nothing is installed.
rem ==========================================================================
setlocal EnableExtensions
title Start LUAp0rt 1.0
cd /d "%~dp0"
set "TOOL=%~dp0payload\start_luaport.py"
if not exist "%TOOL%" (
    echo.
    echo  The payload folder was not found next to this launcher:
    echo    %TOOL%
    echo  Keep Start_LUAp0rt.bat in the LUAp0rt folder it came with.
    goto :fail
)

rem ---- find a working Python 3 (the "py" launcher first, then "python") ----
set "PY="
py -3 -c "import sys" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys" >nul 2>nul && set "PY=python"
if not defined PY goto :nopython
%PY% -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul || goto :oldpython

set "IP=%~1"
if not defined IP (
    echo.
    echo  Your PS5 must show the host application with the Lua loader waiting.
    echo  Its IP address is in the PS5's Settings ^> Network ^> View Connection Status.
    echo.
    set /p "IP= PS5 IP address: "
)
if not defined IP (
    echo  No address entered. Nothing was sent.
    goto :fail
)
%PY% "%TOOL%" "%IP%"
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (
    echo  Press any key to close this window.
    pause >nul
    exit /b 0
)
goto :fail

:nopython
echo.
echo  Python 3 was not found on this computer.
echo.
echo  1. Download Python 3 from  https://www.python.org/downloads/
echo  2. Run the installer and tick  "Add python.exe to PATH".
echo  3. Double-click Start_LUAp0rt.bat again.
goto :fail

:oldpython
echo.
echo  Your Python is older than 3.8. Please install a current Python 3 from
echo  https://www.python.org/downloads/  and run this launcher again.
goto :fail

:fail
echo.
echo  Press any key to close this window.
pause >nul
exit /b 1
