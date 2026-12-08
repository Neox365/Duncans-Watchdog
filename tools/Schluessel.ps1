# Erzeugt einmalig den Signaturschluessel fuer Updates (ECDSA P-256).
# Der private Schluessel liegt AUSSERHALB des Repositorys und darf nie weitergegeben werden.
$ErrorActionPreference = 'Stop'
$ordner = Join-Path $env:USERPROFILE 'DuncansWatchdog-Signing'
$privat = Join-Path $ordner 'signing_private.blob'

if (Test-Path $privat) {
    $key = [Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($privat), [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
    Write-Host 'Schluessel existiert bereits.'
} else {
    New-Item -ItemType Directory -Force $ordner | Out-Null
    $p = New-Object Security.Cryptography.CngKeyCreationParameters
    $p.ExportPolicy = [Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
    $key = [Security.Cryptography.CngKey]::Create([Security.Cryptography.CngAlgorithm]::ECDsaP256, [NullString]::Value, $p)
    [IO.File]::WriteAllBytes($privat, $key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob))
    Write-Host "Neuer Schluessel: $privat  (bitte auf einem USB-Stick sichern)"
}

# Oeffentlichen Teil als C++-Header in das Programm uebernehmen
$pub = $key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
$hex = ($pub | ForEach-Object { '0x{0:X2}' -f $_ }) -join ', '
$header = "// UpdateSchluessel.h - oeffentlicher Teil des Update-Signaturschluessels (erzeugt von tools/Schluessel.ps1)`r`n#pragma once`r`n`r`nnamespace wd {`r`ninline constexpr unsigned char kUpdateSchluessel[] = { $hex };`r`n} // namespace wd`r`n"
[IO.File]::WriteAllText((Join-Path $PSScriptRoot '..\src\UpdateSchluessel.h'), $header)
