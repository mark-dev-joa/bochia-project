# Puts the models the programs use into the one folder they share (design/release-layout/DESIGN.md):
# <release>/models/boccia for the detectors trained on this project, <release>/models/efficientsam for the labeler's SAM.
# A file that is not on this PC is left out with a warning that says where it comes from; the others are copied.
# -Require names the files the caller cannot do without: if one of them is missing the script stops before it copies anything.
# Usage: powershell -File tools/collect_models.ps1 [-Release <folder>] [-Require <name>[,<name>...]]   (default bin/release)
#   <name> is relative to models/, such as boccia/yolo26n-20261012-1280x960-u8.onnx or efficientsam/efficientsam_ti_encoder.onnx
[CmdletBinding(PositionalBinding = $false)]   # -Require a b must fail, not take b as -Release
param([string]$Release = '', [string[]]$Require = @())
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Release) { $Release = Join-Path $root 'bin/release' }
$models = Join-Path $Release 'models'
# Every file the programs may use: where it is in the repository, where it goes below models/, and where a missing one comes from.
$files = New-Object System.Collections.Generic.List[object]
function Add-Model([string]$repositoryPath, [string]$below, [string]$origin) {
    $source = [System.IO.Path]::GetFullPath((Join-Path $root $repositoryPath))
    $files.Add([pscustomobject]@{ Source = $source; To = $below; Origin = $origin; Exists = (Test-Path -LiteralPath $source -PathType Leaf) })
}
foreach ($name in 'yolo26n-20261127-1280x960-u8.onnx', 'yolo26n-20261103-1280x960-u8.onnx', 'yolo26n-20261027-1280x960-u8.onnx', 'yolo26n-20261012-1280x960-u8.onnx', 'yolo26n-20261012-roi320-u8.onnx', 'yolo26n-20261012-roi640-u8.onnx', 'yolo26n-20261009-u8.onnx', 'yolo26s-20261009-u8.onnx') {
    Add-Model "data/models/boccia/$name" "boccia/$name" "A YOLO model comes from training (data/models/boccia/$name)."
}
Add-Model 'assets/licenses/Ultralytics-AGPL-3.0.txt' 'boccia/LICENSE-Ultralytics-AGPL-3.0.txt' 'The license is in git (assets/licenses/Ultralytics-AGPL-3.0.txt); restore it from the repository.'
foreach ($name in 'efficientsam_ti_encoder.onnx', 'efficientsam_ti_decoder.onnx', 'LICENSE-EfficientSAM.txt', 'provenance.json') {
    Add-Model "data/models/efficientsam/$name" "efficientsam/$name" 'The SAM files, their license and provenance come from python tools/setup_labeler_assist.py.'
}
# powershell -File passes "-Require a,b" as the one string "a,b", so split on commas here.
$Require = @($Require | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().Replace('\', '/') } | Where-Object { $_ })
foreach ($name in $Require) {
    if ($files.To -notcontains $name) { throw "Unknown model in -Require: $name. Names are relative to models/, such as boccia/yolo26n-20261012-1280x960-u8.onnx." }
}
$missing = @($files | Where-Object { -not $_.Exists })
$cannotDoWithout = @($missing | Where-Object { $Require -contains $_.To })
if ($cannotDoWithout.Count) { throw (($cannotDoWithout | ForEach-Object { "Model file missing: $($_.Source). $($_.Origin)" }) -join [Environment]::NewLine) }
foreach ($file in $missing) { Write-Warning "Model file missing, not copied: $($file.Source). $($file.Origin)" }
foreach ($file in @($files | Where-Object { $_.Exists })) {
    $source = Get-Item -LiteralPath $file.Source
    $destination = Join-Path $models $file.To
    $existing = Get-Item -LiteralPath $destination -ErrorAction SilentlyContinue
    if ($existing -and $existing.Length -eq $source.Length -and $existing.LastWriteTime -eq $source.LastWriteTime) { continue }
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    Copy-Item -LiteralPath $source.FullName -Destination $destination -Force
    Write-Host "copied models/$($file.To)"
}
