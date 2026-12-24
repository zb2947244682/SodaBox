param($Exe,$Output,$Sdk,$Manifest="AppxManifest.xml")
$ErrorActionPreference='Stop'
$stage=Join-Path (Split-Path $Output) ([IO.Path]::GetFileNameWithoutExtension($Output)+"-stage")
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item -LiteralPath $Exe -Destination $stage
Copy-Item -LiteralPath "$PSScriptRoot\$Manifest" -Destination "$stage\AppxManifest.xml"
Add-Type -AssemblyName System.Drawing
$icon=New-Object System.Drawing.Icon("$PSScriptRoot\..\src\lite.ico",256,256)
$bitmap=$icon.ToBitmap()
$bitmap.Save("$stage\Logo.png",[System.Drawing.Imaging.ImageFormat]::Png)
$bitmap.Dispose()
$icon.Dispose()
& $Sdk pack /o /d $stage /p $Output
exit $LASTEXITCODE
