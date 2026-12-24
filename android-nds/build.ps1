param(
    [ValidateSet('Debug','Release')][string]$Variant='Debug',
    # 统一输出目录。Release 会签名后发布到此处，Debug 只构建。
    [string]$OutputDir='E:\Soda'
)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../android-core"
try {
    & .\gradlew.bat :soda:assemble$Variant
    if ($LASTEXITCODE) { throw 'Android build failed' }
    if ($Variant -eq 'Release') {
        & "$PSScriptRoot\..\tools\publish-apk.ps1" -App nds -OutputDir $OutputDir
        if ($LASTEXITCODE) { throw 'Android publish failed' }
    }
} finally { Pop-Location }
