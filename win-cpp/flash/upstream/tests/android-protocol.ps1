$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
$studio = Join-Path $env:ProgramFiles 'Android\Android Studio'
$env:JAVA_HOME = Join-Path $studio 'jbr'
$kotlinc = Join-Path $studio 'plugins\Kotlin\kotlinc\bin\kotlinc.bat'
$protocol = '..\android\app\src\main\java\com\jdjy\flashcast\core\Protocol.kt'
& $kotlinc $protocol tests\ProtocolCheck.kt -include-runtime -d build\protocol.jar
if ($LASTEXITCODE) {throw 'Kotlin compile failed'}
& .\build\checks.exe --write
if ($LASTEXITCODE) {throw 'Cannot write fixtures'}
& "$env:JAVA_HOME\bin\java.exe" -jar build\protocol.jar build\win-packets.txt build\android-packets.txt
if ($LASTEXITCODE) {throw 'Windows to Android failed'}
& .\build\checks.exe --read
if ($LASTEXITCODE) {throw 'Android to Windows failed'}
