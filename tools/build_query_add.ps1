# Builds proxy\query_add_cs.h from proxy\query_add.hlsl (0.103.0). Run after
# editing the HLSL; the header is checked in.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
& 'C:\DW\DXC\bin\x64\dxc.exe' -nologo -T cs_6_0 -E main -Vn g_queryAddCS -Fh (Join-Path $root 'proxy\query_add_cs.h') (Join-Path $root 'proxy\query_add.hlsl')
if ($LASTEXITCODE -ne 0) { throw 'dxc failed' }
Write-Host 'wrote proxy\query_add_cs.h'
