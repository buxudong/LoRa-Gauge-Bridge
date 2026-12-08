param(
    [string] $ArmBin = 'C:/Keil_v5/ARM/ARMCC/bin',
    [switch] $UsbTrace
)

$ErrorActionPreference = 'Stop'
$ArmBin = (Resolve-Path -LiteralPath $ArmBin).Path
Push-Location $PSScriptRoot
try {
    $sdk = 'vendor/f103'
    if (!(Test-Path -LiteralPath "$sdk/CMSIS/stm32f10x.h")) {
        throw 'Run import-sdk.ps1 -Demo with the F103 board example first.'
    }
    $out = 'build'
    if ($UsbTrace) {
        $out = 'build/usb-trace'
    }
    New-Item -ItemType Directory -Path $out -Force | Out-Null
    $spl = "$sdk/STM32F10x_StdPeriph_Driver"
    $sources = @('src/main.c', 'src/node_protocol.c', "$sdk/CMSIS/system_stm32f10x.c")
    foreach ($module in 'adc', 'gpio', 'iwdg', 'rcc', 'usart') {
        $sources += "$spl/src/stm32f10x_$module.c"
    }
    $compileFlags = @('--cpu=Cortex-M3', '--c99', '--split_sections', '-g', '-O2',
                      '-DSTM32F10X_MD', '-DUSE_STDPERIPH_DRIVER', '-Isrc',
                      "-I$sdk/CMSIS", "-I$spl/inc")
    if ($UsbTrace) {
        $compileFlags += '-DNODE_USB_TRACE'
    }
    $objects = @()
    foreach ($source in $sources) {
        $object = "$out/" + [IO.Path]::GetFileNameWithoutExtension($source) + '.o'
        & "$ArmBin/armcc.exe" @compileFlags -c $source -o $object
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $source" }
        $objects += $object
    }
    $startup = "$out/startup_stm32f10x_md.o"
    & "$ArmBin/armasm.exe" --cpu=Cortex-M3 -g "$sdk/CMSIS/startup/startup_stm32f10x_md.s" -o $startup
    if ($LASTEXITCODE -ne 0) { throw 'Startup assembly failed.' }
    $linkFlags = @('--cpu=Cortex-M3', '--scatter', 'flash.sct', '--strict',
                   '--map', '--info', 'sizes', "--list=$out/LoRaNode.map")
    & "$ArmBin/armlink.exe" @linkFlags -o "$out/LoRaNode.axf" $startup @objects
    if ($LASTEXITCODE -ne 0) { throw 'Link failed.' }
    & "$ArmBin/fromelf.exe" --i32combined --output "$out/LoRaNode.hex" "$out/LoRaNode.axf"
    if ($LASTEXITCODE -ne 0) { throw 'HEX generation failed.' }
    Write-Output (Get-Item -LiteralPath "$out/LoRaNode.hex").FullName
} finally {
    Pop-Location
}
