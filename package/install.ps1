# HolicFX installer for OBS Studio 33 (Windows x64).
# Usage (OBS must be closed): double-click install.bat, or run
#   powershell -ExecutionPolicy Bypass -File install.ps1
# Copies the plugin to C:\ProgramData\obs-studio\plugins\holicfx (the OBS 33 plugin layout, no "legacy location" warning).
# No administrator rights needed. Portable OBS does not read that folder: copy plugins\holicfx\bin\64bit\holicfx.dll
# to obs-plugins\64bit\ and plugins\holicfx\data\ to data\obs-plugins\holicfx\ by hand.
param([string]$Target = "$env:ProgramData\obs-studio\plugins\holicfx")
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'plugins\holicfx'
if (-not (Test-Path "$source\bin\64bit\holicfx.dll")) { throw "Missing $source\bin\64bit\holicfx.dll. Run this script from the extracted archive." }
if (Get-Process obs64 -ErrorAction SilentlyContinue) { throw 'OBS is running. Close it and run the installer again (OBS locks the plugin file).' }
# verify the checksums shipped in the archive
$sums = Join-Path $PSScriptRoot 'SHA256SUMS.txt'
if (Test-Path $sums) {
	foreach ($line in Get-Content $sums) {
		if ($line -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') {
			$file = Join-Path $PSScriptRoot $Matches[2]
			if ((Test-Path $file) -and ((Get-FileHash $file -Algorithm SHA256).Hash -ne $Matches[1].ToUpper())) { throw "SHA256 mismatch: $($Matches[2]). Download the archive again." }
		}
	}
	Write-Host 'SHA256 checksums: OK'
}
New-Item -ItemType Directory -Force $Target | Out-Null
Copy-Item "$source\*" $Target -Recurse -Force
Write-Host "Installed to $Target. Start OBS; the log should contain: [HolicFX] Loaded Version ..."
