# SPDX-License-Identifier: MPL-2.0
# Installed updater supervisor. Never run a cached rollback installer.
[CmdletBinding()]
param(
  [Parameter(Mandatory=$true)][string]$InstallRoot,
  [Parameter(Mandatory=$true)][string]$Installer,
  [Parameter(Mandatory=$true)][string]$Sha256,
  [Parameter(Mandatory=$true)][string]$ExpectedVersion,
  [Parameter(Mandatory=$true)][int]$ParentPid,
  [Parameter(Mandatory=$true)][string]$RunDir
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function OrdinaryDirectory([string]$p) {
  $item = Get-Item -LiteralPath $p -Force
  if (-not $item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw "Unsafe directory: $p"
  }
  return $item.FullName
}
function OrdinaryFile([string]$p) {
  $item = Get-Item -LiteralPath $p -Force
  if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
    throw "Unsafe file: $p"
  }
  return $item.FullName
}
function AssertTree([string]$root) {
  $stack = [Collections.Generic.Stack[string]]::new()
  $stack.Push((OrdinaryDirectory $root))
  while ($stack.Count -gt 0) {
    foreach ($item in Get-ChildItem -LiteralPath ($stack.Pop()) -Force) {
      if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Reparse point: $($item.FullName)" }
      if ($item.PSIsContainer) { $stack.Push($item.FullName) }
    }
  }
}
function WriteState([string]$state,[string]$detail) {
  $record = @{ state=$state; detail=$detail; time=[DateTime]::UtcNow.ToString('o'); backup=$backup; install=$root; quarantine=$quarantine }
  $pending = Join-Path $run 'state.tmp'
  $record | ConvertTo-Json | Set-Content -LiteralPath $pending -Encoding UTF8
  Move-Item -LiteralPath $pending -Destination (Join-Path $run 'state.json') -Force
}
function WaitChild([string]$exe,[string[]]$arguments,[int]$timeout,[string]$working) {
  $p = Start-Process -FilePath $exe -ArgumentList $arguments -WorkingDirectory $working -PassThru
  if (-not $p.WaitForExit($timeout)) {
    # Only the health process may be terminated. An installer still writing
    # files is not safe to roll back until it has fully exited.
    if ($exe -eq $Installer) { $p.WaitForExit() }
    else { Stop-Process -Id $p.Id -Force; $p.WaitForExit(); throw 'Health check timed out' }
  }
  $p.Refresh()
  if ($null -eq $p.ExitCode -or $p.ExitCode -ne 0) { throw "Process failed: $exe ($($p.ExitCode))" }
}
$root = OrdinaryDirectory $InstallRoot
$run = OrdinaryDirectory $RunDir
$Installer = OrdinaryFile $Installer
$programs = OrdinaryDirectory (Split-Path -Parent $root)
$allowed = [IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'Programs\DungOffice')).TrimEnd('\')
if ($root.TrimEnd('\') -ine $allowed -or (Split-Path -Leaf $root) -ine 'DungOffice') { throw 'Only the standard per-user installation is supported' }
if ($Sha256 -notmatch '^[0-9a-fA-F]{64}$' -or $ExpectedVersion -notmatch '^[0-9]{1,9}\.[0-9]{1,9}\.[0-9]{1,9}(-[A-Za-z0-9]+(\.[A-Za-z0-9]+)*)?$') { throw 'Invalid update identity' }
if ((Split-Path -Leaf $Installer) -ine "DungOffice-Setup-$ExpectedVersion-x64.exe") { throw 'Installer version mismatch' }
$id = [Guid]::NewGuid().ToString('N')
$backup = Join-Path $programs "DungOffice-rollback-$id"
$quarantine = Join-Path $programs "DungOffice-failed-$id"
$registry = 'HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\{6C1E7B53-2F7B-4C4B-9C59-0D0A1B2C3D4E}_is1'
$regFile = Join-Path $run 'uninstall-before.reg'
$lock = $null
$snapshotReady = $false
$installationStarted = $false
$restart = $false
$failed = $false
try {
  $lock = [IO.File]::Open((Join-Path $programs 'DungOffice-update.lock'), 'OpenOrCreate','ReadWrite','None')
  WriteState 'waiting-for-exit' ''
  $parent = Get-Process -Id $ParentPid -ErrorAction SilentlyContinue
  if ($parent -and -not $parent.WaitForExit(60000)) { throw 'Previous application did not exit' }
  if ((Get-FileHash -LiteralPath $Installer -Algorithm SHA256).Hash -ine $Sha256) { throw 'Installer changed after approval' }
  $null = OrdinaryFile (Join-Path $root 'DungOffice.exe')
  AssertTree $root
  WriteState 'snapshotting' ''
  & reg.exe export $registry $regFile /y | Out-Null
  if ($LASTEXITCODE -ne 0) { throw 'Cannot preserve uninstall registration' }
  New-Item -ItemType Directory -Path $backup | Out-Null
  # Snapshot all ordinary files, including non-binary runtime data. No
  # user data directory outside the application tree is traversed.
  & robocopy.exe $root $backup /E /COPY:DAT /DCOPY:DAT /R:1 /W:1 /XJ /NP /NFL /NDL /NJH /NJS
  if ($LASTEXITCODE -ge 8) { throw 'Installation snapshot failed' }
  AssertTree $backup
  # Verify every source file, including runtime resources, before replacement.
  $sourceFiles = @(Get-ChildItem -LiteralPath $root -Recurse -File -Force)
  $backupFiles = @(Get-ChildItem -LiteralPath $backup -Recurse -File -Force)
  if ($sourceFiles.Count -ne $backupFiles.Count -or $sourceFiles.Count -eq 0) { throw 'Snapshot file count mismatch' }
  foreach ($item in $sourceFiles) {
    $rel = $item.FullName.Substring($root.Length).TrimStart('\')
    $copy = OrdinaryFile (Join-Path $backup $rel)
    if ((Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $copy -Algorithm SHA256).Hash) { throw "Snapshot verification failed: $rel" }
  }
  $snapshotReady = $true
  WriteState 'snapshot-ready' ''
  if ((Get-FileHash -LiteralPath $Installer -Algorithm SHA256).Hash -ine $Sha256) { throw 'Installer changed before execution' }
  $installationStarted = $true
  WriteState 'installing' ''
  WaitChild $Installer @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/NORESTARTAPPLICATIONS',('/DIR="' + $root + '"'),('/LOG="' + (Join-Path $run 'setup.log') + '"')) 900000 $run
  WriteState 'health-checking' ''
  $newExe = OrdinaryFile (Join-Path $root 'DungOffice.exe')
  WaitChild $newExe @('--update-health-check', $ExpectedVersion) 120000 $root
  WriteState 'committed' 'New application and document engine started successfully.'
  $restart = $true
} catch {
  $reason = $_.Exception.Message
  if (-not $lock) { throw 'Another update is already running; no files changed' }
  if ($snapshotReady -and $installationStarted) {
    try {
      WriteState 'rolling-back' $reason
      AssertTree $backup
      if (Test-Path -LiteralPath $root) {
        $null = OrdinaryDirectory $root
        # Quarantine rather than delete: preserve anything written by the failed setup.
        [IO.Directory]::Move($root,$quarantine)
      }
      try { [IO.Directory]::Move($backup,$root) }
      catch {
        if ((Test-Path -LiteralPath $quarantine) -and -not (Test-Path -LiteralPath $root)) {
          [IO.Directory]::Move($quarantine,$root)
        }
        throw
      }
      & reg.exe import $regFile | Out-Null
      if ($LASTEXITCODE -ne 0) { throw 'Old binaries restored, but uninstall registration needs repair' }
      WriteState 'rolled-back' $reason
      $restart = $true
    } catch {
      WriteState 'rollback-needs-repair' ($reason + '; ' + $_.Exception.Message)
      throw
    }
  } else {
    WriteState 'not-installed' $reason
    if (Test-Path -LiteralPath (Join-Path $root 'DungOffice.exe')) {
      $restart = $true
    }
  }
  $failed = $true
} finally {
  if ($lock) { $lock.Dispose() }
}
# Release the transaction lock BEFORE launching the application; ordinary
# application startup must refuse to use a partially replaced runtime.
if ($restart) { Start-Process -FilePath (OrdinaryFile (Join-Path $root 'DungOffice.exe')) -WorkingDirectory $root }
if ($failed) { exit 1 }
exit 0
