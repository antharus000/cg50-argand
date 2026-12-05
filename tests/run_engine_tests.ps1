<#
Builds and runs the engine tests with UBSan, once with signed and once with unsigned
char: tests/engine_test.c, then tests/oracle.py against the same program. Binaries go
to -OutDir, never into the project.

  run_engine_tests.ps1 -Zig <zig.exe> -Python <python.exe> -OutDir <dir> [-Seed n]
#>
param(
    [Parameter(Mandatory = $true)][string]$Zig,
    [Parameter(Mandatory = $true)][string]$Python,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [int]$Seed = 1
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$cache = Join-Path (Split-Path $Zig) 'cache'
if ($null -eq $env:ZIG_GLOBAL_CACHE_DIR) { $env:ZIG_GLOBAL_CACHE_DIR = $cache }
if ($null -eq $env:ZIG_LOCAL_CACHE_DIR) { $env:ZIG_LOCAL_CACHE_DIR = $cache }
New-Item -ItemType Directory -Force $OutDir | Out-Null

$files = @("$root\tests\engine_test.c") + ('bigint', 'rational', 'mathx', 'cplx', 'items' | ForEach-Object { "$root\src\$_.c" })

foreach ($sign in 'signed', 'unsigned') {
    $exe = Join-Path $OutDir "engine_test_$sign.exe"
    & $Zig cc -target x86-windows-gnu -std=c99 -D_GNU_SOURCE -O1 -g -ffp-contract=off `
        '-fsanitize=undefined' '-fno-sanitize-trap=undefined' '-fsanitize-trap=undefined' `
        "-f$sign-char" -Wall -Wextra "-I$root\src" -o $exe @files
    if ($LASTEXITCODE -ne 0) { throw "engine build failed ($sign char)" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "engine_test failed ($sign char)" }
    & $Python -I -B "$root\tests\oracle.py" --cli $exe --seed $Seed
    if ($LASTEXITCODE -ne 0) { throw "oracle failed ($sign char)" }
}
Write-Host 'All engine tests passed.'
