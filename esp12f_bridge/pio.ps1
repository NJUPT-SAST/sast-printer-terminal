$pioExe = Join-Path $PSScriptRoot '.venv/Scripts/pio.exe'
if (!(Test-Path -LiteralPath $pioExe)) {
    throw 'Run setup.ps1 to initialize this project.'
}

$previousCoreDir = $env:PLATFORMIO_CORE_DIR
Push-Location -LiteralPath $PSScriptRoot
try {
    $env:PLATFORMIO_CORE_DIR = Join-Path $PSScriptRoot '.platformio'
    & $pioExe @args
    $pioExit = $LASTEXITCODE
} finally {
    $env:PLATFORMIO_CORE_DIR = $previousCoreDir
    Pop-Location
}
exit $pioExit
