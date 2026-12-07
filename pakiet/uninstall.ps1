# HolicFX uninstaller (OBS must be closed). Removes the plugin folder; your scenes stay in OBS.
param([string]$Target = "$env:ProgramData\obs-studio\plugins\holicfx")
$ErrorActionPreference = 'Stop'
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS is running. Close it and run the uninstaller again.' }
if (Test-Path $Target) { Remove-Item $Target -Recurse -Force; Write-Host "Removed $Target" } else { Write-Host "Not found: $Target" }
