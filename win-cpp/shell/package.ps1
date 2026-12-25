param($Exe,$Output,$Sdk,$Manifest="AppxManifest.xml")
$ErrorActionPreference='Stop'
$stage=Join-Path $env:TEMP ("soda-msix-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    Copy-Item -LiteralPath $Exe -Destination $stage
    Copy-Item -LiteralPath "$PSScriptRoot\$Manifest" -Destination "$stage\AppxManifest.xml"
    Add-Type -AssemblyName System.Drawing
    $icon=New-Object System.Drawing.Icon("$PSScriptRoot\..\src\lite.ico",256,256)
    $bitmap=$icon.ToBitmap()
    $bitmap.Save("$stage\Logo.png",[System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
    $icon.Dispose()
    & $Sdk pack /o /d $stage /p $Output
    $code=$LASTEXITCODE
} finally {
    foreach ($name in @((Split-Path $Exe -Leaf), 'AppxManifest.xml', 'Logo.png')) {
        $file=Join-Path $stage $name
        if (Test-Path -LiteralPath $file) { Remove-Item -LiteralPath $file }
    }
    [IO.Directory]::Delete($stage)
}
exit $code
