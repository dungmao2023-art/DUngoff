# SPDX-License-Identifier: MPL-2.0
# Fail closed: unavailable scanner, stale signatures, scan error or detections
# are not a successful security check. Never exclude files or execute samples.
param(
    [Parameter(Mandatory=$true)][string[]]$Paths,
    [Parameter(Mandatory=$true)][string]$Report
)
$ErrorActionPreference = 'Stop'
$reportDir = Split-Path -Parent $Report
if ($reportDir) { New-Item -ItemType Directory -Force $reportDir | Out-Null }
function Log([string]$Message) {
    $Message | Tee-Object -FilePath $Report -Append | Write-Host
}
try {
    $status = Get-MpComputerStatus -ErrorAction Stop
    if (-not $status.AntivirusEnabled -or -not $status.AMServiceEnabled -or $status.AMRunningMode -ne 'Normal') {
        throw 'Microsoft Defender Antivirus is not in active normal mode; no clean result can be issued.'
    }
    # Windows hosted runners can fail a signature refresh transiently.
    # Retry only the official Defender refresh; never skip it or relax
    # the existing scanner-health/freshness checks after a failed attempt.
    $updated = $false
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        try {
            Log "Defender signature refresh attempt $attempt/3"
            Update-MpSignature -ErrorAction Stop
            $updated = $true
            break
        } catch {
            Log "Signature refresh attempt ${attempt} failed: $_"
            if ($attempt -eq 3) { throw }
            Start-Sleep -Seconds (10 * $attempt)
        }
    }
    if (-not $updated) { throw 'Defender signature refresh did not complete successfully.' }
    $status = Get-MpComputerStatus -ErrorAction Stop
    if (-not $status.AntivirusEnabled -or -not $status.AMServiceEnabled -or $status.AMRunningMode -ne 'Normal' -or $null -eq $status.AntivirusSignatureAge -or $status.AntivirusSignatureAge -gt 2 -or -not $status.AntivirusSignatureVersion) {
        throw 'Defender or current antivirus definitions could not be verified.'
    }
    Log ("Defender engine={0}, signatures={1}, age={2} days" -f $status.AMEngineVersion,$status.AntivirusSignatureVersion,$status.AntivirusSignatureAge)
    $exe = Get-ChildItem "$env:ProgramData\Microsoft\Windows Defender\Platform\*\MpCmdRun.exe" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $scanner = if ($exe) { $exe.FullName } else { "$env:ProgramFiles\Windows Defender\MpCmdRun.exe" }
    if (-not (Test-Path -LiteralPath $scanner -PathType Leaf)) { throw 'MpCmdRun.exe unavailable' }
    $started = Get-Date
    $failed = @()
    foreach ($path in $Paths) {
        try {
            $resolved = (Resolve-Path -LiteralPath $path -ErrorAction Stop).Path
            Log "Scanning: $resolved"
            if (Test-Path -LiteralPath $resolved -PathType Leaf) {
                Log ("SHA256: " + (Get-FileHash -LiteralPath $resolved -Algorithm SHA256).Hash)
            }
            $output = & $scanner -Scan -ScanType 3 -File $resolved -DisableRemediation 2>&1
            $code = $LASTEXITCODE
            foreach ($line in $output) { Log ([string]$line) }
            Log "MpCmdRun exit: $code"
            if ($code -ne 0) { throw "Defender returned $code" }
        } catch {
            $failed += "$path : $_"
            Log ("SCAN FAILED: " + $_)
        }
    }
    # Real-time detections may occur separately from the custom scan.
    $detections = @(Get-MpThreatDetection -ErrorAction Stop | Where-Object {
        $_.InitialDetectionTime -ge $started
    })
    if ($detections.Count) {
        $detections | ConvertTo-Json -Depth 5 | Add-Content -LiteralPath $Report
        throw "Defender recorded $($detections.Count) detection(s) during scan."
    }
    if ($failed.Count) { throw ($failed -join '; ') }
    Log 'PASS: Defender completed every requested scan with zero exit codes and no new recorded detections.'
} catch {
    Log "NOT CLEARED: $_"
    throw
}
