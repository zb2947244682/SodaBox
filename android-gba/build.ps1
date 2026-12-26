param(
    [ValidateSet('Debug','Release')][string]$Variant='Debug',
    # 统一输出目录。Release 会签名后发布到此处，Debug 只构建。
    [string]$OutputDir='E:\Soda',
    [ValidateSet('Auto','App','Cores')][string]$Target='Auto',
    [ValidateSet('nds','psp','ps2','nes','psx','sfc','ps3')]
    [string[]]$Core=@('nds','psp','ps2','nes','psx','sfc','ps3'),
    [switch]$ForceCores
)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
# Skip even Gradle configuration for unchanged core-only builds.
function Get-CoreFingerprint([string]$Id) {
    $inputs = @('build.gradle.kts','settings.gradle.kts','gradle.properties','gradle',
        'plugins/build.gradle.kts','plugins/src/main',"plugins/src/$Id","plugins/src/$Variant")
    if ($Variant -eq 'Release') { $inputs += '../tools/publish-apk.ps1' }
    if ($Id -eq 'nds') {
        $inputs += @('ndscore/build.gradle.kts','ndscore/src',
            '../android-core/app/src/main/cpp/filters.c','../android-core/app/src/main/cpp/window_yuv.c')
    }
    $lines = foreach ($path in $inputs) {
        if (Test-Path -LiteralPath $path) {
            foreach ($file in (Get-ChildItem -LiteralPath $path -File -Recurse -Force | Sort-Object FullName)) {
                $file.FullName + '=' + (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
            }
        }
    }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($lines -join "`n"))) }
    finally { $sha.Dispose() }
}
try {
    $tasks = @()
    $pending = @()
    $publisher = "$PSScriptRoot\..\tools\publish-apk.ps1"
    $dest = Join-Path $OutputDir '游戏厅核心'
    if ($Target -ne 'Cores') { $tasks += ":app:assemble$Variant" }
    if ($Target -ne 'App') {
        $cache = "build/core-cache/$Variant"
        New-Item -ItemType Directory -Path $cache -Force | Out-Null
        foreach ($id in ($Core | ForEach-Object { $_.ToLowerInvariant() } | Sort-Object -Unique)) {
            $stamp = "$cache/$id.sha256"
            $apk = if ($Variant -eq 'Release') {
                Join-Path $dest ('汽水游戏厅-' + $id.ToUpperInvariant() + '核心.apk')
            } else { "plugins/build/outputs/apk/$id/debug/plugins-$id-debug.apk" }
            $fingerprint = Get-CoreFingerprint $id
            if (!$ForceCores -and (Test-Path -LiteralPath $stamp) -and (Test-Path -LiteralPath $apk -PathType Leaf)) {
                $hash = (Get-FileHash -LiteralPath $apk -Algorithm SHA256).Hash
                if ((Get-Content -LiteralPath $stamp -Raw).Trim() -eq "$fingerprint $hash") {
                    Write-Host "复用 $id 核心"
                    continue
                }
            }
            $flavor = $id.Substring(0,1).ToUpperInvariant() + $id.Substring(1)
            $tasks += ":plugins:assemble$flavor$Variant"
            $pending += [pscustomobject]@{ Id=$id; Apk=$apk; Stamp=$stamp; Fingerprint=$fingerprint }
        }
    }
    if ($tasks.Count) {
        & .\gradlew.bat @tasks
        if ($LASTEXITCODE) { throw 'Android build failed' }
    }
    if ($Variant -eq 'Release' -and $Target -ne 'Cores') {
        & $publisher -App gba -OutputDir $OutputDir
        if ($LASTEXITCODE) { throw 'Android publish failed' }
    }
    foreach ($item in $pending) {
        if ($Variant -eq 'Release') {
            & $publisher -App gba -Plugin $item.Id -OutputDir $dest
            if ($LASTEXITCODE) { throw "Plugin publish failed: $($item.Id)" }
        }
        $hash = (Get-FileHash -LiteralPath $item.Apk -Algorithm SHA256).Hash
        Set-Content -LiteralPath $item.Stamp -Value "$($item.Fingerprint) $hash" -Encoding ASCII
    }
} finally { Pop-Location }
