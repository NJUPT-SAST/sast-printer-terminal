param(
    [string]$CompilerBin,
    [string]$OpenSsl = 'openssl'
)

$ErrorActionPreference = 'Stop'
$stm32 = Join-Path $PSScriptRoot '../sast_printer_screen_prj/Core'
$build = Join-Path $PSScriptRoot 'build'
$json = Join-Path $PSScriptRoot '.pio/libdeps/esp12f-test/ArduinoJson/src'
if (!(Test-Path -LiteralPath $json)) { throw 'Run setup.ps1 to install ArduinoJson first.' }
New-Item -ItemType Directory -Path $build -Force | Out-Null

$gcc = 'gcc.exe'
$cxx = 'g++.exe'
if ($CompilerBin) {
    $gcc = Join-Path $CompilerBin $gcc
    $cxx = Join-Path $CompilerBin $cxx
}
$linkObject = Join-Path $build 'stm32-printer-link.o'
$testExe = Join-Path $build 'bridge-test.exe'
$oldPath = $env:Path
try {
    if ($CompilerBin) { $env:Path = "$CompilerBin;$oldPath" }
    & $gcc -std=c11 -Wall -Wextra -O2 "-I$stm32/Inc" -c "$stm32/Src/printer_link.c" -o $linkObject
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $compilerArgs = @(
        '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O2',
        "-I$stm32/Inc", "-I$PSScriptRoot/include", "-I$json",
        "$PSScriptRoot/tests/bridge_test.cpp", "$PSScriptRoot/src/protocol.cpp", "$PSScriptRoot/src/goprint.cpp",
        $linkObject, '-o', $testExe
    )
    & $cxx @compilerArgs
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $testExe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & (Join-Path $PSScriptRoot '.venv/Scripts/python.exe') "$PSScriptRoot/tests/https_smoke.py" $testExe $OpenSsl
    exit $LASTEXITCODE
} finally {
    $env:Path = $oldPath
}
