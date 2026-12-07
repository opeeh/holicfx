# Builds the HolicFX release archive from a finished build.
# Usage: build-package.ps1 -Version 0.9.0 [-Build <build folder>] [-Output <folder>]
# Result: <Output>\holicfx-<Version>-windows-x64-obs33.zip and a .sha256 file next to it.
param(
	[Parameter(Mandatory = $true)][string]$Version,
	[string]$Build,
	[string]$Output
)
$ErrorActionPreference = 'Stop'
# $PSScriptRoot can be empty in parameter default values on PowerShell 5.1, so the defaults are set here
if (-not $Build) { $Build = Join-Path $PSScriptRoot '..\build' }
if (-not $Output) { $Output = Join-Path $PSScriptRoot '..\build\package' }
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
$dll = Join-Path $Build 'dist\obs-plugins\64bit\holicfx.dll'
$data = Join-Path $Build 'dist\data\obs-plugins\holicfx'
if (-not (Test-Path $dll)) { throw "Missing $dll. Build the plugin first (see BUILDING.md)." }
$name = "holicfx-$Version-windows-x64-obs33"
$tmp = Join-Path $Output $name
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
New-Item -ItemType Directory -Force "$tmp\plugins\holicfx\bin\64bit" | Out-Null
$tmp = (Resolve-Path $tmp).Path   # no ".." in the path, otherwise the Substring below is wrong
Copy-Item $dll "$tmp\plugins\holicfx\bin\64bit\"
Copy-Item $data "$tmp\plugins\holicfx\data" -Recurse
Copy-Item "$PSScriptRoot\install.ps1", "$PSScriptRoot\uninstall.ps1", "$PSScriptRoot\install.bat", "$PSScriptRoot\uninstall.bat" $tmp
Copy-Item "$PSScriptRoot\README-PACKAGE.txt" "$tmp\README.txt"
Copy-Item "$repo\LICENSE", "$repo\NOTICE.md" $tmp
# SHA256 of every file except the checksum file itself
$sums = Get-ChildItem $tmp -Recurse -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | ForEach-Object {
	$rel = $_.FullName.Substring($tmp.Length + 1)
	'{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $rel
}
$sums | Set-Content "$tmp\SHA256SUMS.txt" -Encoding ASCII
$zip = Join-Path $Output "$name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path "$tmp\*" -DestinationPath $zip
$h = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
"$h  $name.zip" | Set-Content "$zip.sha256" -Encoding ASCII
"Zip: $zip`nSHA256: $h"

# Installer (.exe) with Inno Setup 6, if it is installed
$iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
	Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) {
	Write-Warning 'Inno Setup 6 not found (winget install JRSoftware.InnoSetup); the installer .exe was not built.'
} else {
	$out = (Resolve-Path $Output).Path
	& $iscc /Q "/DAppVersion=$Version" "/DStageDir=$tmp" "/DRepoDir=$($repo.Path)" "/DOutputDir=$out" "$PSScriptRoot\installer.iss"
	if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed with exit code $LASTEXITCODE." }
	$setup = Join-Path $out "$name-setup.exe"
	$hs = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
	"$hs  $name-setup.exe" | Set-Content "$setup.sha256" -Encoding ASCII
	"Setup: $setup`nSHA256: $hs"
}
