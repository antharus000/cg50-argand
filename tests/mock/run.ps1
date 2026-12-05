<#
Builds the real UI (src/main.c, ui.c, gfx.c and the engine) against the host mock
with UBSan, once with signed and once with unsigned char, and runs every script in
tests/mock/scripts. With -Python it also runs pseudo-random keys. Screenshots go to
-OutDir, never into the project. The plot's own tests and the cost test are in
tests/run_plot_tests.ps1; the engine's are tests/engine_test.c and tests/oracle.py.

  run.ps1 -Zig <path to zig.exe> -OutDir <dir> [-Python <python.exe>] [-FuzzKeys n]
#>
param(
    [Parameter(Mandatory = $true)][string]$Zig,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$Python = '',
    [int]$FuzzKeys = 40000
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$cache = Join-Path (Split-Path $Zig) 'cache'
if ($null -eq $env:ZIG_GLOBAL_CACHE_DIR) { $env:ZIG_GLOBAL_CACHE_DIR = $cache }
if ($null -eq $env:ZIG_LOCAL_CACHE_DIR) { $env:ZIG_LOCAL_CACHE_DIR = $cache }

$shots = Join-Path $OutDir 'shots'
New-Item -ItemType Directory -Force $shots | Out-Null

$sources = 'main','ui','gfx','glyph','plot','items','cplx','mathx','rational','bigint' | ForEach-Object { "$root\src\$_.c" }
$sources += "$root\tests\mock\mock.c"

$failed = 0
foreach ($sign in 'signed','unsigned') {
    $exe = Join-Path $OutDir "ui_host_$sign.exe"
    & $Zig cc -target x86-windows-gnu -std=c99 -D_GNU_SOURCE -ffp-contract=off -O1 -g -Wall -Wextra `
        '-fsanitize=undefined,float-cast-overflow' '-fsanitize-trap=undefined,float-cast-overflow' `
        "-f$sign-char" -Dmain=device_main `
        "-I$root\tests\mock" "-I$root\src" @sources -o $exe
    if ($LASTEXITCODE -ne 0) { throw "host build failed ($sign char)" }

    foreach ($script in Get-ChildItem -LiteralPath "$root\tests\mock\scripts" -Filter '*.txt' | Sort-Object Name) {
        $out = & $exe $script.FullName $shots
        Write-Host "$sign $($script.Name): $out"
        if ($LASTEXITCODE -ne 0) { $failed++ }
    }

    if ($Python -ne '') {
        foreach ($seed in 1, 2) {
            $fuzz = Join-Path $OutDir "fuzz_$seed.txt"
            & $Python -I -B "$root\tests\mock\fuzz_keys.py" $fuzz $FuzzKeys $seed
            if ($LASTEXITCODE -ne 0) { throw 'fuzz script failed' }
            $out = & $exe $fuzz $shots
            Write-Host "$sign fuzz seed $seed : $out"
            if ($LASTEXITCODE -ne 0) { $failed++ }
        }
    }
}

if ($failed -ne 0) { throw "$failed script run(s) failed." }
Write-Host 'All UI scripts passed.'
