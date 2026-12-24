param([string]$Device='emulator-5554', [string]$Rom)
$ErrorActionPreference='Stop'
$pkg='com.jdjy.soda.debug'
if ($Rom) {
    if ([IO.Path]::GetExtension($Rom) -ne '.nds') {throw 'Expected an NDS cartridge'}
    $tmp='/data/local/tmp/'+[guid]::NewGuid().ToString('N')+'.nds'
    try {
        adb -s $Device push $Rom $tmp
        if ($LASTEXITCODE) {throw 'Failed to send test cartridge'}
        adb -s $Device shell run-as $pkg cp $tmp cache/test.nds
        if ($LASTEXITCODE) {throw 'Cannot prepare debug cache'}
    } finally {adb -s $Device shell rm -f $tmp}
}
adb -s $Device shell run-as $pkg test -s cache/test.nds
if ($LASTEXITCODE) {throw 'Provide -Rom or install the debug test cartridge in cache/test.nds'}
$tests='NdsAudioTest','NdsStandaloneTest','NdsDeviceTest','PcTransferTest','NdsTransferTest','ReceiveSheetTest'
$classes=($tests | ForEach-Object {"com.jdjy.litebox.$_"}) -join ','
$output=adb -s $Device shell am instrument -w -e class $classes "$pkg.test/androidx.test.runner.AndroidJUnitRunner"
$output
if($LASTEXITCODE -or !($output -match '^OK \(\d+ tests\)')) {throw 'NDS instrumentation failed'}
