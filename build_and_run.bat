@echo off
setlocal
cd /d "%~dp0"

if not exist "build\release\CMakeCache.txt" (
    echo [1/3] Configuring CMake preset clang-release...
    cmake --preset clang-release
    if errorlevel 1 (
        echo.
        echo CMake configure failed!
        pause
        exit /b 1
    )
)

echo [2/3] Building voxel (clang-release)...
cmake --build --preset clang-release
if errorlevel 1 (
    echo.
    echo Build failed!
    pause
    exit /b 1
)

rem Ensure shader/texture edits are always synced even when no C++ file changed
xcopy /E /I /Y /Q "assets" "build\release\assets" >nul

echo [3/3] Launching voxel.exe...
start "" /D "%~dp0build\release" "%~dp0build\release\voxel.exe"
endlocal
