@echo off
rem ==========================================================================
rem  LUAp0rt Setup -- double-click to start.
rem  Prepares a USB drive for LUAp0rt: folders, LUAp0rt's interface pack,
rem  games, your BIOS file, background music, cover artwork.
rem  USB and this computer only: nothing is sent to a console. Nothing on the
rem  drive is deleted; a file is replaced only if you say yes.
rem  Needs Python 3.8+ and the Pillow package (it tells you how if missing;
rem  nothing is installed without asking you). You can also set the drive up
rem  by hand: see LUAPORT_USB_SETUP_README.md.
rem ==========================================================================
setlocal EnableExtensions
title LUAp0rt Setup
cd /d "%~dp0"
set "TOOL=%~dp0native\apps\guirev2\tools\setup\luaport_setup.py"
if not exist "%TOOL%" (
    echo.
    echo  The setup files were not found next to this launcher:
    echo    %TOOL%
    echo  Keep LUAp0rt_Setup.bat in the LUAp0rt folder it came with.
    goto :fail
)

rem ---- find a working Python 3 (the "py" launcher first, then "python") ----
set "PY="
py -3 -c "import sys" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys" >nul 2>nul && set "PY=python"
if not defined PY goto :nopython
%PY% -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul || goto :oldpython
%PY% -c "import tkinter" >nul 2>nul || goto :notk

rem ---- Pillow (image library, used for the artwork packs) ----
%PY% -c "import PIL" >nul 2>nul || goto :nopillow

:run
%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
if "%RC%"=="0" exit /b 0
echo.
echo  LUAp0rt Setup closed with a problem ^(code %RC%^). Please read the messages above.
goto :fail

:nopython
echo.
echo  Python 3 was not found on this computer.
echo.
echo  1. Download Python 3 from  https://www.python.org/downloads/
echo  2. Run the installer and tick  "Add python.exe to PATH".
echo  3. Double-click LUAp0rt_Setup.bat again.
goto :fail

:oldpython
echo.
echo  Your Python is older than 3.8. Please install a current Python 3 from
echo  https://www.python.org/downloads/  and run this launcher again.
goto :fail

:notk
echo.
echo  Your Python has no "tkinter" (the standard window library). Install Python
echo  from  https://www.python.org/downloads/  with the default options, or set
echo  the drive up by hand: see LUAPORT_USB_SETUP_README.md.
goto :fail

:nopillow
echo.
echo  LUAp0rt Setup needs the Python image library "Pillow", which is not installed.
echo  It can be installed with this command (needs internet):
echo.
echo      %PY% -m pip install pillow
echo.
choice /C YN /N /M " Install Pillow now? [Y/N] "
if errorlevel 2 goto :fail
%PY% -m pip install pillow
if errorlevel 1 (
    echo.
    echo  Installing Pillow failed. Please run the command above yourself and try again.
    goto :fail
)
%PY% -c "import PIL" >nul 2>nul || goto :fail
goto :run

:fail
echo.
echo  Press any key to close this window.
pause >nul
exit /b 1
