# SPDX-License-Identifier: MPL-2.0
# Local acceptance only. No document, screenshot or log is uploaded.
param([string]$EngineProgram,[string]$Pptx,[string]$ReportDir)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
$exe = Join-Path $PSScriptRoot 'dung-pptplaybacktest.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Extract the entire ppt-local-acceptance-runner ZIP first.' }
function Choose-Pptx {
    $picker = New-Object System.Windows.Forms.OpenFileDialog
    $picker.Title = 'Select the original 11-slide Tran Quoc Tuan PPTX'
    $picker.Filter = 'PowerPoint (*.pptx)|*.pptx'
    $picker.CheckFileExists = $true
    try {
        if ($picker.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $picker.FileName }
    } finally { $picker.Dispose() }
}
function Is-Engine([string]$Path) {
    return $Path -and (Test-Path -LiteralPath (Join-Path $Path 'mergedlo.dll')) -and
        (Test-Path -LiteralPath (Join-Path $Path '..\dung-engine-headless.txt'))
}
if (!$Pptx) { $Pptx = Choose-Pptx }
if (!$Pptx) { Write-Host 'Cancelled.'; exit 2 }
$file = (Resolve-Path -LiteralPath $Pptx).Path
if (!$EngineProgram) {
    $candidates = @($env:DUNG_LO_PROGRAM,
        (Join-Path $PSScriptRoot 'engine\program'),
        (Join-Path $PSScriptRoot '..\engine\program'),
        (Join-Path $env:ProgramFiles 'Dung Office\engine\program'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Dung Office\engine\program'))
    $EngineProgram = $candidates | Where-Object { Is-Engine $_ } | Select-Object -First 1
}
if (!(Is-Engine $EngineProgram)) {
    $picker = New-Object System.Windows.Forms.FolderBrowserDialog
    $picker.Description = 'Select the Dung Office Engine V2 program folder (mergedlo.dll)'
    try {
        if ($picker.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { $EngineProgram = $picker.SelectedPath }
    } finally { $picker.Dispose() }
}
if (!(Is-Engine $EngineProgram)) { throw 'Engine V2 not found. Select the headless engine/program folder from Dung Office.' }
$engine = (Resolve-Path -LiteralPath $EngineProgram).Path
if (!$ReportDir) { $ReportDir = Join-Path $PSScriptRoot ('local-report-' + (Get-Date -Format 'yyyyMMdd-HHmmss')) }
New-Item -ItemType Directory -Force $ReportDir | Out-Null
$out = (Resolve-Path -LiteralPath $ReportDir).Path
$before = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
$reference = '508315D8018266F8EC9028D30B4C2A67CE03BC1AD5FF6C13A2BC0AB40EB41B13'
if ($before -ne $reference) { Write-Warning 'Source hash differs from the reference; this run is not acceptance of the exact reference deck.' }
$env:QT_QPA_PLATFORM = 'offscreen'
$env:DUNG_REQUIRE_NATIVE_ENTRANCE = '1'
$stdout = Join-Path $out 'playback.log'
$stderr = Join-Path $out 'playback.err.log'
# Start-Process joins arguments; explicit quotes preserve paths with spaces.
$proc = Start-Process -FilePath $exe -ArgumentList @('--original', ('"' + $engine + '"'), ('"' + $file + '"'), ('"' + $out + '"')) -PassThru -NoNewWindow -RedirectStandardOutput $stdout -RedirectStandardError $stderr
$timedOut = !$proc.WaitForExit(600000)
if ($timedOut) { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue; $code=124 } else { $proc.Refresh(); $code=$proc.ExitCode }
$after = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
$passed = $code -eq 0 -and $before -eq $after -and
    [bool](Select-String -LiteralPath $stdout -SimpleMatch 'PASS both original and saved edited presentations play all Morph and entrances' -Quiet)
$fontReport = Join-Path $out 'font-preflight.json'
$fonts = $null
if (Test-Path -LiteralPath $fontReport) {
    $fonts = Get-Content -LiteralPath $fontReport -Raw | ConvertFrom-Json
}
$allFontsInstalled = $null -ne $fonts -and $fonts.allExplicitFontsInstalled -eq $true
if (!$allFontsInstalled) {
    Write-Warning 'Explicit font availability is incomplete. Check font-preflight.json and install licensed fonts before visual review.'
}
$report = [ordered]@{
    referenceMatch = ($before -eq $reference)
    sourceSha256 = $before
    sourceUnchanged = ($before -eq $after)
    exitCode = $code
    timeout = $timedOut
    playbackPassed = $passed
    allExplicitFontsInstalled = $allFontsInstalled
    missingExplicitFonts = if ($null -ne $fonts) { @($fonts.missingExplicitFonts) } else { @() }
    exactReferencePlaybackPassed = ($passed -and $before -eq $reference)
    exactReferenceAccepted = ($passed -and $before -eq $reference -and $allFontsInstalled)
    visualReviewStillRequired = $true
}
$report | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'acceptance.json') -Encoding UTF8
Get-Content -LiteralPath $stdout
$report | Format-List
Write-Host "Local report: $out"
if ($passed) { exit 0 } else { exit 1 }
