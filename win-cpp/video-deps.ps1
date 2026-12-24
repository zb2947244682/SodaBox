$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$target = Join-Path $PSScriptRoot 'build\SodaFFmpeg.exe'
$hash = '3256173F3F8BFFD7DF12227C68ADF68025EDB1832273A9530688A7BB1ED8EDEC'
[IO.Directory]::CreateDirectory((Split-Path $target)) | Out-Null
function Get-EncoderHash {
    $sha=[Security.Cryptography.SHA256]::Create()
    $file=[IO.File]::OpenRead($target)
    try { [BitConverter]::ToString($sha.ComputeHash($file)).Replace('-','') }
    finally { $file.Dispose();$sha.Dispose() }
}
if (!(Test-Path $target) -or (Get-EncoderHash) -ne $hash) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $wheel = [IO.Path]::GetTempFileName()
    try {
        Invoke-WebRequest -UseBasicParsing -Uri 'https://files.pythonhosted.org/packages/d9/07/73b19acba7237928a8199c5526d9370b842bf51db457c4cbe835d7d2b9cd/imageio_ffmpeg-0.8.2-py3-none-win_amd64.whl' -OutFile $wheel
        $zip = [IO.Compression.ZipFile]::OpenRead($wheel)
        try {
            $bin = $zip.GetEntry('imageio_ffmpeg/binaries/ffmpeg-win-x86_64-v9.0.2.exe')
            [IO.Compression.ZipFileExtensions]::ExtractToFile($bin,$target,$true)
        } finally { $zip.Dispose() }
    } finally { Remove-Item -LiteralPath $wheel }
    if ((Get-EncoderHash) -ne $hash) { throw 'FFmpeg checksum mismatch' }
}
Copy-Item FFmpeg-GPLv3.txt,FFmpeg-Notice.txt -Destination build
