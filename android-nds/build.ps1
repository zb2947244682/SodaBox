param([ValidateSet('Debug','Release')][string]$Variant='Debug')
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot/../android-core"
try {
    & .\gradlew.bat :soda:assemble$Variant
    if ($LASTEXITCODE) { throw 'Android build failed' }
} finally { Pop-Location }
