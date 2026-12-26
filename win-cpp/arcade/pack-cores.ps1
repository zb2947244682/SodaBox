#requires -Version 7.3
param([string]$Output='E:\Soda', [string[]]$Platforms=@('NES','NDS','SFC','PSX','PSP','PS2','PS3'))
$ErrorActionPreference='Stop'
$root=Join-Path $PSScriptRoot '../build/cores'
$public=(Get-Content "$PSScriptRoot/release-key.txt" -Raw).Trim()
$key=[Security.Cryptography.CngKey]::Open('SodaBox.Windows.Arcade.Release')
$signer=[Security.Cryptography.ECDsaCng]::new($key)
if([Convert]::ToHexString($key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)) -cne $public){throw '签名密钥不匹配'}
$defs=Get-Content "$PSScriptRoot/sources.json" -Raw|ConvertFrom-Json -AsHashtable
foreach($id in $Platforms) {
    $dest=if($id -in 'PSP','PS3'){Join-Path $Output '游戏厅核心/win64'}else{Join-Path $PSScriptRoot 'embedded'}
    New-Item -ItemType Directory -Path $dest -Force |Out-Null
    $item=$defs[$id]
    if(!$item){throw "未知平台 $id"}
    $src="$root/$($item.folder)"
    if((git -C $src rev-parse HEAD) -ne $item.commit){throw "$id 源码版本不符"}
    $files=[ordered]@{'core.dll'="$root/$($item.dll)";'LICENSE.txt'="$src/$($item.license)"}
    if($id -in 'PSP','PS2'){
        $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        $crt=Get-ChildItem "$vs/VC/Redist/MSVC/*/x64/Microsoft.VC*.CRT" -Directory|Sort-Object FullName -Descending|Select-Object -First 1
        foreach($file in 'vcruntime140.dll','vcruntime140_1.dll','msvcp140.dll'){$files[$file]=Join-Path $crt.FullName $file}
    }
    if($id -eq 'PSP'){
        foreach($file in 'compat.ini','ppge_atlas.zim','ppge_atlas.meta','font_atlas.zim','font_atlas.meta','knownfuncs.ini'){$files["PPSSPP/$file"]="$src/assets/$file"}
        Get-ChildItem "$src/assets/flash0" -Recurse -File|Sort-Object FullName|ForEach-Object {
            $files["PPSSPP/"+[IO.Path]::GetRelativePath("$src/assets",$_.FullName).Replace('\','/')]=$_.FullName
        }
    }
    if($id -eq 'PS3'){
        Get-ChildItem "$root/ps3-runtime" -File|Sort-Object Name|ForEach-Object {$files[$_.Name]=$_.FullName}
    }
    if($id -in 'SFC','NDS'){$files['libwinpthread-1.dll']='C:/msys64/mingw64/bin/libwinpthread-1.dll'}
    $index="$id $($item.repo) $($item.commit)"+[Environment]::NewLine
    foreach($entry in $files.GetEnumerator()){$index+=$entry.Key+' '+(Get-FileHash -LiteralPath $entry.Value).Hash+[Environment]::NewLine}
    $hash=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([Text.Encoding]::UTF8.GetBytes($index))).Substring(0,16)
    $path=Join-Path $dest ($id.ToLowerInvariant()+'.sodacore')
    $header="SODA1 $id $hash"
    if(Test-Path $path){
        $old=[IO.File]::ReadAllBytes($path)
        if($old.Length -gt 64 -and [Text.Encoding]::ASCII.GetString($old,0,$header.Length) -ceq $header -and
            $signer.VerifyData($old,0,($old.Length-64),[byte[]]$old[-64..-1],[Security.Cryptography.HashAlgorithmName]::SHA256)){
            Write-Host "$id 未变化，沿用 $hash";continue
        }
    }
    $ms=[IO.MemoryStream]::new()
    $zip=[IO.Compression.ZipArchive]::new($ms,[IO.Compression.ZipArchiveMode]::Create,$true)
    foreach($entry in $files.GetEnumerator()){
        $file=$zip.CreateEntry($entry.Key,[IO.Compression.CompressionLevel]::Optimal)
        $file.LastWriteTime=[DateTimeOffset]::new(2000,1,1,0,0,0,[TimeSpan]::Zero)
        $stream=$file.Open()
        $inputFile=[IO.File]::OpenRead($entry.Value)
        try{$inputFile.CopyTo($stream)}finally{$inputFile.Dispose();$stream.Dispose()}
    }
    $stream=$zip.CreateEntry('SOURCE.txt').Open()
    $stream.Write([Text.Encoding]::UTF8.GetBytes($index))
    $stream.Dispose()
    $zip.Dispose()
    $container=[IO.MemoryStream]::new()
    $container.Write([Text.Encoding]::ASCII.GetBytes($header+[char]10))
    $ms.WriteTo($container)
    $ms.Dispose()
    $sig=$signer.SignData($container.ToArray(),[Security.Cryptography.HashAlgorithmName]::SHA256)
    $container.Write($sig)
    $tmp=Join-Path $env:TEMP ([guid]::NewGuid().ToString()+'.sodacore')
    try{
        [IO.File]::WriteAllBytes($tmp,$container.ToArray())
        Copy-Item -LiteralPath $tmp -Destination $path -Force
    }finally{$container.Dispose();if(Test-Path $tmp){Remove-Item -LiteralPath $tmp}}
    Write-Host "$id 已签名 $hash $path"
}
$signer.Dispose()
$key.Dispose()
