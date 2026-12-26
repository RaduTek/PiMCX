# Copies the driver interfaces PiMCX uses from a CEonPi checkout into bsp\
# and records the CEonPi commit in bsp\VERSION.txt.
#
# Refuses to run if any of those files has uncommitted changes in CEonPi, so
# that VERSION.txt always describes exactly what was copied.
param(
    [string]$BspRoot = (Join-Path $PSScriptRoot '..\..\CEonPi')
)

$ErrorActionPreference = 'Stop'

$inc = 'platform/raspi/src/sharedinc'
$lib = 'platform/raspi/src/Common/vcmmal'
$files = @(
    @('LICENSE',          'LICENSE'),
    @("$inc/vc4ovl.h",    'include/vc4ovl.h'),
    @("$inc/vchiqapi.h",  'include/vchiqapi.h'),
    @("$inc/vcmmal.h",    'include/vcmmal.h'),
    @("$inc/mmalwire.h",  'include/mmalwire.h'),
    @("$inc/vidinfo.h",   'include/vidinfo.h'),
    @("$inc/cirapi.h",    'include/cirapi.h'),
    @("$inc/eglwindow.h", 'include/eglwindow.h'),
    @("$lib/vcmmal.c",    'vcmmal/vcmmal.c'),
    @("$lib/vidinfo.cpp", 'vcmmal/vidinfo.cpp')
)

$BspRoot = (Resolve-Path $BspRoot).ProviderPath
$dest = Join-Path (Split-Path $PSScriptRoot -Parent) 'bsp'
$sources = $files | ForEach-Object { $_[0] }

# Every file must exist and be tracked; git fails otherwise
git -C $BspRoot ls-files --error-unmatch -- $sources | Out-Null
if ($LASTEXITCODE -ne 0) { throw "Not all files are tracked in $BspRoot" }

$dirty = git -C $BspRoot status --porcelain -- $sources
if ($LASTEXITCODE -ne 0) { throw "git status failed in $BspRoot" }
if ($dirty) { throw "Uncommitted changes in CEonPi:`n$($dirty -join "`n")" }

$commit = git -C $BspRoot rev-parse HEAD
if ($LASTEXITCODE -ne 0) { throw "git rev-parse failed in $BspRoot" }

foreach ($f in $files) {
    $to = Join-Path $dest $f[1]
    New-Item -ItemType Directory -Force (Split-Path $to -Parent) | Out-Null
    Copy-Item (Join-Path $BspRoot $f[0]) $to -Force
}

$text = @(
    'Copied from CEonPi by tools\sync-bsp.ps1. Do not edit the files here.',
    "commit $commit"
)
[IO.File]::WriteAllLines((Join-Path $dest 'VERSION.txt'), $text, [Text.Encoding]::ASCII)
Write-Host "Synced $($files.Count) files from CEonPi $commit"
