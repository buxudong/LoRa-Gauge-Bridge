param(
    [string] $DevicePack = "$env:LOCALAPPDATA/Arm/Packs/Keil/STM32G0xx_DFP/1.2.0",
    [string] $CmsisPack = "$env:LOCALAPPDATA/Arm/Packs/ARM/CMSIS/6.1.0"
)

$ErrorActionPreference = 'Stop'
$device = Join-Path $DevicePack 'Drivers/CMSIS/Device/ST/STM32G0xx'
$ll = Join-Path $DevicePack 'Drivers/STM32G0xx_HAL_Driver/Inc'
$core = Join-Path $CmsisPack 'CMSIS/Core/Include'
$files = @{
    'device/stm32g0xx.h'           = "$device/Include/stm32g0xx.h"
    'device/stm32g031xx.h'         = "$device/Include/stm32g031xx.h"
    'device/system_stm32g0xx.h'    = "$device/Include/system_stm32g0xx.h"
    'device/system_stm32g0xx.c'    = "$device/Source/Templates/system_stm32g0xx.c"
    'device/startup_stm32g031xx.s' = "$device/Source/Templates/arm/startup_stm32g031xx.s"
}
foreach ($header in 'adc','bus','gpio','iwdg','usart') {
    $name = "stm32g0xx_ll_$header.h"
    $files["ll/$name"] = "$ll/$name"
}
foreach ($source in $files.Values + @("$core/core_cm0plus.h")) {
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "STM32G0 SDK file missing: $source"
    }
}
$sdk = Join-Path $PSScriptRoot 'vendor/g0'
foreach ($relative in $files.Keys) {
    $destination = Join-Path $sdk $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath $files[$relative] -Destination $destination -Force
}
New-Item -ItemType Directory -Path "$sdk/core" -Force | Out-Null
Copy-Item -Path "$core/*" -Destination "$sdk/core" -Recurse -Force
