param(
    [string]$Package,
    [string]$OpenOcd = 'openocd',
    [string]$AdapterSerial,
    [switch]$Erase
)

$ErrorActionPreference = 'Stop'
if (!$Package -and !$Erase) {
    throw 'Specify -Package and/or explicitly authorize whole-chip erase with -Erase.'
}

$root = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$build = (New-Item -ItemType Directory -Force (Join-Path $root 'Build/flash-fonts')).FullName
$scratch = (New-Item -ItemType Directory (Join-Path $build ('run-' + [guid]::NewGuid().ToString('N')))).FullName
$commands = [Collections.Generic.List[string]]::new()
$commands.Add(@'
gdb_port disabled
tcl_port disabled
telnet_port disabled
init
proc loader {op address length wait_ms} {
    halt
    mww 0x20003f00 $op
    mww 0x20003f04 $address
    mww 0x20003f08 $length
    mww 0x20003f0c 0xffffffff
    reg primask 1
    reg control 0
    reg msp 0x2002fff0
    reg xpsr 0x01000000
    resume 0x20000000
    wait_halt $wait_ms
    set result [read_memory 0x20003f0c 32 3]
    if {[lindex $result 0] != 0} {error "W25Q32 op=$op offset=$address status=$result"}
    echo "W25Q32 verified op=$op offset=$address bytes=$length status=$result"
}
set error_code [catch {
    halt
'@)

if ($Package) { $Package = (Resolve-Path -LiteralPath $Package).Path }
Push-Location $root
try {
    $compilerArgs = @('-mcpu=cortex-m4', '-mthumb', '-Os', '-ffreestanding', '-fno-unwind-tables',
        '-fno-asynchronous-unwind-tables', '-nostdlib', '-IDrivers/CMSIS/Include',
        '-IDrivers/CMSIS/Device/ST/STM32F4xx/Include', '-T', 'Tools/flash_fonts/loader.ld',
        'Tools/flash_fonts/loader.c', '-o', "$build/loader.elf")
    & arm-none-eabi-gcc @compilerArgs
    if ($LASTEXITCODE -ne 0) { throw 'W25Q32 loader build failed.' }
    & arm-none-eabi-objcopy -O binary "$build/loader.elf" "$build/loader.bin"
    if ($LASTEXITCODE -ne 0) { throw 'W25Q32 loader conversion failed.' }

    $commands.Add('load_image {' + "$build/loader.bin".Replace('\', '/') + '} 0x20000000 bin')
    $commands.Add('loader 1 0 0 5000')
    if ($Erase) { $commands.Add('loader 2 0 0 135000') }
    if ($Package) {
        $asset = [IO.File]::ReadAllBytes($Package)
        if ($asset.Length -le 4096 -or $asset.Length -gt 4MB -or
            [Text.Encoding]::ASCII.GetString($asset, 0, 8) -ne 'SASTFNT1' -or
            [BitConverter]::ToUInt32($asset, 8) -ne $asset.Length) {
            throw 'Package is not a fitting SAST font image.'
        }

        function Add-Chunk([int]$address, [int]$length) {
            $bytes = [byte[]]::new($length)
            [Array]::Copy($asset, $address, $bytes, 0, $length)
            $path = (Join-Path $scratch ('chunk-{0:x6}.bin' -f $address)).Replace('\', '/')
            [IO.File]::WriteAllBytes($path, $bytes)
            $commands.Add("load_image {$path} 0x20004000 bin")
            $commands.Add("loader 3 $address $length 20000")
        }
        # Program the first sector last so an interrupted first install has no valid header.
        for ($address = 4096; $address -lt $asset.Length; $address += 128KB) {
            Add-Chunk $address ([Math]::Min(128KB, $asset.Length - $address))
        }
        Add-Chunk 0 4096
    }
    $commands.Add(@'
} detail]
reset run
if {$error_code} {
    echo $detail
    shutdown error
} else {
    shutdown
}
'@)
    $script = Join-Path $scratch 'upload.tcl'
    $commands | Set-Content -LiteralPath $script -Encoding ASCII
    $openOcdArgs = @('-f', (Join-Path $root 'stm32429i_eval.cfg'))
    if ($AdapterSerial) { $openOcdArgs += @('-c', "adapter serial $AdapterSerial") }
    & $OpenOcd @openOcdArgs -f $script
    if ($LASTEXITCODE -ne 0) { throw 'W25Q32 programming or readback failed.' }
} finally {
    Pop-Location
}
