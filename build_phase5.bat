@echo off
rem ---------------------------------------------------------------------------
rem Phase 5 recon material.
rem
rem Extracts the four Phase 2 shaders from phase2\raytest.cpp, then compiles and
rem disassembles each one with the SAME profiles raytest.cpp uses, cs_6_5 for
rem the RayQuery side and lib_6_3 for the TraceRay side. Phase 2 proved these
rem four equivalent in pairs on real hardware, so they are the specification for
rem what the rewriter has to consume and produce.
rem
rem Everything under phase5\shaders and phase5\dxil is generated and gitignored.
rem Findings live in docs\phase5-dxil-recon.md.
rem ---------------------------------------------------------------------------
setlocal

set DXC=C:\DW\DXC\bin\x64\dxc.exe
if not exist "%DXC%" (
    echo ERROR: dxc.exe not found at %DXC%
    exit /b 1
)

python "%~dp0tools\extract_shaders.py"
if errorlevel 1 exit /b 1

if not exist "%~dp0phase5\dxil" mkdir "%~dp0phase5\dxil"

echo.
call :build rayquery_opaque cs_6_5  -E main
if errorlevel 1 exit /b 1
call :build rayquery_alpha  cs_6_5  -E main
if errorlevel 1 exit /b 1
call :build traceray_opaque lib_6_3
if errorlevel 1 exit /b 1
call :build traceray_alpha  lib_6_3
if errorlevel 1 exit /b 1

rem Hand-written cases that are not derived from the Phase 2 pair. These exist
rem to find what the rewriter has accidentally assumed.
for %%f in ("%~dp0phase5\cases\*.hlsl") do (
    "%DXC%" -T cs_6_5 -E main -Fc "%~dp0phase5\cases\%%~nf.ll" ^
            -Fo "%~dp0phase5\cases\%%~nf.dxil" "%%f" >nul 2>&1
    if exist "%~dp0phase5\cases\%%~nf.ll" (echo   ok  case %%~nf) else (echo   -   case %%~nf is not a cs_6_5 shader, skipped)
)

rem Shader Model 6.6 cases, compiled AFTER the 6.5 pass so they overwrite what
rem it produced. 6.6 reaches a resource through createHandleFromBinding rather
rem than createHandle, which is the whole point of these: the shader model is
rem the test, not anything in the HLSL.
for %%f in ("%~dp0phase5\cases\*sm66.hlsl") do (
    "%DXC%" -T cs_6_6 -E main -Fc "%~dp0phase5\cases\%%~nf.ll" ^
            -Fo "%~dp0phase5\cases\%%~nf.dxil" "%%f" >nul 2>&1
    if exist "%~dp0phase5\cases\%%~nf.ll" (echo   ok  case %%~nf ^(cs_6_6^)) else (echo   -   case %%~nf is not a cs_6_6 shader, skipped)
)

rem DXR libraries with RayQuery in their raygen (0.80.0, 0.81.0): lib_6_5, and
rem lib_6_6 for the *sm66 ones, after the passes above.
for %%f in ("%~dp0phase5\cases\lib_*.hlsl") do (
    "%DXC%" -T lib_6_5 -Fc "%~dp0phase5\cases\%%~nf.ll" -Fo "%~dp0phase5\cases\%%~nf.dxil" "%%f" >nul 2>&1
)
for %%f in ("%~dp0phase5\cases\lib_*sm66.hlsl") do (
    "%DXC%" -T lib_6_6 -Fc "%~dp0phase5\cases\%%~nf.ll" -Fo "%~dp0phase5\cases\%%~nf.dxil" "%%f" >nul 2>&1
    if exist "%~dp0phase5\cases\%%~nf.ll" (echo   ok  case %%~nf ^(lib_6_6^))
)

rem The split at a query (0.84.0): compute shaders beside groupshared memory,
rem barriers or wave ops. cs_6_5, then cs_6_6 for the *sm66 ones.
for %%f in ("%~dp0phase5\cases\split\*.hlsl") do (
    "%DXC%" -T cs_6_5 -E main -Fc "%~dp0phase5\cases\split\%%~nf.ll" -Fo "%~dp0phase5\cases\split\%%~nf.dxil" "%%f" >nul 2>&1
)
for %%f in ("%~dp0phase5\cases\split\*sm66.hlsl") do (
    "%DXC%" -T cs_6_6 -E main -Fc "%~dp0phase5\cases\split\%%~nf.ll" -Fo "%~dp0phase5\cases\split\%%~nf.dxil" "%%f" >nul 2>&1
    if exist "%~dp0phase5\cases\split\%%~nf.ll" (echo   ok  case split\%%~nf ^(cs_6_6^))
)

