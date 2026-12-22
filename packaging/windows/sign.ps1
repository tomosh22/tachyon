# Signs files with the command line in $env:SIGN (repository variable TACHYON_SIGN_COMMAND) and checks the result.
# Example of the variable: signtool sign /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 /n "Your Company"
param([Parameter(Mandatory, ValueFromRemainingArguments)] [string[]]$Files)
$ErrorActionPreference = 'Stop'
$paths = Get-Item $Files | ForEach-Object { '"' + $_.FullName + '"' }
Invoke-Expression "$env:SIGN $($paths -join ' ')"
if ($LASTEXITCODE -ne 0) { throw "signing failed with exit code $LASTEXITCODE" }
Get-Item $Files | ForEach-Object {
  $signature = Get-AuthenticodeSignature $_.FullName
  if ($signature.Status -ne 'Valid') { throw "$($_.Name): $($signature.Status) $($signature.StatusMessage)" }
}
