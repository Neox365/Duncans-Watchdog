# Baut Duncan's Watchdog mit CMake und der neuesten Visual-Studio-Installation.
# Aufruf:  .\build.ps1            (Release)
#          .\build.ps1 -Config Debug
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release'
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $cmake = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio\*\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
}
if (-not $cmake) { throw 'CMake wurde nicht gefunden (weder im PATH noch in Visual Studio).' }

& $cmake -S $root -B "$root\build" -A x64
if ($LASTEXITCODE -ne 0) { throw 'CMake-Konfiguration fehlgeschlagen.' }

& $cmake --build "$root\build" --config $Config --parallel
if ($LASTEXITCODE -ne 0) { throw 'Build fehlgeschlagen.' }

Write-Host "Fertig: $root\bin\$Config\DuncansWatchdog.exe" -ForegroundColor Green
