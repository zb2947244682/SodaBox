param([string]$Device="emulator-5586")
$ErrorActionPreference="Stop"
if ($Device -notmatch '^emulator-\d+$') { throw 'Requires an Android emulator' }
$build=Join-Path $PSScriptRoot "../build"
$exe=Join-Path $build "file_peer.exe"
$dir=New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid().ToString("N")))
try {
    foreach($test in "D","U","Empty","WrongKey","Exists","Interrupted") {
        $path=Join-Path $dir.FullName "$test.bin"
        $mode=if($test -in "U","Exists","Interrupted"){"U"}else{"D"}
        $size=if($test -eq "Empty"){0}else{131083}
        $bytes=[byte[]]::new($size)
        for($i=0;$i -lt $size;$i++){$bytes[$i]=$i%251}
        if($mode -eq "D"){[IO.File]::WriteAllBytes($path,$bytes)}
        if($test -eq "Exists"){[IO.File]::WriteAllText($path,"original")}
        $start=[Diagnostics.ProcessStartInfo]::new($exe)
        $start.UseShellExecute=$false
        $start.CreateNoWindow=$true
        $start.RedirectStandardOutput=$true
        $start.ArgumentList.Add($mode)
        $start.ArgumentList.Add($path)
        $peer=[Diagnostics.Process]::Start($start)
        try {
            $ticket=$peer.StandardOutput.ReadLine()
            if(!$ticket){throw "Peer startup failed"}
            $fields=$ticket.Split("|")
            $fields[1]='10.0.2.2'
            if($test -eq "WrongKey"){$fields[4]="00"*32}
            $reject=if($test -in 'WrongKey','Exists','Interrupted'){'yes'}else{'no'}
            $interrupt=if($test -eq "Interrupted"){'yes'}else{'no'}
            $result=adb -s $Device shell am instrument -w -e interrupt $interrupt -e size $size -e ticket ($fields -join '~') -e reject $reject -e class com.jdjy.litebox.FileTicketTest#windowsPeer com.jdjy.litebox.debug.test/androidx.test.runner.AndroidJUnitRunner
            if(($result -join ' ') -notmatch 'OK \(1 test\)'){throw "Android peer failed $test"}
            if(!$peer.WaitForExit(5000) -or ($peer.ExitCode -eq 0) -ne ($reject -eq 'no')){throw "Windows peer failed $test"}
            if($test -eq "U" -and ![Linq.Enumerable]::SequenceEqual([IO.File]::ReadAllBytes($path),$bytes)){throw 'Mismatch'}
            if($test -eq 'Exists' -and [IO.File]::ReadAllText($path) -ne 'original'){throw 'Overwrite'}
            if($test -eq "Interrupted" -and (Test-Path -LiteralPath $path)){throw "Unverified file published"}
            if(Get-ChildItem -LiteralPath $dir.FullName -Filter '*.part' -Force){throw 'Partial file'}
            "$test PASS"
        } finally {
            if(!$peer.HasExited){$peer.Kill()}
            $peer.Dispose()
        }
    }
} finally {
    foreach($name in "D","U","Empty","WrongKey","Exists","Interrupted"){
        $file=Join-Path $dir.FullName "$name.bin"
        if(Test-Path -LiteralPath $file){Remove-Item -LiteralPath $file}
    }
    if(!(Get-ChildItem -LiteralPath $dir.FullName -Force)){Remove-Item -LiteralPath $dir.FullName}
}
