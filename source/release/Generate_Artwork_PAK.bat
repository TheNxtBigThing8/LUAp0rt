@echo off
rem ==========================================================================
rem  LUAp0rt Artwork Pack Generator -- double-click to start.
rem  Makes luaport_art_<system>.pak files for LUAp0rt on THIS computer:
rem  artwork for your games only, a complete collection, or your own images.
rem  It never contacts a PS5. Packs are copied to the USB drive's  artwork
rem  folder only if you answer yes at the end (or you copy them yourself).
rem  Needs Python 3.8+ and the Pillow package (it tells you how if missing;
rem  nothing is installed without asking you).
rem ==========================================================================
setlocal EnableExtensions
title LUAp0rt Artwork Pack Generator
cd /d "%~dp0"
set "TOOL=%~dp0native\apps\guirev2\tools\artpack\artpack_menu.py"
if not exist "%TOOL%" (
    echo.
    echo  The generator files were not found next to this launcher:
    echo    %TOOL%
    echo  Keep Generate_Artwork_PAK.bat in the LUAp0rt folder it came with.
    goto :fail
)

rem ---- find a working Python 3 (the "py" launcher first, then "python") ----
set "PY="
py -3 -c "import sys" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys" >nul 2>nul && set "PY=python"
if not defined PY goto :nopython
%PY% -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul || goto :oldpython

rem ---- Pillow (image library) ----
%PY% -c "import PIL" >nul 2>nul || goto :nopillow

:run
%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" (
    echo  The generator finished with problems ^(code %RC%^). Please read the messages above.
)
echo  Press any key to close this window.
pause >nul
exit /b %RC%

:nopython
echo.
echo  Python 3 was not found on this computer.
echo.
echo  1. Download Python 3 from  https://www.python.org/downloads/
echo  2. Run the installer and tick  "Add python.exe to PATH".
echo  3. Double-click Generate_Artwork_PAK.bat again.
goto :fail

:oldpython
echo.
echo  Your Python is older than 3.8. Please install a current Python 3 from
echo  https://www.python.org/downloads/  and run this launcher again.
goto :fail

:nopillow
echo.
echo  The generator needs the Python image library "Pillow", which is not installed.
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
