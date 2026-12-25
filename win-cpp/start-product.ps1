param([Parameter(Mandatory)][string]$Published)
$ErrorActionPreference = 'Stop'
$exe = Get-Item -LiteralPath $Published
$app = Start-Process -FilePath $exe.FullName -WorkingDirectory $exe.DirectoryName -Verb RunAs -PassThru
if ($app.WaitForExit(1500)) {
    throw "$Published exited during startup (exit code $($app.ExitCode))"
}
Write-Host "Started $Published (PID $($app.Id))"
