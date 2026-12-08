$ErrorActionPreference = 'Stop'
$parser = Join-Path $PSScriptRoot '..\ReportParser.cs'
$tests = Join-Path $PSScriptRoot 'ReportParserTests.cs'
Add-Type -Path $parser, $tests
[LoRaGaugeHost.ReportParserTests]::Run()
Write-Output 'PASS: ReportParser split and concatenated reports, length and CRC rejection, recovery, 13 slots and read count.'
