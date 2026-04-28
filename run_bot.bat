echo off
setlocal

REM Always run relative to this .bat location.
cd /d "%~dp0"

REM Build and output settings.
set "SOLUTION=%cd%\code.sln"
set "CONFIG=Debug"
set "PLATFORM=x64"
set "EXE=%cd%\x64\Debug\code.exe"
set "MSBUILD="

REM Try common Visual Studio 2022 MSBuild locations first.
if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
if not defined MSBUILD if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe"
if not defined MSBUILD if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe"
if not defined MSBUILD if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" set "MSBUILD=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"

REM Fallback: search PATH for MSBuild.exe.
if not defined MSBUILD (
    for /f "delims=" %%I in ('where MSBuild.exe 2^>nul') do (
        set "MSBUILD=%%I"
        goto :msbuild_found
    )
)

:msbuild_found
if not defined MSBUILD (
    echo [ERROR] MSBuild.exe not found.
    echo Please install Visual Studio 2022 or Build Tools.
    pause
    exit /b 1
)

echo.
echo [1/2] Building %SOLUTION% ^(%CONFIG%^|%PLATFORM%^) ...
"%MSBUILD%" "%SOLUTION%" /t:Build /p:Configuration=%CONFIG% /p:Platform=%PLATFORM% /m
if errorlevel 1 (
    echo.
    echo [ERROR] Build failed.
    pause
    exit /b 1
)

REM Sanity check: exe should exist after successful build.
if not exist "%EXE%" (
    echo.
    echo [ERROR] Build succeeded but exe not found: %EXE%
    pause
    exit /b 1
)

echo.
echo [2/2] Running %EXE% ...
"%EXE%"
set "EXITCODE=%ERRORLEVEL%"

echo.
echo Process exited with code: %EXITCODE%
pause
exit /b %EXITCODE%