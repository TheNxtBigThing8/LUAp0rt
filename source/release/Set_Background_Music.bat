@echo off
rem ==========================================================================
rem  LUAp0rt Background Music -- double-click to start.
rem  Sets the music LUAp0rt plays in its menus: a track of your own (a WAV
rem  file), LUAp0rt's original music, or none. The music is part of the
rem  interface pack  assets\luaport_assets.pak  on the USB drive; this makes
rem  that pack on THIS computer. It never contacts a PS5. The pack is put on
rem  the USB drive only if you answer yes (or you copy it yourself).
rem  Use only music you have the right to use.
rem  Needs Python 3.8+ and the Pillow package (it tells you how if missing;
rem  nothing is installed without asking you).
rem ==========================================================================
setlocal EnableExtensions
title LUAp0rt Background Music
cd /d "%~dp0"
set "TOOL=%~dp0native\apps\guirev2\tools\music\music_menu.py"
if not exist "%TOOL%" (
    echo.
    echo  The music tool's files were not found next to this launcher:
    echo    %TOOL%
    echo  Keep Set_Background_Music.bat in the LUAp0rt folder it came with.
    goto :fail
)

rem ---- find a working Python 3 (the "py" launcher first, then "python") ----
set "PY="
py -3 -c "import sys" >nul 2>nul && set "PY=py -3"
if not defined PY python -c "import sys" >nul 2>nul && set "PY=python"
if not defined PY goto :nopython
%PY% -c "import sys; sys.exit(0 if sys.version_info >= (3, 8) else 1)" >nul 2>nul || goto :oldpython

rem ---- Pillow (used here for the sound conversion arithmetic) ----
%PY% -c "import PIL" >nul 2>nul || goto :nopillow

:run
%PY% "%TOOL%" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" (
    echo  Nothing more was changed ^(code %RC%^). Please read the messages above.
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
echo  3. Double-click Set_Background_Music.bat again.
goto :fail

:oldpython
echo.
echo  Your Python is older than 3.8. Please install a current Python 3 from
echo  https://www.python.org/downloads/  and run this launcher again.
goto :fail

:nopillow
echo.
echo  This tool needs the Python library "Pillow", which is not installed.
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
