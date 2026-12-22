# Installs the package and uses it like a customer, without the build tree. Run it elevated on a machine where the
# package may be installed and removed.
#
#   packaging/test/smoke_windows.ps1 -Installer <package.exe> -Archive <package.zip> -Version <x.y.z>
param([Parameter(Mandatory)] [string]$Installer, [Parameter(Mandatory)] [string]$Archive,
      [Parameter(Mandatory)] [string]$Version)
$ErrorActionPreference = 'Stop'
$Installer = (Resolve-Path $Installer).Path
$Archive = (Resolve-Path $Archive).Path
$work = Join-Path $env:TEMP ("tachyon smoke " + [guid]::NewGuid().ToString('N').Substring(0, 8))  # a path with spaces
New-Item -ItemType Directory $work | Out-Null
Set-Location $work

function Step($text) { Write-Host "`n== $text" }
function Run([string]$exe, [string[]]$arguments) {
  & $exe @arguments
  if ($LASTEXITCODE -ne 0) { throw "$exe $arguments exited with $LASTEXITCODE" }
}
# The viewer is a GUI program: PowerShell does not wait for it on its own.
function RunViewer([string]$exe, [string]$arguments) {
  $p = Start-Process $exe -ArgumentList $arguments -PassThru -Wait
  if ($p.ExitCode -ne 0) { throw "$exe $arguments exited with $($p.ExitCode)" }
}
Step 'install'
$p = Start-Process $Installer -ArgumentList '/S' -PassThru -Wait
if ($p.ExitCode -ne 0) { throw "the installer exited with $($p.ExitCode)" }
$prefix = Join-Path $env:ProgramFiles 'Tachyon'
$bin = Join-Path $prefix 'bin'

Step 'a project builds against the SDK'  # needs a Visual Studio environment
$consumer = Join-Path $PSScriptRoot 'sdk_consumer'
Run 'cmake' @('-S', $consumer, '-B', 'sdk', '-G', 'Ninja', "-DCMAKE_PREFIX_PATH=$prefix\sdk", '-DCMAKE_BUILD_TYPE=Release')
Run 'cmake' @('--build', 'sdk')
Copy-Item "$prefix\sdk\bin\*.dll" sdk
foreach ($kind in 'static', 'shared') {
  $env:TACHYON_SIDECAR = "$work\$kind.tachyon-inst"
  Run ".\sdk\consumer_$kind.exe" @()
  if (-not (Test-Path $env:TACHYON_SIDECAR)) { throw "the $kind SDK recorded nothing" }
}
Remove-Item Env:TACHYON_SIDECAR

# From here on without the directories of Visual Studio, so that a missing runtime DLL shows.
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"

Step "programs start and have version $Version"
foreach ($name in 'agent', 'cli', 'report') {
  $text = (& "$bin\tachyon-$name.exe" --version) -join "`n"
  Write-Host $text
  if ($text -notmatch [regex]::Escape(" $Version ")) { throw "tachyon-$name has another version" }
}
foreach ($name in 'agent', 'cli', 'report', 'viewer') {
  $info = (Get-Item "$bin\tachyon-$name.exe").VersionInfo
  if ($info.FileVersion -ne $Version) { throw "version resource of tachyon-$name : $($info.FileVersion)" }
}
foreach ($file in 'bin\msdia140.dll', 'bin\vcruntime140.dll', 'docs\index.html', 'THIRD_PARTY_NOTICES.txt') {
  if (-not (Test-Path "$prefix\$file")) { throw "$file is missing" }
}

Step 'the sample opens'
RunViewer "$bin\tachyon-viewer.exe" "--selftest `"$prefix\samples\frame-hitch.tachyon`""
Run "$bin\tachyon-report.exe" @("$prefix\samples\frame-hitch.tachyon", '--out', 'sample.md')
$open = (Get-ItemProperty 'HKLM:\Software\Classes\Tachyon.Trace\shell\open\command').'(default)'
if ($open -notlike "*tachyon-viewer.exe*") { throw "file association: $open" }

Step 'capture'
$agent = Start-Process "$bin\tachyon-agent.exe" -PassThru -NoNewWindow -RedirectStandardError agent.log
try {
  Run "$bin\tachyon-cli.exe" @('capture', '--launch', "$bin\tachyon-testbed.exe", '--args', '--scenario spin --duration 3',
    '--duration', '10', '--connect-timeout-ms', '15000', '--out', 'spin.tachyon')
} catch {
  Get-Content agent.log
  throw
} finally {
  Stop-Process $agent
}
Run "$bin\tachyon-report.exe" @('spin.tachyon', '--out', 'spin.md')
if (-not (Select-String -Path spin.md -Pattern 'hot_a' -Quiet)) { throw 'hot_a is missing in the report (symbols?)' }
if (Test-Path *.etl) { throw 'the raw .etl was left behind' }

Step 'the archive runs without installation'
Expand-Archive $Archive -DestinationPath archive
$dir = (Get-ChildItem archive -Directory)[0].FullName
RunViewer "$dir\bin\tachyon-viewer.exe" "--selftest `"$dir\samples\frame-hitch.tachyon`""

Step 'uninstall'
Start-Process "$prefix\Uninstall.exe" -ArgumentList '/S' -Wait
for ($i = 0; $i -lt 60 -and (Test-Path "$bin\tachyon-viewer.exe"); $i++) { Start-Sleep -Milliseconds 500 }
if (Test-Path "$bin\tachyon-viewer.exe") { throw 'the uninstaller left the programs behind' }
if (Test-Path 'HKLM:\Software\Classes\Tachyon.Trace') { throw 'the uninstaller left the file type behind' }
Write-Host "`nsmoke test passed"
