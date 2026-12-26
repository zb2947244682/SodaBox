param(
    [ValidateSet('Debug','Release')][string]$Variant='Debug',
    # 统一输出目录。Release 会签名后发布到此处，Debug 只构建。
    [string]$OutputDir='E:\Soda'
)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    & .\gradlew.bat :app:assemble$Variant :plugins:assemble$Variant
    if ($LASTEXITCODE) { throw 'Android build failed' }
    if ($Variant -eq 'Release') {
        & "$PSScriptRoot\..\tools\publish-apk.ps1" -App gba -OutputDir $OutputDir
        if ($LASTEXITCODE) { throw 'Android publish failed' }
        foreach ($id in 'nds','psp','ps2','nes','psx','sfc','ps3') {
            & "$PSScriptRoot\..\tools\publish-apk.ps1" -App gba -Plugin $id -OutputDir (Join-Path $OutputDir '游戏厅核心')
            if ($LASTEXITCODE) { throw "Plugin publish failed: $id" }
        }
    }
} finally { Pop-Location }
