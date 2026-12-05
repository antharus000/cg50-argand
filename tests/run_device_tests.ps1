<#
Checks what no host test can: the add-in as the SDK really compiles and links it, with the
SDK's own libgcc. Host builds use another ABI, so they cannot show an ABI fault.

  1. Makefile: CFLAGS has -mnomacsave.
  2. check_mac.py: no object reads MAC after a call without a new multiply.
  3. tests/device/sh4emu.c, a small SH-4A interpreter, runs the linked image on the key runs
     in scenes.txt, with only the OS calls stubbed. No run may fault, and every frame must
     match the host build of the same sources.
  4. The second F4 of the "info" run costs well under the first, as Info is kept.

Objects come from build.ps1, which also rewrites Argand.g3a from the same sources, or from
-ObjDir if given. Everything else goes to -OutDir. Not a test of real hardware.

  run_device_tests.ps1 -Zig <zig.exe> -Python <python.exe> -OutDir <dir> [-ObjDir <dir>]
#>
param(
    [Parameter(Mandatory = $true)][string]$Zig,
    [Parameter(Mandatory = $true)][string]$Python,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$ObjDir = ''
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$dev = Join-Path $root 'tests\device'
$sdk = Join-Path $root 'sdk\PrizmSDK-win-0.6'
$cache = Join-Path (Split-Path $Zig) 'cache'
if ($null -eq $env:ZIG_GLOBAL_CACHE_DIR) { $env:ZIG_GLOBAL_CACHE_DIR = $cache }
if ($null -eq $env:ZIG_LOCAL_CACHE_DIR) { $env:ZIG_LOCAL_CACHE_DIR = $cache }
New-Item -ItemType Directory -Force $OutDir | Out-Null

function Check($what) { if ($LASTEXITCODE -ne 0) { throw "$what failed." } }
$failed = 0

# 1. The flag.
if (-not (Select-String -LiteralPath (Join-Path $root 'Makefile') -Pattern '^CFLAGS.*-mnomacsave' -Quiet)) {
    Write-Host 'FAIL: the Makefile''s CFLAGS do not have -mnomacsave'
    $failed++
}

# The real objects.
if ($ObjDir -eq '') {
    $ObjDir = Join-Path $OutDir 'obj'
    if (Test-Path -LiteralPath $ObjDir) { Remove-Item -Recurse -Force -LiteralPath $ObjDir }
    & (Join-Path $root 'build.ps1') -KeepBuildTo $ObjDir | Out-Null
}

# 2. The compiled code.
& $Python -I -B (Join-Path $dev 'check_mac.py') (Join-Path $sdk 'bin\sh3eb-elf-objdump.exe') $ObjDir
if ($LASTEXITCODE -ne 0) { $failed++ }

# 3. The linked image, with the stubs first so that they win over libfxcg.
$savedPath = $env:PATH
$env:PATH = (Join-Path $sdk 'bin') + ';' + $savedPath
try {
    $gcc = Join-Path $sdk 'bin\sh3eb-elf-gcc.exe'
    $stubs = Join-Path $OutDir 'syscalls.o'
    Push-Location -LiteralPath $OutDir
    try {
        & $gcc -Os -mb -m4a-nofpu -mhitachi -mnomacsave -nostdlib "-I$sdk\include" -c (Join-Path $dev 'syscalls.c') -o $stubs
        Check 'stubs build'
        $objs = @(Get-ChildItem -LiteralPath $ObjDir -Filter '*.o' | ForEach-Object { $_.FullName })
        $image = Join-Path $OutDir 'image.bin'
        & $gcc -mb -m4a-nofpu -mhitachi -nostdlib "-T$sdk\toolchain\prizm.x" '-Wl,-static' '-Wl,-gc-sections' `
            -o $image $stubs @objs "-L$sdk\lib" -lc -lfxcg -lgcc
        Check 'image link'
    } finally {
        Pop-Location
    }
} finally {
    $env:PATH = $savedPath
}

$emu = Join-Path $OutDir 'sh4emu.exe'
& $Zig cc -target x86-windows-gnu -std=c99 -D_GNU_SOURCE -O2 -o $emu (Join-Path $dev 'sh4emu.c')
Check 'emulator build'

$host_exe = Join-Path $OutDir 'host_frames.exe'
$sources = 'ui', 'gfx', 'glyph', 'plot', 'items', 'cplx', 'mathx', 'rational', 'bigint' | ForEach-Object { "$root\src\$_.c" }
& $Zig cc -target x86-windows-gnu -std=c99 -D_GNU_SOURCE -O1 -ffp-contract=off -DHOST "-I$root\tests\mock" "-I$root\src" `
    -o $host_exe (Join-Path $dev 'syscalls.c') @sources
Check 'host build'

$scenes = Join-Path $OutDir 'scenes'
New-Item -ItemType Directory -Force $scenes | Out-Null
& $Python -I -B (Join-Path $dev 'keys.py') (Join-Path $dev 'scenes.txt') $scenes
Check 'key files'

$frames = 0
foreach ($keys in Get-ChildItem -LiteralPath $scenes -Filter '*.txt') {
    $name = $keys.BaseName
    $elog = Join-Path $scenes "$name.emu"
    $hlog = Join-Path $scenes "$name.host"
    & $emu (Join-Path $OutDir 'image.bin') $keys.FullName $elog | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL: $name faulted on the emulated device:"
        Get-Content -LiteralPath $elog | Where-Object { $_ -match 'FAULT' } | ForEach-Object { Write-Host "  $_" }
        $failed++
    }
    & $host_exe $keys.FullName $hlog
    Check "host run of $name"

    # An emulator row is: index key instructions stack writes reads hash.
    $emu_rows = @{}
    foreach ($line in Get-Content -LiteralPath $elog) {
        $f = $line -split ' '
        if ($f.Count -eq 7 -and $f[0] -match '^-?\d+$') { $emu_rows[[int]$f[0]] = $f }
    }
    $differ = 0
    $first = $null
    foreach ($line in Get-Content -LiteralPath $hlog) {
        $f = $line -split ' '
        $i = [int]$f[0]
        if ($emu_rows.ContainsKey($i)) {
            $frames++
            if ($emu_rows[$i][6] -ne $f[1]) {
                $differ++
                if ($null -eq $first) { $first = $i }
            }
        }
    }
    if ($differ -ne 0) {
        Write-Host "FAIL: $name has $differ frames unlike the host's, first after key index $first"
        $failed++
    }

    # 4. The list ends F4 F6 F4 F6: the last rows but one and three are those of each F4.
    if ($name -eq 'info' -and $emu_rows.Count -ge 5) {
        $n = ($emu_rows.Keys | Measure-Object -Maximum).Maximum
        $f1 = [long]$emu_rows[[int]($n - 3)][2]
        $f2 = [long]$emu_rows[[int]($n - 1)][2]
        Write-Host "info: first F4 $f1 instructions, second F4 $f2"
        if ($f2 * 4 -gt $f1) {
            Write-Host 'FAIL: the second F4 costs too much of the first: Info should be kept'
            $failed++
        }
    }
}
Write-Host "device: $frames frames compared, $failed failures"
if ($failed -ne 0) { throw "$failed device check(s) failed." }
Write-Host 'All device tests passed.'
