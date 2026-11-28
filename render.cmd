@echo off
setlocal
set "ROOT=%~dp0"
set "DOT_EXE=%ROOT%tools\graphviz\Graphviz-16.1.1-win64\bin\dot.exe"

if not exist "%DOT_EXE%" (
    echo [RENDER001] Local Graphviz was not found: "%DOT_EXE%"
    exit /b 1
)

if "%~1"=="" (
    echo Usage: render.cmd ^<input.dot^> [output.png]
    exit /b 2
)

if not exist "%~1" (
    echo [RENDER002] DOT file was not found: "%~1"
    exit /b 1
)

if "%~2"=="" (
    set "OUTPUT=%~dpn1.png"
) else (
    set "OUTPUT=%~2"
)

"%DOT_EXE%" -Tpng "%~f1" -o "%OUTPUT%"
if errorlevel 1 (
    echo [RENDER003] Graphviz failed; the DOT file is unchanged.
    exit /b 1
)

echo Generated: "%OUTPUT%"
exit /b 0
