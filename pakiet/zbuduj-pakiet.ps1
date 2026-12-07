# Sklada archiwum wydania HolicFX z gotowego builda.
# Uzycie: zbuduj-pakiet.ps1 -Wersja 0.9.0 [-Build <katalog build>] [-Wyjscie <katalog>]
# Wynik: <Wyjscie>\holicfx-<Wersja>-windows-x64-obs33.zip oraz plik .sha256 obok niego.
param(
	[Parameter(Mandatory = $true)][string]$Wersja,
	[string]$Build,
	[string]$Wyjscie
)
$ErrorActionPreference = 'Stop'
# $PSScriptRoot bywa pusty w wartosciach domyslnych parametrow (PS 5.1), wiec domyslne liczymy tutaj
if (-not $Build) { $Build = Join-Path $PSScriptRoot '..\build' }
if (-not $Wyjscie) { $Wyjscie = Join-Path $PSScriptRoot '..\build\pakiet' }
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')
$dll = Join-Path $Build 'dist\obs-plugins\64bit\holicfx.dll'
$dane = Join-Path $Build 'dist\data\obs-plugins\holicfx'
if (-not (Test-Path $dll)) { throw "Brak $dll - najpierw zbuduj wtyczke (BUILDING.md)." }
$nazwa = "holicfx-$Wersja-windows-x64-obs33"
$tmp = Join-Path $Wyjscie $nazwa
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
New-Item -ItemType Directory -Force "$tmp\plugins\holicfx\bin\64bit" | Out-Null
$tmp = (Resolve-Path $tmp).Path   # bez ".." w sciezce, inaczej Substring ponizej liczy zle
Copy-Item $dll "$tmp\plugins\holicfx\bin\64bit\"
Copy-Item $dane "$tmp\plugins\holicfx\data" -Recurse
Copy-Item "$PSScriptRoot\install.ps1", "$PSScriptRoot\uninstall.ps1", "$PSScriptRoot\install.bat", "$PSScriptRoot\uninstall.bat" $tmp
Copy-Item "$PSScriptRoot\README-PACKAGE.txt" "$tmp\README.txt"
Copy-Item "$repo\LICENSE", "$repo\NOTICE.md" $tmp
# sumy SHA256 wszystkich plikow poza samym plikiem sum
$sumy = Get-ChildItem $tmp -Recurse -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | ForEach-Object {
	$rel = $_.FullName.Substring($tmp.Length + 1)
	'{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $rel
}
$sumy | Set-Content "$tmp\SHA256SUMS.txt" -Encoding ASCII
$zip = Join-Path $Wyjscie "$nazwa.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path "$tmp\*" -DestinationPath $zip
$h = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
"$h  $nazwa.zip" | Set-Content "$zip.sha256" -Encoding ASCII
"Zip: $zip`nSHA256: $h"
