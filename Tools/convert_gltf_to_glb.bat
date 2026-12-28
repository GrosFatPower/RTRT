@echo off
setlocal

set "BLENDER=C:\Program Files\Blender Foundation\Blender 5.3\blender.exe"
if not exist "%BLENDER%" (
    echo [ERROR] Blender not found at: "%BLENDER%"
    pause
    exit /b 1
)

set "SRC_ROOT=%~1"
if "%SRC_ROOT%"=="" set "SRC_ROOT=D:\Users\GRIFFON\Downloads\Weapons"
if "%SRC_ROOT:~-1%"=="\" set "SRC_ROOT=%SRC_ROOT:~0,-1%"

if not exist "%SRC_ROOT%" (
    echo [ERROR] Source directory not found: "%SRC_ROOT%"
    pause
    exit /b 1
)

set "OUT_ROOT=%~2"
if "%OUT_ROOT%"=="" set "OUT_ROOT=%SRC_ROOT%_GLB"

if not exist "%OUT_ROOT%" mkdir "%OUT_ROOT%"

echo Source : "%SRC_ROOT%"
echo Output : "%OUT_ROOT%"
echo.

set /a COUNT=0
for /r "%SRC_ROOT%" %%F in (*.gltf) do call :convert_one "%%~fF" "%%~dpF"

echo.
echo Done. Processed %COUNT% file(s).
pause
exit /b 0

:convert_one
set "IN_FILE=%~1"
set "IN_DIR=%~2"
if "%IN_DIR:~-1%"=="\" set "IN_DIR=%IN_DIR:~0,-1%"
for %%D in ("%IN_DIR%") do set "ASSET_NAME=%%~nxD"
set "OUT_FILE=%OUT_ROOT%\%ASSET_NAME%.glb"

echo [CONVERT] "%IN_FILE%" -^> "%OUT_FILE%"
"%BLENDER%" --background --python-expr "import bpy, sys; args = sys.argv[sys.argv.index('--') + 1:]; bpy.ops.wm.read_factory_settings(use_empty=True); bpy.ops.import_scene.gltf(filepath=args[0]); bpy.ops.export_scene.gltf(filepath=args[1], export_format='GLB')" -- "%IN_FILE%" "%OUT_FILE%"
if errorlevel 1 (
    echo [ERROR] Failed to convert "%IN_FILE%"
) else (
    set /a COUNT+=1
)
goto :eof
