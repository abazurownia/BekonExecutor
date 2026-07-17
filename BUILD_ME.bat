@echo off
cd /d "%~dp0"

echo.
echo  ================================================
echo    Bekon Executor  -  C++ Builder  (heart.dll)
echo  ================================================
echo.

:: Create output folder
if not exist "dist" md "dist"

set "EXE_SRC=executor\src\main.cpp"
set "EXE_OUT=dist\BekonExecutor.exe"
set "DLL_SRC=payload\src\dllmain.cpp"
set "DLL_OUT=dist\heart.dll"

:: ── Step 1: Set up compiler ──────────────────────────────────────────────────
echo  [1/4] Setting up VS compiler environment...
call "C:\Program Files\Microsoft Visual Studio\18\Professional\VC\Auxiliary\Build\vcvarsall.bat" x64 > nul 2>&1
if %errorlevel% neq 0 (
    :: Try VS 2022 path as fallback
    call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvarsall.bat" x64 > nul 2>&1
)
if %errorlevel% neq 0 (
    call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64 > nul 2>&1
)
if %errorlevel% neq 0 (
    echo  FAILED: Could not locate vcvarsall.bat
    echo  Make sure C++ Desktop workload is installed in Visual Studio.
    pause
    exit /b 1
)
echo  OK

:: ── Step 2: Download ImGui ───────────────────────────────────────────────────
echo  [2/4] Checking ImGui...
if exist "executor\src\imgui\imstb_rectpack.h" (
    echo  OK
) else (
    echo  Downloading ImGui from GitHub...
    if not exist "executor\src\imgui" md "executor\src\imgui"
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0download_imgui.ps1"
    if %errorlevel% neq 0 (
        echo  FAILED: ImGui download failed. Check internet.
        pause
        exit /b 1
    )
)

:: ── Step 3: Compile BekonExecutor.exe ───────────────────────────────────────
echo  [3/4] Compiling %EXE_OUT% from %EXE_SRC% (takes ~30s)...
echo.

cl /nologo /O2 /EHsc /std:c++20 /MT /GS- /W3 ^
   /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /DNDEBUG ^
   /I"executor\src" /I"executor\src\imgui" ^
   "%EXE_SRC%" ^
   "executor\src\imgui\imgui.cpp" ^
   "executor\src\imgui\imgui_draw.cpp" ^
   "executor\src\imgui\imgui_tables.cpp" ^
   "executor\src\imgui\imgui_widgets.cpp" ^
   "executor\src\imgui\imgui_impl_win32.cpp" ^
   "executor\src\imgui\imgui_impl_dx11.cpp" ^
   /Fe:"%EXE_OUT%" ^
   /link /SUBSYSTEM:WINDOWS /NXCOMPAT /DYNAMICBASE ^
   d3d11.lib dxgi.lib dwmapi.lib comdlg32.lib ^
   user32.lib kernel32.lib gdi32.lib shell32.lib ^
   winhttp.lib version.lib

if %errorlevel% neq 0 (
    echo.
    echo  FAILED: %EXE_OUT% did not compile.
    echo  Screenshot the red errors above.
    pause
    exit /b 1
)
echo  OK

:: ── Step 4: Compile heart.dll ────────────────────────────────────────────────
echo  [4/4] Compiling %DLL_OUT% from %DLL_SRC%...
echo.

cl /nologo /O2 /EHsc /std:c++20 /MT /GS- /W3 ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /DNDEBUG ^
   /I"payload\src" ^
   /LD ^
   "%DLL_SRC%" ^
   /Fe:"%DLL_OUT%" ^
   /link /DLL ^
   /EXPORT:DllMain ^
   kernel32.lib winhttp.lib wininet.lib shlwapi.lib shell32.lib gdiplus.lib user32.lib gdi32.lib

if %errorlevel% neq 0 (
    echo.
    echo  FAILED: %DLL_OUT% did not compile.
    echo  Screenshot the red errors above.
    pause
    exit /b 1
)
echo  OK

:: ── Done ─────────────────────────────────────────────────────────────────────
echo.
echo  ================================================
echo    BUILD SUCCESS
echo    %EXE_OUT%
echo    %DLL_OUT%
echo  ================================================
echo.
echo  Place heart.dll and BekonExecutor.exe in the same folder.
echo  Run BekonExecutor.exe, login, then inject into RobloxPlayerBeta.exe.
echo.
pause
