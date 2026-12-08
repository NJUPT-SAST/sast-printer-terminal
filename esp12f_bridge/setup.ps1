$ErrorActionPreference = 'Stop'
$venv = Join-Path $PSScriptRoot '.venv'
$pythonExe = Join-Path $venv 'Scripts/python.exe'
if (!(Test-Path -LiteralPath $pythonExe)) {
    py -3.12 -m venv $venv
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& $pythonExe -m pip --disable-pip-version-check install 'platformio==6.2.0'
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& (Join-Path $PSScriptRoot 'pio.ps1') pkg install -e esp12f-test
exit $LASTEXITCODE
