$ErrorActionPreference = 'Stop'
Set-Location "$PSScriptRoot\.."
[xml]$manifest = Get-Content -Raw build\embedded.xml
$level = $manifest.SelectSingleNode("//*[local-name()='requestedExecutionLevel']")
if ($level.level -ne 'requireAdministrator' -or $level.uiAccess -ne 'false') { throw 'Unexpected UAC manifest' }
if ($manifest.SelectSingleNode("//*[local-name()='dpiAwareness']").InnerText -ne 'PerMonitorV2') { throw 'Unexpected DPI manifest' }
$allowed = 'version','ws2_32','iphlpapi','d3d11','dxgi','imm32','d2d1','dwrite','dwmapi','shell32','ole32','oleaut32','advapi32','shlwapi','kernel32','user32','gdi32','windowscodecs','shcore','api-ms-win-shcore-scaling-l1-1-1','winhttp','secur32','winmm','bcrypt','crypt32','mf','mfplat','mfreadwrite','api-ms-win-core-synch-l1-2-0','api-ms-win-core-winrt-l1-1-0','api-ms-win-core-winrt-error-l1-1-1'
$dlls = @(Get-Content build\deps.txt | ForEach-Object {
    if ($_ -match '^\s*(\S+)\.dll\s*$') { $Matches[1] }
})
if (!$dlls.Count) { throw 'No PE dependencies found' }
foreach ($dll in $dlls) { if ($dll -notin $allowed) { throw "Unexpected import $dll" } }
# Use IFileOpenDialog and IFileSaveDialog for file selection. Disallow legacy common dialogs.
$widgets = '\b(?:TrackPopupMenu(?:Ex)?|CreatePopupMenu|CreateMenu|MessageBox(?:Ex)?|GetOpenFileName|GetSaveFileName|TaskDialog(?:Indirect)?)[AW]?\s*\(|L"(?:EDIT|BUTTON|COMBOBOX|LISTBOX|Segoe Fluent Icons|Segoe MDL2 Assets)"'
$matchesUI = Get-ChildItem src -File | Where-Object { $_.Extension -in '.cpp','.h' } | Select-String -Pattern $widgets
if ($matchesUI) { throw "Unexpected native UI in $($matchesUI[0])" }
$bytes = [IO.File]::ReadAllBytes((Resolve-Path build\SodaBox.exe))
$pe = [BitConverter]::ToInt32($bytes, 60)
if ([BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x8664) { throw 'Expected x64 PE' }
if ((Get-Item -LiteralPath build\SodaBox.exe).VersionInfo.OriginalFilename -cne '汽水盒子.exe') { throw 'Unexpected original filename' }
[xml]$gameManifest = Get-Content -Raw build\rapid.xml
if ($gameManifest.SelectSingleNode("//*[local-name()='requestedExecutionLevel']").level -ne 'requireAdministrator' -or
    $gameManifest.SelectSingleNode("//*[local-name()='dpiAwareness']").InnerText -ne 'PerMonitorV2') { throw 'Unexpected game manifest' }
$gameDlls = @(Get-Content build\rapid-deps.txt | ForEach-Object {
    if ($_ -match '^\s*(\S+)\.dll\s*$') { $Matches[1] }
})
if (!$gameDlls.Count) { throw 'No game dependencies found' }
foreach ($dll in $gameDlls) {
    if ($dll -notin $allowed -and $dll -ne 'xinput1_4') { throw "Unexpected game import $dll" }
}
$game = Get-Item -LiteralPath build\RapidGBA.exe
$version = [regex]::Match((Get-Content -Raw release.h), 'LITEBOX_VERSION_TEXT "([0-9.]+)"').Groups[1].Value
foreach ($exe in @($game, (Get-Item -LiteralPath build\SodaBox.exe))) {
    if (!$version -or $exe.VersionInfo.FileVersion -ne $version -or $exe.VersionInfo.ProductVersion -ne $version) {
        throw "Version mismatch for $($exe.Name), expected $version"
    }
}
$bytes = [IO.File]::ReadAllBytes($game.FullName)
if ([BitConverter]::ToUInt16($bytes, [BitConverter]::ToInt32($bytes, 60) + 4) -ne 0x8664 -or
    $game.VersionInfo.OriginalFilename -cne '汽水GBA模拟器.exe') { throw 'Unexpected game binary' }
