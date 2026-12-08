# Baut und signiert ein Release. Ergebnis in release\: DuncansWatchdog.exe und DuncansWatchdog.exe.sig
# Die Version steht in CMakeLists.txt, src\resource.rc, src\app.manifest und src\Common.h.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$privat = Join-Path $env:USERPROFILE 'DuncansWatchdog-Signing\signing_private.blob'
if (-not (Test-Path $privat)) { throw 'Signaturschluessel fehlt (tools\Schluessel.ps1).' }

Remove-Item "$root\release", "$root\bin\Release\DuncansWatchdog.exe" -Recurse -Force -ErrorAction SilentlyContinue
& "$root\build.ps1"
if (-not (Test-Path "$root\bin\Release\DuncansWatchdog.exe")) { throw 'Build fehlgeschlagen.' }
New-Item -ItemType Directory -Force "$root\release" | Out-Null
$exe = "$root\release\DuncansWatchdog.exe"
Copy-Item "$root\bin\Release\DuncansWatchdog.exe" $exe

$key = [Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($privat), [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
$ecdsa = New-Object Security.Cryptography.ECDsaCng $key
$ecdsa.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
$daten = [IO.File]::ReadAllBytes($exe)
$sig = $ecdsa.SignData($daten)
if (-not $ecdsa.VerifyData($daten, $sig)) { throw 'Signaturpruefung fehlgeschlagen.' }
[IO.File]::WriteAllBytes("$exe.sig", $sig)
Write-Host "Release bereit: $exe (Version $((Get-Item $exe).VersionInfo.ProductVersion))"
