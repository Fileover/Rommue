# Builds dist\rommue.exe (window) and dist\rommue-cli.exe. Needs Blood 0.0.25, see README.md.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

if (-not (Get-Command blood -ErrorAction SilentlyContinue)) {
    throw 'Blood was not found on PATH. See README.md.'
}
New-Item -ItemType Directory -Force dist | Out-Null

foreach ($target in @{ Module = 'gui.main'; Exe = 'rommue.exe' }, @{ Module = 'romcli.main'; Exe = 'rommue-cli.exe' }) {
    blood build $target.Module -o "dist\$($target.Exe)"
    if ($LASTEXITCODE -ne 0) { throw "Build failed: $($target.Module)" }
}
& "$PSScriptRoot\.github\scripts\embed-icon.ps1" -Exe 'dist\rommue.exe' -Icon 'assets\icon-01-512.ico'
Write-Host 'Done: dist\rommue.exe and dist\rommue-cli.exe'
