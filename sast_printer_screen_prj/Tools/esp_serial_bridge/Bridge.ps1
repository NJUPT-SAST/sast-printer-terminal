param(
    [ValidateSet('Build', 'Start', 'Status', 'Stop')]
    [string]$Action = 'Build',
    [string]$OpenOcd = 'openocd',
    [ValidatePattern('^[a-zA-Z0-9._:-]+$')]
    [string]$AdapterSerial,
    [ValidateRange(100, 10000)]
    [int]$SwdSpeedKHz = 1000
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$build = Join-Path $root 'Build/esp-serial-bridge'
$elf = Join-Path $build 'bridge.elf'
$image = Join-Path $build 'bridge.bin'

if ($Action -in 'Build', 'Start') {
    New-Item -ItemType Directory -Force -Path $build | Out-Null
    $compilerArgs = @(
        '-mcpu=cortex-m4', '-mthumb', '-std=c11', '-Os', '-Wall', '-Wextra', '-Werror',
        '-ffreestanding', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
        '-nostdlib', "-I$root/Drivers/CMSIS/Include", "-I$root/Drivers/CMSIS/Device/ST/STM32F4xx/Include",
        "-I$root/Core/Inc",
        '-T', (Join-Path $PSScriptRoot 'bridge.ld'), (Join-Path $PSScriptRoot 'bridge.c'),
        (Join-Path $root 'Core/Src/soft_uart.c'),
        '-o', $elf
    )
    & arm-none-eabi-gcc @compilerArgs
    if ($LASTEXITCODE -ne 0) { throw 'SRAM bridge build failed.' }
    & arm-none-eabi-objcopy -O binary $elf $image
    if ($LASTEXITCODE -ne 0) { throw 'SRAM bridge image conversion failed.' }
    $imageSize = (Get-Item -LiteralPath $image).Length
    Write-Output "Built $image ($imageSize bytes)"
}

if ($Action -ne 'Build') {
    $argsOcd = @(
        '-c', "set SWD_SPEED_KHZ $SwdSpeedKHz",
        '-f', (Join-Path $root 'stm32429i_eval.cfg'),
        '-c', "set bridge_action $Action"
    )
    if ($AdapterSerial) { $argsOcd += @('-c', "adapter serial {$AdapterSerial}") }
    if ($Action -eq 'Start') {
        $imageTcl = $image.Replace('\', '/')
        $argsOcd += @('-c', "set bridge_image {$imageTcl}")
    }
    & $OpenOcd @argsOcd -f (Join-Path $PSScriptRoot 'bridge.tcl')
    if ($LASTEXITCODE -ne 0) { throw "SRAM bridge $Action failed." }
}
