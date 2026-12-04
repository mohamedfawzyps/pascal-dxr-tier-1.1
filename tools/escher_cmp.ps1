# Every dumped Escher input through the rewriter, held against a REFERENCE:
# the outputs a previous rewriter gave, kept on disk, so a step runs only the
# new rewriter (no second build). The same outcome and, where it lowers, the
# same bytes; a refusal the same words.
#
#   .\tools\escher_cmp.ps1 -Seed               make the reference from the
#                                              committed rewriter's outputs
#   .\tools\escher_cmp.ps1                     compare phase5out\dxrw.exe
#   .\tools\escher_cmp.ps1 -New <dxrw.exe>     compare another build
#   .\tools\escher_cmp.ps1 -Accept             compare, then make the new
#                                              outputs the reference (for an
#                                              intended change, after reading
#                                              what differs)
#
# Seed only from a rewriter that was itself compared clean: the reference is
# what every later step is held to. phase5out\escher-ref\label.txt says which.
param(
    [string]$New = '',
    [string]$Ref = '',
    [switch]$Seed,
    [switch]$Accept,
    [int]$Jobs = 8
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $New) { $New = Join-Path $root 'phase5out\dxrw.exe' }
if (-not $Ref) { $Ref = Join-Path $root 'phase5out\escher-ref' }
$New = (Resolve-Path $New).Path
$dumps = 'C:\DW\Escher\Escher\Binaries\Win64'
if (-not $Seed -and -not (Test-Path (Join-Path $Ref 'label.txt'))) {
    Write-Host "no reference at $Ref; make one with -Seed from a rewriter compared clean."
    exit 1
}

# The inputs, each with a key naming its dump folder and file.
$inputs = @()
foreach ($d in Get-ChildItem $dumps -Directory | Where-Object Name -like 'dump*') {
    foreach ($f in Get-ChildItem $d.FullName -Filter *.in.dxil) {
        $inputs += [pscustomobject]@{ Path = $f.FullName; Key = "$($d.Name)__$($f.Name -replace '\.in\.dxil$', '')" }
    }
}

# Run the rewriter over them in $Jobs background jobs. Each output is the
# signed container (.dxil) or the refusal's words (.refused.txt), or what the
# rewriter said when it failed otherwise (.failed.txt).
$work = Join-Path ([IO.Path]::GetTempPath()) ("escher_cmp_" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force $work | Out-Null
$t0 = Get-Date
$chunks = @{}
for ($i = 0; $i -lt $inputs.Count; $i++) { $chunks[$i % $Jobs] += @($inputs[$i]) }
$js = foreach ($c in $chunks.Values) {
    Start-Job -ArgumentList $New, $work, $c -ScriptBlock {
        param($exe, $work, $items)
        foreach ($it in $items) {
            $out = Join-Path $work "$($it.Key).dxil"
            $said = (& $exe rewrite $it.Path $out 2>&1 | Out-String)
            if ($LASTEXITCODE -eq 0) { continue }
            Remove-Item $out -ErrorAction SilentlyContinue
            if ($said -match 'REFUSED') {
                [IO.File]::WriteAllText((Join-Path $work "$($it.Key).refused.txt"), ($said -split 'REFUSED')[-1].Trim())
            } else {
                [IO.File]::WriteAllText((Join-Path $work "$($it.Key).failed.txt"), $said.Trim())
            }
        }
    }
}
$js | Wait-Job | Receive-Job
$js | Remove-Job
$secs = [int]((Get-Date) - $t0).TotalSeconds

function Get-Outcome($dir, $key) {
    foreach ($ext in '.dxil', '.refused.txt', '.failed.txt') {
        $p = Join-Path $dir "$key$ext"
        if (Test-Path $p) { return @{ Kind = $ext; Hash = (Get-FileHash $p).Hash } }
    }
    return @{ Kind = 'none'; Hash = '' }
}

# dxrw has no version of its own: the source's, and the binary's hash.
$srcVer = [regex]::Match((Get-Content -Raw (Join-Path $root 'proxy\version.h')), 'DXR_TIER11_VERSION\s+"([^"]+)"').Groups[1].Value
$ver = "source $srcVer, dxrw MD5 $((Get-FileHash -Algorithm MD5 $New).Hash)"
$lowered = @(Get-ChildItem $work -Filter *.dxil).Count
$failedRuns = @(Get-ChildItem $work -Filter *.failed.txt).Count
if ($Seed) {
    if (Test-Path $Ref) { Remove-Item -Recurse -Force $Ref }
    Move-Item $work $Ref
    [IO.File]::WriteAllText((Join-Path $Ref 'label.txt'), "$New`r`n$ver`r`n$(Get-Date -Format s)`r`n")
    Write-Host "reference made: $($inputs.Count) inputs, $lowered lowered, $failedRuns failed otherwise, in $secs s"
    exit 0
}

$same = 0; $diff = @()
foreach ($it in $inputs) {
    $a = Get-Outcome $Ref $it.Key
    $b = Get-Outcome $work $it.Key
    if ($a.Kind -eq $b.Kind -and $a.Hash -eq $b.Hash) { $same++ }
    else { $diff += "$($it.Key): reference $($a.Kind), new $($b.Kind)" }
}
$label = (Get-Content (Join-Path $Ref 'label.txt') | Select-Object -First 2) -join ', '
Write-Host "$same of $($inputs.Count) the same ($lowered lowered) against the reference ($label), in $secs s"
$diff | Select-Object -First 20 | ForEach-Object { Write-Host "  $_" }
if ($diff.Count -gt 20) { Write-Host "  ... and $($diff.Count - 20) more" }
if ($Accept) {
    Remove-Item -Recurse -Force $Ref
    Move-Item $work $Ref
    [IO.File]::WriteAllText((Join-Path $Ref 'label.txt'), "$New`r`n$ver`r`n$(Get-Date -Format s)`r`n")
    Write-Host 'the new outputs are now the reference.'
} else {
    Remove-Item -Recurse -Force $work
}
exit $diff.Count
