# HolicFX - instalator dla OBS Studio 33 (Windows x64).
# Uzycie (PowerShell, OBS ma byc zamkniety):
#   powershell -ExecutionPolicy Bypass -File instaluj.ps1
# Kopiuje wtyczke do C:\ProgramData\obs-studio\plugins\holicfx (nowy uklad wtyczek OBS 33, bez ostrzezenia o starym miejscu).
# Nie wymaga uprawnien administratora. Wersja portable OBS tego katalogu nie czyta: skopiuj recznie
# plugins\holicfx\bin\64bit\holicfx.dll do obs-plugins\64bit\ i plugins\holicfx\data\ do data\obs-plugins\holicfx\.
param([string]$Cel = "$env:ProgramData\obs-studio\plugins\holicfx")
$ErrorActionPreference = 'Stop'
$zrodlo = Join-Path $PSScriptRoot 'plugins\holicfx'
if (-not (Test-Path "$zrodlo\bin\64bit\holicfx.dll")) { throw "Brak $zrodlo\bin\64bit\holicfx.dll - uruchom skrypt z rozpakowanego archiwum." }
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS dziala - zamknij go i uruchom skrypt ponownie (dll jest zablokowana, gdy OBS dziala).' }
# sumy kontrolne z archiwum
$sumy = Join-Path $PSScriptRoot 'SHA256SUMS.txt'
if (Test-Path $sumy) {
	foreach ($l in Get-Content $sumy) {
		if ($l -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') {
			$plik = Join-Path $PSScriptRoot $Matches[2]
			if ((Test-Path $plik) -and ((Get-FileHash $plik -Algorithm SHA256).Hash -ne $Matches[1].ToUpper())) { throw "Suma SHA256 sie nie zgadza: $($Matches[2])" }
		}
	}
	Write-Host 'Sumy SHA256: OK'
}
New-Item -ItemType Directory -Force $Cel | Out-Null
Copy-Item "$zrodlo\*" $Cel -Recurse -Force
Write-Host "Zainstalowano w $Cel. Uruchom OBS; w logu powinna byc linia: [HolicFX] Loaded Version ..."
