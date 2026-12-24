Push-Location $PSScriptRoot
try {
    & ../build.cmd nds
    if ($LASTEXITCODE) { throw 'NDS build failed' }
} finally { Pop-Location }
