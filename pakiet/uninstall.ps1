# HolicFX - odinstalowanie (OBS ma byc zamkniety). Usuwa katalog wtyczki; ustawienia scen zostaja w OBS.
param([string]$Cel = "$env:ProgramData\obs-studio\plugins\holicfx")
$ErrorActionPreference = 'Stop'
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS dziala - zamknij go i uruchom skrypt ponownie.' }
if (Test-Path $Cel) { Remove-Item $Cel -Recurse -Force; Write-Host "Usunieto $Cel" } else { Write-Host "Nie znaleziono $Cel" }
