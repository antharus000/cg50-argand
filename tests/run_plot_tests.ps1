<#
Builds and runs the plot tests: plot_test (unit, robust, and the pixels the oracle
judges), the geometry oracle and the cost test. Binaries and dumps go to -OutDir,
never into the project.

  run_plot_tests.ps1 -Zig <zig.exe> -Python <python.exe> -OutDir <dir> [-Seed n] [-Quick]
#>
param(
    [Parameter(Mandatory = $true)][string]$Zig,
    [Parameter(Mandatory = $true)][string]$Python,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [int]$Seed = 1,
    [switch]$Quick
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$cache = Join-Path (Split-Path $Zig) 'cache'
if ($null -eq $env:ZIG_GLOBAL_CACHE_DIR) { $env:ZIG_GLOBAL_CACHE_DIR = $cache }
if ($null -eq $env:ZIG_LOCAL_CACHE_DIR) { $env:ZIG_LOCAL_CACHE_DIR = $cache }
New-Item -ItemType Directory -Force $OutDir | Out-Null

$model = 'plot', 'glyph', 'mathx', 'cplx', 'items', 'bigint', 'rational' | ForEach-Object { "$root\src\$_.c" }
$common = @('-target', 'x86-windows-gnu', '-std=c99', '-D_GNU_SOURCE', '-ffp-contract=off',
    '-Wall', '-Wextra', "-I$root\src")
$ub = @('-O1', '-g', '-fsanitize=undefined,float-cast-overflow', '-fno-sanitize-trap=undefined',
    '-fsanitize-trap=undefined,float-cast-overflow')

function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed." } }

foreach ($sign in 'signed', 'unsigned') {
    $exe = Join-Path $OutDir "plot_test_$sign.exe"
    & $Zig cc @common @ub "-f$sign-char" -o $exe "$root\tests\plot_test.c" @model
    Check "build ($sign char)"
    & $exe unit; Check "unit ($sign char)"
    $count = if ($Quick) { 300 } else { 4000 }
    & $exe robust $Seed $count; Check "robust ($sign char)"
    $oracle = @('-I', '-B', "$root\tests\geometry_oracle.py", '--cli', $exe, '--work', $OutDir, '--seed', $Seed)
    if ($Quick) { $oracle += '--quick' }
    & $Python @oracle; Check "oracle ($sign char)"
}

# The cost test: plot and mathx as soft-float objects, the counters as hard-float.
$soft = @('-O1', '-msoft-float', '-mno-sse', '-mno-x87', '-DPLOT_STATS',
    '-Dmx_sqrt=sf_sqrt', '-Dmx_fabs=sf_fabs', '-Dmx_sin=sf_sin', '-Dmx_cos=sf_cos',
    '-Dmx_atan2=sf_atan2', '-Dmx_sincospi=sf_sincospi')
& $Zig cc @common @soft -c -o "$OutDir\plot_soft.o" "$root\src\plot.c"; Check 'soft plot'
& $Zig cc @common @soft -c -o "$OutDir\mathx_soft.o" "$root\src\mathx.c"; Check 'soft mathx'
$hard = 'glyph', 'mathx', 'cplx', 'items', 'bigint', 'rational' | ForEach-Object { "$root\src\$_.c" }
# plot again with hardware floats, under other names: the counted code must draw the same.
$rename = 'plot_item_colour', 'plot_fit', 'plot_zoom', 'plot_pan', 'plot_draw', 'plot_grid_text',
    'plot_grid_step', 'plot_format_value', 'plot_labels' | ForEach-Object { "-D$_=hd_$_" }
& $Zig cc @common -O1 @rename -c -o "$OutDir\plot_hard.o" "$root\src\plot.c"; Check 'hard plot'
& $Zig cc @common -O1 -DPLOT_STATS -o "$OutDir\cost_test.exe" "$root\tests\cost_test.c" `
    "$OutDir\plot_soft.o" "$OutDir\mathx_soft.o" "$OutDir\plot_hard.o" @hard
Check 'cost build'
& "$OutDir\cost_test.exe"; Check 'cost test'
Write-Host 'All plot tests passed.'
