param(
    [string] $ArmBin = 'C:/Keil_v5/ARM/ARMCLANG/bin',
    [switch] $UsbTrace
)

$ErrorActionPreference = 'Stop'
$ArmBin = (Resolve-Path -LiteralPath $ArmBin).Path
Push-Location $PSScriptRoot
try {
    if (!(Test-Path -LiteralPath 'vendor/g0/device/stm32g031xx.h')) {
        throw 'Run import-sdk.ps1 with the installed STM32G0 device and Arm CMSIS packs first.'
    }
    $out = 'build'
    if ($UsbTrace) {
        $out = 'build/usb-trace'
    }
    New-Item -ItemType Directory -Path $out -Force | Out-Null
    $sources = @('src/main.c', 'src/node_protocol.c', 'vendor/g0/device/system_stm32g0xx.c')
    $compileFlags = @('--target=arm-arm-none-eabi', '-mcpu=cortex-m0plus', '-mthumb',
                      '-std=c99', '-g', '-O2', '-DSTM32G031xx',
                      '-Isrc', '-Ivendor/g0/device', '-Ivendor/g0/core', '-Ivendor/g0/ll')
    if ($UsbTrace) {
        $compileFlags += '-DNODE_USB_TRACE'
    }
    $objects = @()
    foreach ($source in $sources) {
        $object = "$out/" + [IO.Path]::GetFileNameWithoutExtension($source) + '.o'
        & "$ArmBin/armclang.exe" @compileFlags -c $source -o $object
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
        $objects += $object
    }
    $startup = "$out/startup_stm32g031xx.o"
    & "$ArmBin/armasm.exe" --cpu Cortex-M0plus -g 'vendor/g0/device/startup_stm32g031xx.s' -o $startup
    if ($LASTEXITCODE -ne 0) { throw 'Startup assembly failed.' }
    $linkFlags = @('--cpu', 'Cortex-M0plus', '--scatter', 'flash.sct', '--strict',
                   '--info', 'sizes', "--list=$out/LoRaNode.map")
    & "$ArmBin/armlink.exe" @linkFlags -o "$out/LoRaNode.axf" $startup @objects
    if ($LASTEXITCODE -ne 0) { throw 'Link failed.' }
    & "$ArmBin/fromelf.exe" --i32combined --output "$out/LoRaNode.hex" "$out/LoRaNode.axf"
    if ($LASTEXITCODE -ne 0) { throw 'HEX generation failed.' }
    Write-Output (Get-Item -LiteralPath "$out/LoRaNode.hex").FullName
} finally {
    Pop-Location
}
