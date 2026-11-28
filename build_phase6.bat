@echo off
setlocal
rem Build the plan step 6 probe (phase6\pstest.cpp): RayQuery in a pixel
rem shader, split across the draw. Built into the repository root so the
rem proxy d3d12.dll there is the one it loads.
set "DXC=%DXC_SDK_DIR%"
if "%DXC%"=="" set "DXC=C:\DW\DXC"
set "AGILITY=%AGILITY_SDK_DIR%"
if "%AGILITY%"=="" set "AGILITY=C:\DW\microsoft.direct3d.d3d12.1.619.5"
call "%~dp0setup_msvc.bat" || exit /b 1
cl /nologo /EHsc /std:c++17 /I "%AGILITY%\build\native\include" /I "%DXC%\inc" ^
   phase6\pstest.cpp /Fe:pstest.exe /link d3d12.lib dxgi.lib /INCREMENTAL:NO
if errorlevel 1 exit /b 1
echo Built pstest.exe.
