# SPDX-License-Identifier: MPL-2.0
# Local acceptance only. No document, screenshot or log is uploaded.
param([string]$EngineProgram,[string]$Pptx,[string]$ReportDir,[switch]$OpenPreview)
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
if ($OpenPreview) {
    $app = Join-Path $PSScriptRoot 'DungOffice.exe'
    if (!(Test-Path -LiteralPath $app -PathType Leaf)) { throw 'This QA archive has no application preview.' }
    $previewRoot = Join-Path $PSScriptRoot ('preview-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $previewRoot | Out-Null
    $copy = Join-Path $previewRoot ([IO.Path]::GetFileName($file))
    Copy-Item -LiteralPath $file -Destination $copy
    if ((Get-FileHash -LiteralPath $copy -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash) {
        throw 'The preview copy could not be verified.'
    }
    $env:DUNG_LO_PROGRAM = $engine
    $env:DUNG_PPT_PREVIEW = '1'
    Remove-Item Env:QT_QPA_PLATFORM,Env:DUNG_PPT_UI_ACCEPT_DIR,Env:DUNG_PPT_NATIVE_UI_TEST,Env:DUNG_NO_ENGINE -ErrorAction SilentlyContinue
    Start-Process -FilePath $app -ArgumentList @('"' + $copy + '"') -WorkingDirectory $PSScriptRoot
    Write-Host "Preview working copy: $copy"
    Write-Host 'Edit and present this copy. The selected source is not opened for editing.'
    exit 0
}
if (!$ReportDir) { $ReportDir = Join-Path $PSScriptRoot ('local-report-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)) }
if (Test-Path -LiteralPath $ReportDir) {
    if (!(Test-Path -LiteralPath $ReportDir -PathType Container)) { throw 'ReportDir must be a directory.' }
    if (Get-ChildItem -LiteralPath $ReportDir -Force | Select-Object -First 1) {
        throw 'ReportDir is not empty. Choose a new directory so old frames and font reports cannot pass this run.'
    }
} else {
    New-Item -ItemType Directory -Path $ReportDir | Out-Null
}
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
# When the QA archive includes the real application, also exercise its
# sidebar on the exact selected deck, in an isolated application profile.
$uiExe = Join-Path $PSScriptRoot 'DungOffice.exe'
$uiAvailable = Test-Path -LiteralPath $uiExe -PathType Leaf
$uiPassed = $false
$uiExitCode = $null
$uiTimedOut = $false
if ($uiAvailable) {
    $uiDir = Join-Path $out 'native-ui'
    # Run editing automation against a verified disposable source copy.
    $uiSourceDir = Join-Path $out 'ui-source'
    New-Item -ItemType Directory -Path $uiSourceDir | Out-Null
    $uiSource = Join-Path $uiSourceDir ([IO.Path]::GetFileName($file))
    Copy-Item -LiteralPath $file -Destination $uiSource
    if ((Get-FileHash -LiteralPath $uiSource -Algorithm SHA256).Hash -ne $before) { throw 'UI source copy mismatch' }
    $env:DUNG_LO_PROGRAM = $engine
    $env:DUNG_PPT_UI_ACCEPT_DIR = $uiDir
    $env:DUNG_PPT_NATIVE_UI_TEST = '1'
    try {
        $uiProc = Start-Process -FilePath $uiExe -ArgumentList @('"' + $uiSource + '"') -PassThru
        $uiTimedOut = !$uiProc.WaitForExit(360000)
        if ($uiTimedOut) { Stop-Process -Id $uiProc.Id -Force -ErrorAction SilentlyContinue; $uiExitCode=124 }
        else { $uiProc.Refresh(); $uiExitCode=$uiProc.ExitCode }
        $uiLog = Join-Path $uiDir 'ppt-workspace-check.log'
        if (Test-Path -LiteralPath $uiLog) {
            $uiPassed = !$uiTimedOut -and $null -ne $uiExitCode -and $uiExitCode -eq 0 -and
                [bool](Select-String -LiteralPath $uiLog -SimpleMatch 'PASS original file unchanged' -Quiet) -and
                !(Select-String -LiteralPath $uiLog -Pattern '^FAIL ' -Quiet)
            Get-Content -LiteralPath $uiLog
        }
    } finally {
        Remove-Item Env:DUNG_PPT_UI_ACCEPT_DIR,Env:DUNG_PPT_NATIVE_UI_TEST -ErrorAction SilentlyContinue
    }
}
# The engine comparison does not exercise the shipped native renderer.
$nativeRoot = Join-Path $PSScriptRoot 'ppt-native'
$nativeExe = Join-Path $nativeRoot 'dung-pptnativeprobe.exe'
$nativeAvailable = Test-Path -LiteralPath $nativeExe -PathType Leaf
$nativePassed = $false
$nativeCoverageComplete = $false
$nativeAnimationComplete = $false
$nativeCommitMatched = $false
$nativeDir = Join-Path $out 'native-render'
$nativeExitCode = $null
if ($nativeAvailable) {
    $buildCommit = Join-Path $PSScriptRoot 'BUILD-COMMIT.txt'
    $nativeCommit = Join-Path $nativeRoot 'BUILD-COMMIT.txt'
    if ((Test-Path -LiteralPath $buildCommit) -and (Test-Path -LiteralPath $nativeCommit)) {
        $expectedCommit = (Get-Content -LiteralPath $buildCommit -Raw).Trim()
        $actualCommit = (Get-Content -LiteralPath $nativeCommit -Raw).Trim()
        $nativeCommitMatched = $expectedCommit -match '^[a-fA-F0-9]{40}$' -and $expectedCommit -eq $actualCommit
    }
    $oldPlatform = $env:QT_QPA_PLATFORM
    $oldBackend = $env:QT_QUICK_BACKEND
    try {
        Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue
        $env:QT_QUICK_BACKEND = 'software'
        $nativeProc = Start-Process -FilePath $nativeExe -ArgumentList @(('"' + $file + '"'), '--render-deck', ('"' + $nativeDir + '"'), '--render-animation-frames') -WorkingDirectory $nativeRoot -PassThru -RedirectStandardOutput (Join-Path $out 'native-render.log') -RedirectStandardError (Join-Path $out 'native-render.err.log')
        if (!$nativeProc.WaitForExit(600000)) {
            Stop-Process -Id $nativeProc.Id -Force -ErrorAction SilentlyContinue
            $nativeExitCode=124
        } else { $nativeProc.Refresh(); $nativeExitCode=$nativeProc.ExitCode }
        $nativeJson = Join-Path $nativeDir 'render-report.json'
        if (Test-Path -LiteralPath $nativeJson -PathType Leaf) {
            $render = Get-Content -LiteralPath $nativeJson -Raw | ConvertFrom-Json -ErrorAction Stop
            $slides = @($render.slides)
            $nativePassed = $null -ne $nativeExitCode -and $nativeExitCode -eq 0 -and
                $render.completed -eq $true -and $render.slideCount -eq 11 -and $slides.Count -eq 11
            $nativeCoverageComplete = $nativePassed -and $render.coverageComplete -eq $true -and $render.omittedObjects -eq 0 -and $render.warningSlides -eq 0
            $nativeAnimationComplete = $nativePassed -and $render.animationFrameSampling -eq $true -and $render.allScheduledGroupsSampled -eq $true -and $render.unsampledAnimationGroups -eq 0
            for ($i=0; $i -lt $slides.Count; $i++) {
                $slide = $slides[$i]
                if ($slide.slide -ne ($i+1) -or $slide.loaded -ne $true -or @($slide.frames).Count -lt 2) { $nativePassed=$false }
                if ($slide.omittedObjects -ne 0 -or @($slide.warnings).Count -gt 0) { $nativeCoverageComplete=$false }
                $prefix = 'slide-{0:000}' -f ($i+1)
                $expectedFrames = @("$prefix-entrance-start.png", "$prefix-final.png")
                if ($slide.transitionActive -eq $true) {
                    $expectedFrames += @("$prefix-transition-0.png", "$prefix-transition-50.png", "$prefix-transition-100.png")
                }
                $groups = [int]$slide.animationGroups
                if ($slide.sampledAnimationGroups -ne $groups -or $slide.unsampledAnimationGroups -ne 0) { $nativeAnimationComplete=$false }
                for ($g=1; $g -le $groups; $g++) {
                    foreach ($percent in @(0,50,100)) {
                        $expectedFrames += ('{0}-animation-{1:000}-{2}.png' -f $prefix,$g,$percent)
                    }
                }
                $actualFrames = @($slide.frames | ForEach-Object { $_.file })
                if ($actualFrames.Count -ne $expectedFrames.Count -or
                    @(Compare-Object -ReferenceObject $expectedFrames -DifferenceObject $actualFrames).Count -ne 0) { $nativePassed=$false }
                foreach ($frame in @($slide.frames)) {
                    if ($frame.saved -ne $true -or $frame.file -notmatch '^slide-\d{3}-(entrance-start|final|transition-(0|50|100)|animation-\d{3}-(0|50|100))\.png$' -or
                        !(Test-Path -LiteralPath (Join-Path $nativeDir $frame.file) -PathType Leaf) -or
                        (Get-Item -LiteralPath (Join-Path $nativeDir $frame.file)).Length -le 0) { $nativePassed=$false }
                }
            }
            # Exact reference contains ten Morph transitions (with declared Fade
            # fallbacks) and native animation effects. A static/Fade-only
            # renderer must not pass merely by writing valid PNG files.
            if ($before -eq $reference) {
                $activeTransitions = @($slides | Where-Object { $_.transitionActive -eq $true }).Count
                $movingSlides = @($slides | Where-Object { $_.morphPairs -gt 0 }).Count
                if ($activeTransitions -ne 10 -or $movingSlides -lt 1 -or $render.sampledAnimationGroups -lt 1) {
                    $nativeAnimationComplete=$false
                }
            }
            $nativeAnimationComplete = $nativeAnimationComplete -and $nativePassed
            $nativeCoverageComplete = $nativeCoverageComplete -and $nativePassed -and $nativeAnimationComplete
        }
    } catch {
        $nativePassed=$false; $nativeCoverageComplete=$false; $nativeAnimationComplete=$false
        Write-Warning ('Native renderer QA failed: ' + $_.Exception.Message)
    } finally {
        if ($null -eq $oldPlatform) { Remove-Item Env:QT_QPA_PLATFORM -ErrorAction SilentlyContinue } else { $env:QT_QPA_PLATFORM=$oldPlatform }
        if ($null -eq $oldBackend) { Remove-Item Env:QT_QUICK_BACKEND -ErrorAction SilentlyContinue } else { $env:QT_QUICK_BACKEND=$oldBackend }
    }
}
$after = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
$passed = !$timedOut -and $null -ne $code -and $code -eq 0 -and $before -eq $after -and
    [bool](Select-String -LiteralPath $stdout -SimpleMatch 'PASS both original and saved edited presentations play all Morph and entrances' -Quiet)
$fontReport = Join-Path $out 'font-preflight.json'
$fonts = $null
if (Test-Path -LiteralPath $fontReport) {
    try { $fonts = Get-Content -LiteralPath $fontReport -Raw | ConvertFrom-Json -ErrorAction Stop }
    catch { Write-Warning 'The font report could not be read; font acceptance is incomplete.' }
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
    uiTestAvailable = $uiAvailable
    uiTestPassed = $uiPassed
    uiExitCode = $uiExitCode
    uiTimedOut = $uiTimedOut
    legacyPlaybackComparativeOnly = $true
    nativeRendererAvailable = $nativeAvailable
    nativeRendererCommitMatched = $nativeCommitMatched
    nativeRenderPassed = $nativePassed
    nativeCoverageComplete = $nativeCoverageComplete
    nativeAnimationComplete = $nativeAnimationComplete
    nativeExitCode = $nativeExitCode
    exactReferenceAccepted = ($before -eq $after -and $before -eq $reference -and $allFontsInstalled -and $uiPassed -and $nativePassed -and $nativeCoverageComplete -and $nativeCommitMatched)
    visualReviewStillRequired = $true
}
$report | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'acceptance.json') -Encoding UTF8
Get-Content -LiteralPath $stdout
$report | Format-List
Write-Host "Local report: $out"
if ($before -ne $after -or ($uiAvailable -and !$uiPassed) -or ($nativeAvailable -and !$nativePassed)) { exit 1 }
if (!$report.exactReferenceAccepted) {
    Write-Warning 'Exact reference, native renderer, animation sampling, fonts or application UI acceptance is incomplete. Visual review is still required.'
    exit 3
}
if (!$passed) { Write-Warning 'Legacy comparative playback failed; native reference checks are independent.' }
Write-Host 'Automated native reference checks passed. Visual review is still required.'
exit 0
