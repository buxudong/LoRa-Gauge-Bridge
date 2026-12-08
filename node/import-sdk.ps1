param(
    [Parameter(Mandatory = $true)]
    [string] $Demo
)

$ErrorActionPreference = 'Stop'
$libraries = Join-Path (Resolve-Path -LiteralPath $Demo).Path 'Libraries'
$files = @('CMSIS/core_cm3.h', 'CMSIS/stm32f10x.h', 'CMSIS/system_stm32f10x.h',
           'CMSIS/system_stm32f10x.c', 'CMSIS/startup/startup_stm32f10x_md.s')
foreach ($module in 'adc', 'gpio', 'iwdg', 'rcc', 'usart') {
    $files += "STM32F10x_StdPeriph_Driver/inc/stm32f10x_$module.h"
    $files += "STM32F10x_StdPeriph_Driver/src/stm32f10x_$module.c"
}
foreach ($relative in $files) {
    $source = Join-Path $libraries $relative
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "Board example file missing: $source"
    }
}

$sdk = Join-Path $PSScriptRoot 'vendor/f103'
foreach ($relative in $files) {
    $destination = Join-Path $sdk $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $libraries $relative) -Destination $destination -Force
}
