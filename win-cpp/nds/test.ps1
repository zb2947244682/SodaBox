param([Parameter(Mandatory)][string]$Rom)
$ErrorActionPreference='Stop'
$romPath=(Resolve-Path -LiteralPath $Rom).Path
if ([IO.Path]::GetExtension($romPath) -ne '.nds') {throw 'Expected an NDS cartridge'}
$qa=(Resolve-Path "$PSScriptRoot/../build/SodaChecks.exe").Path
foreach ($params in @('--check', "--record nds `"$romPath`" 600")) {
    $result=Start-Process -WorkingDirectory "$PSScriptRoot/build" -FilePath $qa -WindowStyle Hidden -ArgumentList $params -PassThru -Wait
    if ($result.ExitCode) {throw "NDS check failed: $params"}
}
Get-Content "$PSScriptRoot/build/soda-test.log" -Tail 4
