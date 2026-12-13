# Signe streamm.aaxplugin avec PACE wraptool (Windows), iLok branche.
# Prerequis : compte developpeur AAX (Avid) + acces aux outils PACE Eden (wraptool installe),
# identifiant de compte PACE et GUID de signature fournis par PACE.
# Usage : .\sign-aax.ps1 -Account "<compte PACE>" -WCGUID "<GUID wrap config>" -Plugin "C:\Program Files\Common Files\Avid\Audio\Plug-Ins\streamm.aaxplugin"
param(
  [Parameter(Mandatory=$true)][string]$Account,
  [Parameter(Mandatory=$true)][string]$WCGUID,
  [string]$Plugin = "$env:CommonProgramFiles\Avid\Audio\Plug-Ins\streamm.aaxplugin",
  [string]$Wraptool = "C:\Program Files (x86)\PACEAntiPiracy\Eden\Fusion\Versions\5\wraptool.exe"
)
if (-not (Test-Path $Wraptool)) { Write-Error "wraptool introuvable ($Wraptool) : installer PACE Eden"; exit 1 }
$dll = Join-Path $Plugin "Contents\x64\streamm.aaxplugin"
& $Wraptool sign --verbose --account $Account --wcguid $WCGUID --in $dll --out $dll
if ($LASTEXITCODE -ne 0) { Write-Error "signature echouee ($LASTEXITCODE)"; exit $LASTEXITCODE }
& $Wraptool verify --verbose --in $dll
