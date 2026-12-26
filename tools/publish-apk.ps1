#Requires -Version 7.0
<#
.SYNOPSIS
    签名并发布汽水盒子、汽水游戏厅的发布包。

.DESCRIPTION
    从 app 或 plugins 对应的 release 目录取未签名包，用 signing 目录中的正式
    签名材料签名，核对证书指纹后写入统一输出目录。构建输出保持未签名原样。

.PARAMETER App
    core 汽水盒子，gba 汽水游戏厅。

.PARAMETER Plugin
    仅用于游戏厅，签名单个平台插件。日常发布使用 android-gba/build.ps1 自动判断是否跳过。

.PARAMETER OutputDir
    统一输出目录，默认 E:\Soda。

.PARAMETER SigningDir
    签名材料所在目录，默认 E:\FOL\signing\android。
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('core', 'gba')][string]$App,
    [ValidateSet('nds','psp','ps2','nes','psx','sfc','ps3')][string]$Plugin,
    [string]$OutputDir = 'E:\Soda',
    [string]$SigningDir = 'E:\FOL\signing\android'
)
$ErrorActionPreference = 'Stop'

# 每个应用的包名、发布名、签名身份与固定的证书 SHA-256。
# 指纹与 signing 目录 README 及既有发布版本一致，不匹配时拒绝发布。
$apps = @{
    core = @{
        Name = '汽水盒子'; Package = 'com.jdjy.litebox'
        BuildDir = 'android-core/app/build/outputs/apk/release'
        Keystore = 'debug.keystore'; StoreType = 'JKS'; Alias = 'androiddebugkey'
        PasswordFile = $null; LiteralPassword = 'android'
        Fingerprint = 'fc61247a43000371fc7d4e5325136393d7e32857d28c93693ce94b04908df9fd'
    }
    gba = @{
        Name = '汽水游戏厅'; Package = 'com.jdjy.rapidgba'
        BuildDir = 'android-gba/app/build/outputs/apk/release'
        Keystore = 'RapidGBA.p12'; StoreType = 'PKCS12'; Alias = 'rapidgba'
        PasswordFile = 'RapidGBA.p12.password'; LiteralPassword = $null
        Fingerprint = 'ec6dd3f5a49e498e27c9a6343ea27347fda55d83e9e448fadb297e73124df226'
    }
}

$config = $apps[$App]
if ($Plugin) {
    if ($App -ne 'gba') { throw 'Only the arcade host can sign core packages' }
    $config.Name = '汽水游戏厅-' + $Plugin.ToUpperInvariant() + '核心'
    $config.Package = "com.jdjy.arcade.core.$Plugin"
    $config.BuildDir = "android-gba/plugins/build/outputs/apk/$Plugin/release"
}
$repo = Split-Path $PSScriptRoot -Parent

$signer = Join-Path $env:ANDROID_HOME 'build-tools/36.0.0/apksigner.bat'
if (!(Test-Path -LiteralPath $signer)) {
    $candidate = Get-ChildItem (Join-Path $env:ANDROID_HOME 'build-tools') -Directory |
        Sort-Object { [version]($_.Name -replace '[^0-9.]', '') } -Descending |
        Select-Object -First 1
    if (!$candidate) { throw "找不到 apksigner，请检查 ANDROID_HOME：$env:ANDROID_HOME" }
    $signer = Join-Path $candidate.FullName 'apksigner.bat'
}

$source = Join-Path $repo $config.BuildDir
$apk = Get-ChildItem $source -Filter '*.apk' -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -like '*release*' } | Select-Object -First 1
if (!$apk) { throw "未找到发布包，请先构建，目录：$source" }

$keystore = Join-Path $SigningDir $config.Keystore
if (!(Test-Path -LiteralPath $keystore)) { throw "缺少签名文件：$keystore" }

New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
$target = Join-Path $OutputDir ($config.Name + '.apk')
Copy-Item -LiteralPath $apk.FullName -Destination $target -Force

# apksigner 的 file: 前缀按行读取密钥库与密钥两个密码。仓库中的密码文件只有一行，
# 这里在临时目录生成双行副本，退出时连同明文一并删除。
$temp = $null
try {
    if ($config.PasswordFile) {
        $passwordFile = Join-Path $SigningDir $config.PasswordFile
        if (!(Test-Path -LiteralPath $passwordFile)) { throw "缺少密码文件：$passwordFile" }
        $secret = (Get-Content -LiteralPath $passwordFile -Raw).Trim()
        if (!$secret) { throw "密码文件为空：$passwordFile" }
        $temp = Join-Path ([IO.Path]::GetTempPath()) ("soda-" + [guid]::NewGuid().ToString('N') + '.pwd')
        [IO.File]::WriteAllText($temp, "$secret`n$secret`n")
        $passArgs = @('--ks-pass', "file:$temp", '--key-pass', "file:$temp")
    } else {
        $passArgs = @('--ks-pass', "pass:$($config.LiteralPassword)", '--key-pass', "pass:$($config.LiteralPassword)")
    }

    & $signer sign --ks $keystore --ks-type $config.StoreType --ks-key-alias $config.Alias `
        @passArgs --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true --v4-signing-enabled false $target 2>&1 |
        Where-Object { $_ -notmatch 'WARNING|警告' } | Out-Host
    if ($LASTEXITCODE) { throw "签名失败：$($config.Name)" }

    $certs = & $signer verify --print-certs $target 2>&1
    if ($LASTEXITCODE) { throw "签名校验失败：$($config.Name)" }
    $actual = (($certs | Select-String 'SHA-256 digest:').Line -split ':', 2)[1].Trim()
    if ($actual -ne $config.Fingerprint) {
        throw "证书指纹不符，已停止发布。`n期望：$($config.Fingerprint)`n实际：$actual"
    }

    # v4 未启用，apksigner 仍会留下未使用的 .idsig，删掉避免混淆。
    $idsig = "$target.idsig"
    if (Test-Path -LiteralPath $idsig) { Remove-Item -LiteralPath $idsig -Force }

    $version = (Get-Item -LiteralPath $target).Length
    Write-Output ("已发布 {0}（{1}，{2:N1} MB）到 {3}" -f
        (Split-Path $target -Leaf), $config.Package, ($version / 1MB), $OutputDir)
} finally {
    if ($temp -and (Test-Path -LiteralPath $temp)) { Remove-Item -LiteralPath $temp -Force }
    if ($secret) { $secret = $null }
}
