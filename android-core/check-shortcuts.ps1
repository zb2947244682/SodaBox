# Run against a test device with the three signed applications already installed.
param([Parameter(Mandatory)][string]$Serial)
$ErrorActionPreference = 'Stop'
$dump = (& adb -s $Serial shell dumpsys shortcut) -join "`n"
if ($LASTEXITCODE) { throw 'Cannot query Android ShortcutService.' }
$records = $dump -split 'ShortcutInfo \{id='
foreach ($product in 'litebox', 'rapidgba', 'soda') {
    $package = "com.jdjy.$product"
    $prefix = if ($product -eq 'rapidgba') { 'gba' } else { 'soda' }
    $target = if ($product -eq 'rapidgba') { 'ReceiveShortcutActivity' } else { 'ReceiveEntry' }
    foreach ($type in 'APK', 'ROM') {
        $id = 'receive_' + $type.ToLowerInvariant()
        $entries = @($records | Where-Object {
            $_.StartsWith("$id,") -and $_.Contains("packageName=$package" + "`n")
        })
        if ($product -eq 'litebox' -and $type -eq 'ROM') {
            if ($entries.Count) { throw "Unexpected $package $id shortcut" }
            continue
        }
        if ($entries.Count -ne 1) { throw "Expected one $package $id shortcut" }
        $record = ($entries[0] -split 'bitmapPath=')[0]
        if (!$record.Contains("shortLabel=接收$type,") -or
            !$record.Contains('disabledReason=[Not disabled]') -or
            !$record.Contains("act=$prefix.RECEIVE_$type ") -or
            !$record.Contains("cmp=$package/") -or !$record.Contains(".$target ") -or
            !$record.Contains("drawable/$id]")) {
            throw "Check the label, status, intent and icon of $package $id"
        }
        Write-Output "PASS $package $id"
    }
}