rem A RayQuery pixel shader, split across its draw (0.91.0, plan step 6):
rem ps_6_5, then ps_6_6 for the *sm66 ones.
for %%f in ("%~dp0phase6\cases\*.hlsl") do (
    "%DXC%" -T ps_6_5 -E main -Fc "%~dp0phase6\cases\%%~nf.ll" -Fo "%~dp0phase6\cases\%%~nf.dxil" "%%f" >nul 2>&1
)
for %%f in ("%~dp0phase6\cases\*sm66.hlsl") do (
    "%DXC%" -T ps_6_6 -E main -Fc "%~dp0phase6\cases\%%~nf.ll" -Fo "%~dp0phase6\cases\%%~nf.dxil" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\%%~nf.ll" (echo   ok  case phase6\%%~nf ^(ps_6_6^))
)
rem The geometry shaders the split rewrites to write its key (0.98.0).
for %%f in ("%~dp0phase6\cases\gs\*.hlsl") do (
    "%DXC%" -T gs_6_5 -E main -Fc "%~dp0phase6\cases\gs\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\gs\%%~nf.ll" (echo   ok  case phase6\gs\%%~nf ^(gs_6_5^))
)
rem The hull and domain shaders the split rewrites behind tessellation
rem (0.99.0), told apart by their names.
for %%f in ("%~dp0phase6\cases\tess\hs_*.hlsl") do (
    "%DXC%" -T hs_6_5 -E main -Fc "%~dp0phase6\cases\tess\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\tess\%%~nf.ll" (echo   ok  case phase6\tess\%%~nf ^(hs_6_5^))
)
for %%f in ("%~dp0phase6\cases\tess\ds_*.hlsl") do (
    "%DXC%" -T ds_6_5 -E main -Fc "%~dp0phase6\cases\tess\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\tess\%%~nf.ll" (echo   ok  case phase6\tess\%%~nf ^(ds_6_5^))
)
rem RayQuery vertex shaders, split across their draw (plan step 6 c).
for %%f in ("%~dp0phase6\cases\vsq\*.hlsl") do (
    "%DXC%" -T vs_6_5 -E main -Fc "%~dp0phase6\cases\vsq\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\vsq\%%~nf.ll" (echo   ok  case phase6\vsq\%%~nf ^(vs_6_5^))
)
for %%f in ("%~dp0phase6\cases\vsq\*sm66.hlsl") do (
    "%DXC%" -T vs_6_6 -E main -Fc "%~dp0phase6\cases\vsq\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\vsq\%%~nf.ll" (echo   ok  case phase6\vsq\%%~nf ^(vs_6_6^))
)
rem RayQuery mesh shaders (0.104.0), and amplification shaders before them.
for %%f in ("%~dp0phase6\cases\ms\ms_*.hlsl") do (
    "%DXC%" -T ms_6_5 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(ms_6_5^))
)
for %%f in ("%~dp0phase6\cases\ms\ms_*sm66.hlsl") do (
    "%DXC%" -T ms_6_6 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(ms_6_6^))
)
rem RayQuery pixel shaders behind a mesh shader (0.108.0).
for %%f in ("%~dp0phase6\cases\ms\ps_*.hlsl") do (
    "%DXC%" -T ps_6_5 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(ps_6_5^))
)
for %%f in ("%~dp0phase6\cases\ms\ps_*sm66.hlsl") do (
    "%DXC%" -T ps_6_6 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(ps_6_6^))
)
for %%f in ("%~dp0phase6\cases\ms\as_*.hlsl") do (
    "%DXC%" -T as_6_5 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(as_6_5^))
)
for %%f in ("%~dp0phase6\cases\ms\as_*sm66.hlsl") do (
    "%DXC%" -T as_6_6 -E main -Fc "%~dp0phase6\cases\ms\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\ms\%%~nf.ll" (echo   ok  case phase6\ms\%%~nf ^(as_6_6^))
)
rem The vertex shaders the split rewrites to pass the instance on (0.92.0).
for %%f in ("%~dp0phase6\cases\vs\*.hlsl") do (
    "%DXC%" -T vs_6_5 -E main -Fc "%~dp0phase6\cases\vs\%%~nf.ll" "%%f" >nul 2>&1
    if exist "%~dp0phase6\cases\vs\%%~nf.ll" (echo   ok  case phase6\vs\%%~nf ^(vs_6_5^))
)

echo.
echo Disassembly in phase5\dxil\*.ll, containers in phase5\dxil\*.dxil
echo Findings in docs\phase5-dxil-recon.md
echo.
echo   grep rayQuery phase5\dxil\rayquery_alpha.ll     the opcodes we consume
echo   grep AnyHit   phase5\dxil\traceray_alpha.ll     the shape we must emit
exit /b 0

:build
rem %1 basename, %2 target profile, %3.. extra args (entry point)
"%DXC%" -T %2 %3 %4 -Fc "%~dp0phase5\dxil\%1.ll" -Fo "%~dp0phase5\dxil\%1.dxil" ^
        "%~dp0phase5\shaders\%1.hlsl"
if errorlevel 1 (
    echo FAILED: %1 ^(%2^)
    exit /b 1
)
echo   ok  %1 ^(%2^)
exit /b 0
