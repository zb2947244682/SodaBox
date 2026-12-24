param([ValidateSet('Debug','Release')][string]$Variant='Debug')
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    & .\gradlew.bat :app:assemble$Variant
    if ($LASTEXITCODE) { throw 'Android build failed' }
} finally { Pop-Location }
