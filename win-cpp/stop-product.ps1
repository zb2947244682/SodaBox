param(
    [Parameter(Mandatory)][string]$Binary,
    [Parameter(Mandatory)][string]$Published
)
$ErrorActionPreference = 'Stop'
$paths = @([IO.Path]::GetFullPath($Binary), [IO.Path]::GetFullPath($Published))
$names = foreach ($path in $paths) { [IO.Path]::GetFileNameWithoutExtension($path) }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)

foreach ($process in Get-Process -Name $names -ErrorAction SilentlyContinue) {
    try {
        $image = $process.Path
        if (!$image) { throw "Cannot inspect $($process.ProcessName) ($($process.Id))" }
        if ($image -notin $paths) { continue }
        Write-Host "Stopping $image (PID $($process.Id))"
        $process.Kill()
        if (!$process.WaitForExit(10000)) { throw "Timed out stopping $image" }
    } catch {
        if (!(Get-Process -Id $process.Id -ErrorAction SilentlyContinue)) { continue }
        if ($admin) { throw }
        # Recheck paths with elevation. Never terminate by name alone.
        $arguments = '-NoProfile -ExecutionPolicy Bypass -File "{0}" "{1}" "{2}"' -f $PSCommandPath, $paths[0], $paths[1]
        $child = Start-Process powershell.exe -Verb RunAs -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden
        if ($child.ExitCode) { throw "Cannot stop product. Run the build as administrator." }
        return
    }
}
