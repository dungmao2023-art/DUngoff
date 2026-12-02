# SPDX-License-Identifier: MPL-2.0
# Disposable Windows CI only. No actual Office installation or user files.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
if ($env:GITHUB_ACTIONS -ne 'true') { throw 'This destructive fixture is restricted to a disposable CI runner' }
$registry='HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{6C1E7B53-2F7B-4C4B-9C59-0D0A1B2C3D4E}_is1'
if (Test-Path -LiteralPath $registry) { throw 'Existing installation registration; refusing test' }
$root=Join-Path $env:RUNNER_TEMP ('rollback-fixture-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$originalLocal=$env:LOCALAPPDATA
$env:LOCALAPPDATA=$root
$programs=Join-Path $root 'Programs'
$install=Join-Path $programs 'DungOffice'
$compiler=Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if(-not (Test-Path $compiler)){throw 'Missing .NET Framework C# compiler'}
$supervisor=(Resolve-Path "$PSScriptRoot/../../scripts/update-transaction.ps1").Path
$fixture=Join-Path $root 'fixture.cs'
@'
using System;
using System.IO;
using Microsoft.Win32;
class Fixture {
  static int Main(string[] args) {
    string exe=System.Reflection.Assembly.GetExecutingAssembly().Location;
    string root=Path.Combine(Environment.GetEnvironmentVariable("LOCALAPPDATA"),"Programs","DungOffice");
    if(Path.GetFileName(exe).StartsWith("DungOffice-Setup-",StringComparison.OrdinalIgnoreCase)) {
      File.Copy(Path.Combine(Path.GetDirectoryName(exe),"replacement.exe"),Path.Combine(root,"DungOffice.exe"),true);
      File.WriteAllText(Path.Combine(root,"new-only.txt"),"new");
      using(var key=Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\{6C1E7B53-2F7B-4C4B-9C59-0D0A1B2C3D4E}_is1",true))
        key.SetValue("DisplayVersion","9.9.9");
      return Environment.GetEnvironmentVariable("FIXTURE_INSTALL_FAIL")=="1"?9:0;
    }
    if(args.Length==2 && args[0]=="--update-health-check")
      return Environment.GetEnvironmentVariable("FIXTURE_HEALTH_FAIL")=="1"?17:0;
    return 0;
  }
}
'@ | Set-Content -LiteralPath $fixture -Encoding UTF8
$setup=Join-Path $root 'DungOffice-Setup-9.9.9-x64.exe'
$replacement=Join-Path $root 'replacement.exe'
$old=Join-Path $root 'original.exe'
try {
  foreach($exe in @($setup,$replacement,$old)){
    & $compiler /nologo /target:exe "/out:$exe" $fixture
    if($LASTEXITCODE){throw 'Fixture compilation failed'}
  }
  $oldHash=(Get-FileHash -LiteralPath $old).Hash
  $hash=(Get-FileHash -LiteralPath $setup).Hash
  New-Item -Path $registry -Force | Out-Null
  foreach($scenario in @('installer-failure','health-failure','success')){
    if(Test-Path -LiteralPath $install){Remove-Item -LiteralPath $install -Recurse -Force}
    New-Item -ItemType Directory -Path $install -Force | Out-Null
    Copy-Item -LiteralPath $old -Destination (Join-Path $install 'DungOffice.exe')
    Set-Content -LiteralPath (Join-Path $install 'old-only.txt') -Value 'original'
    Set-ItemProperty -LiteralPath $registry -Name DisplayVersion -Value '1.0.0'
    $env:FIXTURE_INSTALL_FAIL=if($scenario -eq 'installer-failure'){'1'}else{'0'}
    $env:FIXTURE_HEALTH_FAIL=if($scenario -eq 'health-failure'){'1'}else{'0'}
    $run=Join-Path $root $scenario
    New-Item -ItemType Directory -Path $run | Out-Null
    & pwsh -NoProfile -NonInteractive -File $supervisor -InstallRoot $install -Installer $setup -Sha256 $hash -ExpectedVersion '9.9.9' -ParentPid 2147483647 -RunDir $run
    $exitCode=$LASTEXITCODE
    $record=Get-Content -LiteralPath (Join-Path $run 'state.json') -Raw | ConvertFrom-Json
    if($scenario -eq 'success'){
      if($exitCode -ne 0 -or $record.state -ne 'committed' -or -not (Test-Path (Join-Path $install 'new-only.txt'))){throw 'Successful update not committed'}
    }else{
      if($exitCode -eq 0 -or $record.state -ne 'rolled-back'){throw "Expected rollback: $scenario"}
      if((Get-FileHash -LiteralPath (Join-Path $install 'DungOffice.exe')).Hash -ne $oldHash){throw 'Original executable not restored'}
      if((Get-ItemProperty -LiteralPath $registry).DisplayVersion -ne '1.0.0'){throw 'Old registry version not restored'}
      if(-not (Test-Path (Join-Path $install 'old-only.txt')) -or (Test-Path (Join-Path $install 'new-only.txt'))){throw 'Old tree not restored exactly'}
      if(-not (Test-Path (Join-Path $record.quarantine 'new-only.txt'))){throw 'Failed installation not quarantined'}
    }
    # Emit on success stream so Tee-Object captures the assertion evidence.
    Write-Output "PASS $scenario"
    Start-Sleep -Milliseconds 500
  }
  # Incorrect checksum must never run setup or modify the installed bytes.
  $before=(Get-FileHash -LiteralPath (Join-Path $install 'DungOffice.exe')).Hash
  $run=Join-Path $root 'bad-checksum'
  New-Item -ItemType Directory -Path $run | Out-Null
  $badHash=if($hash -eq ('0'*64)){'1'*64}else{'0'*64}
  & pwsh -NoProfile -NonInteractive -File $supervisor -InstallRoot $install -Installer $setup -Sha256 $badHash -ExpectedVersion '9.9.9' -ParentPid 2147483647 -RunDir $run
  $code=$LASTEXITCODE
  $record=Get-Content -LiteralPath (Join-Path $run 'state.json') -Raw | ConvertFrom-Json
  if($code -eq 0 -or $record.state -ne 'not-installed' -or
     (Get-FileHash -LiteralPath (Join-Path $install 'DungOffice.exe')).Hash -ne $before){
    throw 'Bad checksum changed installation or was accepted'
  }
  Write-Output 'PASS bad-checksum'
  Start-Sleep -Milliseconds 500
}finally{
  $env:LOCALAPPDATA=$originalLocal
  Remove-Item Env:FIXTURE_INSTALL_FAIL,Env:FIXTURE_HEALTH_FAIL -ErrorAction SilentlyContinue
  Remove-Item -LiteralPath $registry -Recurse -Force -ErrorAction SilentlyContinue
  # Preserve logs as evidence for the runner artifact; runner is disposable.
  Write-Host "Transaction evidence: $root"
}
# The last child intentionally returned nonzero for the bad-checksum case.
# All assertions above must pass before resetting the test process exit code.
exit 0

