@echo off
rem ---------------------------------------------------------------------------
rem  Wii Visualizer - Windows builder
rem
rem  Double-click it. It gets the latest version from GitHub, builds the app and
rem  puts the SD card files in dist\apps\wiivisualizer.
rem
rem    build.bat            update, build and package
rem    build.bat noupdate   build without updating
rem    build.bat clean      delete build output
rem
rem  You can also download just this file into an empty folder and run it: it
rem  clones the project next to itself.
rem
rem  Needs devkitPro with "Wii Development", and Git for Windows to update.
rem ---------------------------------------------------------------------------
setlocal
cd /d "%~dp0"
set "REPO=https://github.com/slanginbeans/wii-btspeaker.git"

set "GIT=git"
if exist "%ProgramFiles%\Git\cmd\git.exe" set "GIT=%ProgramFiles%\Git\cmd\git.exe"
set "GIT_TERMINAL_PROMPT=0"

if /i "%~1"=="clean" goto build
if /i "%~1"=="noupdate" goto build
if /i "%~1"=="--updated" goto build
if /i "%~1"=="--update-failed" goto build

"%GIT%" --version >nul 2>nul
if errorlevel 1 (
    echo [update] Git isn't installed, so not updating. Get it from git-scm.com.
    if not exist "source\main.c" goto failed
    goto build
)

if exist ".git" goto pull
if exist "source\main.c" (
    echo [update] This folder isn't a git clone ^(downloaded as a ZIP?^), so not updating.
    goto build
)
rem only this .bat was downloaded: get the project and build that copy
if not exist "wii-btspeaker\build.bat" (
    echo [update] Downloading the project...
    "%GIT%" clone "%REPO%" wii-btspeaker
    if errorlevel 1 goto failed
)
call "wii-btspeaker\build.bat" %*
exit /b %errorlevel%

:pull
echo [update] Getting the latest version...
rem The pull may replace this file while it runs, and cmd reads batch files as
rem it goes. So the pull and the restart sit on one line, read before it starts.
("%GIT%" pull --ff-only && set "NEXT=--updated" || set "NEXT=--update-failed") & call "%~f0" %%NEXT%% %%~1 & call exit /b %%errorlevel%%

:build
if /i "%~1"=="--update-failed" (
    echo.
    echo [update] Couldn't update, so building what is here. Check your internet
    echo          connection, GitHub sign-in, or local changes to these files.
    echo.
)

rem devkitPro installs to X:\devkitPro on any drive; WIIVIS_DEVKITPRO overrides.
set "DKP="
if defined WIIVIS_DEVKITPRO if exist "%WIIVIS_DEVKITPRO%\msys2\usr\bin\bash.exe" set "DKP=%WIIVIS_DEVKITPRO%"
if not defined DKP for %%D in (C D E F G H I J K L M N O P Q R S T U V W X Y Z) do (
    if not defined DKP if exist "%%D:\devkitPro\msys2\usr\bin\bash.exe" set "DKP=%%D:\devkitPro"
)
if not defined DKP (
    echo [build] devkitPro was not found. Get the installer from
    echo         https://github.com/devkitPro/installer/releases/latest
    echo         and tick "Wii Development".
    goto failed
)

rem make cannot handle spaces in the project's path
set "HERE=%~dp0"
if not "%HERE%"=="%HERE: =%" (
    echo [build] This folder's path has a space in it, which the build tools can't
    echo         handle. Move the folder somewhere like C:\dev\wii-btspeaker.
    goto failed
)

set "SCRIPT=%~dp0scripts\build.sh"
set "SCRIPT=%SCRIPT:\=/%"
set "ARG="
if /i "%~1"=="clean" set "ARG=clean"
echo [build] Using devkitPro in %DKP%
"%DKP%\msys2\usr\bin\bash.exe" -l "%SCRIPT%" %ARG%
if errorlevel 1 goto failed

echo.
if defined ARG (
    echo Cleaned.
) else (
    echo Done. Copy the "apps" folder from
    echo   %~dp0dist
    echo to the root of the Wii's SD card, then start Wii Visualizer from the
    echo Homebrew Channel.
)
rem pause when double-clicked (no argument typed by the user)
if "%~1"=="" pause
if /i "%~1"=="--updated" if "%~2"=="" pause
if /i "%~1"=="--update-failed" if "%~2"=="" pause
exit /b 0

:failed
echo.
echo Build failed. See the messages above.
pause
exit /b 1
