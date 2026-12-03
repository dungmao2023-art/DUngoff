# Kiểm bộ cài Windows từ đầu đến cuối (chạy im lặng trên CI): cài -> kiểm file/registry/lối tắt -> chạy app đã cài -> gỡ -> kiểm sạch.
# Chạy im lặng: kiểm nội dung Unicode đọc lại từ control giấy phép; chưa kiểm hình ảnh giao diện và thao tác nút bấm.
param(
  [Parameter(Mandatory)] [string]$Setup,      # đường dẫn DungOffice-Setup-*.exe
  [Parameter(Mandatory)] [string]$DistApp,    # build\dist\DungOffice (nguồn đã đóng gói)
  [string]$DistDict = "",                     # build\dist\dict-vi
  [Parameter(Mandatory)] [string]$Docx,       # tệp .docx mẫu để mở thử
  [Parameter(Mandatory)] [string]$Report,     # thư mục ghi nhật ký
  [string]$RecoveryTest = ""                  # CI-only updater regression executable
)
$ErrorActionPreference = "Continue"
New-Item -ItemType Directory -Force -Path $Report | Out-Null
$log = Join-Path $Report "installer-e2e.log"
"" | Set-Content $log -Encoding UTF8
$script:fails = 0
function Say($m) { Write-Host $m; Add-Content $log $m -Encoding UTF8 }
function Ok($c, $m) { if ($c) { Say "[ĐẠT] $m" } else { Say "[LỖI] $m"; $script:fails++ } }
function Note($m) { Say "[GHI CHÚ] $m" }

$appId = "{6C1E7B53-2F7B-4C4B-9C59-0D0A1B2C3D4E}_is1"
$uninstKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$appId"
$exts = "docx", "xlsx", "pptx", "pdf"
$startMenu = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Dũng Office\Dũng Office.lnk"
$desktopLnk = Join-Path ([Environment]::GetFolderPath("Desktop")) "Dũng Office.lnk"

function Rel($root, $p) { $p.Substring($root.TrimEnd('\').Length).TrimStart('\') }
function FileSet($root) {
  if (-not (Test-Path -LiteralPath $root)) { return @() }
  @(Get-ChildItem -LiteralPath $root -Recurse -File -Force | ForEach-Object { (Rel $root $_.FullName).ToLowerInvariant() })
}
function RegKeys($path) {
  if (-not (Test-Path $path)) { return @() }
  @(Get-ChildItem $path -Recurse -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) | Sort-Object
}
function Snapshot {
  @((RegKeys "HKCU:\Software\Classes") + (RegKeys "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall")) | Sort-Object
}
function LnkTarget($lnk) {
  try {
    $t = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk).TargetPath
    if (-not $t) {
      # WScript.Shell không đọc được lối tắt có tên Unicode trên một số máy: đọc bằng Shell.Application (GetLink)
      $sh = New-Object -ComObject Shell.Application
      $it = $sh.NameSpace((Split-Path $lnk -Parent)).ParseName((Split-Path $lnk -Leaf))
      if ($it) { $t = $it.GetLink.Path }
      Say "    (WScript.Shell trả TargetPath rỗng; đọc lại bằng Shell.Application -> '$t')"
    }
    $t
  } catch { Say "    (không đọc được lối tắt $lnk : $($_.Exception.Message))"; $null }
}
function RegDefault($path) { try { (Get-Item $path -ErrorAction Stop).GetValue("") } catch { $null } }

function Install($tag, $components, $tasks, $dir) {
  $logFile = Join-Path $Report "setup-$tag.log"
  $sargs = @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", "/LOG=`"$logFile`"", "/COMPONENTS=`"$components`"", "/TASKS=`"$tasks`"")
  if ($dir) { $sargs += "/DIR=`"$dir`"" }
  Say "== Cài [$tag]: $($sargs -join ' ')"
  $p = Start-Process $Setup -ArgumentList $sargs -PassThru -Wait
  Ok ($p.ExitCode -eq 0) "[$tag] bộ cài thoát mã 0 (thực tế $($p.ExitCode))"
  Ok ((Test-Path -LiteralPath $logFile) -and (Select-String -LiteralPath $logFile -SimpleMatch "INSTALL_CORE_VERIFIED" -Quiet)) "[$tag] replacement main and native executables verified before cleanup"
  Ok ((Test-Path -LiteralPath $logFile) -and (Select-String -LiteralPath $logFile -SimpleMatch "DICTIONARY_NOTICE_UNICODE_OK" -Quiet)) "[$tag] actual dictionary memo Unicode round-trip"
  if ($p.ExitCode -ne 0 -and (Test-Path $logFile)) { Get-Content $logFile -Tail 40 | ForEach-Object { Say "    $_" } }
}

function InstallDirFromRegistry {
  try { (Get-ItemProperty $uninstKey -ErrorAction Stop).InstallLocation } catch { $null }
}

function RunInstalledApp($tag, $exe, [switch]$CleanDiag) {
  Say "== Chạy app đã cài [$tag] với tệp .docx mẫu$(if ($CleanDiag) { ' (CHẨN ĐOÁN: DUNG_EXIT_CLEAN=1, không thoát cứng)' })"
  $trace = Join-Path $env:TEMP "dung-exit-$tag.log"
  Remove-Item $trace -ErrorAction SilentlyContinue
  $env:DUNG_TRACE_EXIT = $trace
  if ($CleanDiag) { $env:DUNG_EXIT_CLEAN = '1' } else { Remove-Item Env:DUNG_EXIT_CLEAN -ErrorAction SilentlyContinue }
  $p = Start-Process $exe -ArgumentList "`"$Docx`"" -PassThru
  Start-Sleep 20
  Ok (-not $p.HasExited) "[$tag] app vẫn chạy sau 20 giây (nếu thiếu DLL sẽ thoát ngay; mã thoát nếu chết: $(if ($p.HasExited) { '0x{0:X}' -f $p.ExitCode } else { '-' }))"
  if (-not $p.HasExited) {
    try {
      $mods = @($p.Modules | ForEach-Object { $_.FileName })
      $inDir = @($mods | Where-Object { $_ -like (Split-Path $exe -Parent) + "*" })
      Ok ($inDir.Count -ge 5) "[$tag] app nạp $($inDir.Count) mô-đun từ thư mục cài (Qt/engine nằm trong thư mục cài)"
      Ok ((@($mods | Where-Object { $_ -match '(?i)\\Qt6Core\.dll$' }).Count) -ge 1) "[$tag] Qt6Core.dll được nạp"
    } catch { Note "[$tag] không liệt kê được mô-đun: $($_.Exception.Message)" }
    $p.Refresh()
    Say "    [$tag] cửa sổ chính: handle=$($p.MainWindowHandle) tiêu đề='$($p.MainWindowTitle)' phản hồi=$($p.Responding) luồng=$($p.Threads.Count)"
    $closed = $p.CloseMainWindow()
    Say "    [$tag] CloseMainWindow trả về $closed"
    if (-not $closed -and $p.MainWindowHandle -ne 0) {
      Add-Type -Namespace W -Name U -MemberDefinition '[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool PostMessage(System.IntPtr h, uint m, System.IntPtr w, System.IntPtr l);' -ErrorAction SilentlyContinue
      $null = [W.U]::PostMessage($p.MainWindowHandle, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)  # WM_CLOSE
    }
    if (-not $p.WaitForExit(8000)) {
      Say "    [$tag] sau 8 giây chưa thoát; các cửa sổ cấp cao của tiến trình:"
      ListWindows $p | ForEach-Object { Say "      $_" }
    }
    $exited = $p.WaitForExit(22000)
    Say "    [$tag] nhật ký điểm thoát (DUNG_TRACE_EXIT):"
    if (Test-Path $trace) { Get-Content $trace | ForEach-Object { Say "      $_" } } else { Say "      (không có tệp nhật ký)" }
    if (-not $exited) {
      if ($CleanDiag) {
        Note "[$tag] CHẨN ĐOÁN: đường thoát bình thường (không thoát cứng) treo - xem nhật ký trên để biết bước cuối; buộc dừng"
        Stop-Process $p -Force
      } else {
        Note "[$tag] app không tự thoát sau CloseMainWindow 30 giây (có thể đang hiện hộp thoại hỏi) - buộc dừng"
        Stop-Process $p -Force
        $script:fails++
        Say "[LỖI] [$tag] thoát không sạch"
      }
    } elseif ($CleanDiag) {
      Note "[$tag] CHẨN ĐOÁN: đường thoát bình thường tự thoát, mã $($p.ExitCode)"
    } else {
      Ok ($p.ExitCode -eq 0) "[$tag] app thoát sạch, mã $($p.ExitCode)"
    }
  }
  Remove-Item Env:DUNG_TRACE_EXIT -ErrorAction SilentlyContinue
  Remove-Item Env:DUNG_EXIT_CLEAN -ErrorAction SilentlyContinue
}

function ListWindows($p) {
  Add-Type -Namespace W -Name E -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, System.IntPtr l);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid);
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)] public static extern int GetWindowText(System.IntPtr h, System.Text.StringBuilder s, int n);
[System.Runtime.InteropServices.DllImport("user32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)] public static extern int GetClassName(System.IntPtr h, System.Text.StringBuilder s, int n);
[System.Runtime.InteropServices.DllImport("user32.dll")] public static extern bool IsWindowVisible(System.IntPtr h);
public delegate bool EnumProc(System.IntPtr h, System.IntPtr l);
'@ -ErrorAction SilentlyContinue
  $res = New-Object System.Collections.ArrayList
  $cb = [W.E+EnumProc]{ param($h, $l)
    $pid2 = 0; [void][W.E]::GetWindowThreadProcessId($h, [ref]$pid2)
    if ($pid2 -eq $p.Id) {
      $t = New-Object System.Text.StringBuilder 256; $c = New-Object System.Text.StringBuilder 256
      [void][W.E]::GetWindowText($h, $t, 256); [void][W.E]::GetClassName($h, $c, 256)
      [void]$res.Add("hiện=$([W.E]::IsWindowVisible($h)) lớp='$($c.ToString())' tiêu đề='$($t.ToString())'")
    }
    $true }
  [void][W.E]::EnumWindows($cb, [IntPtr]::Zero)
  $res
}

function Uninstall($tag, $dir) {
  $unins = Join-Path $dir "unins000.exe"
  Ok (Test-Path -LiteralPath $unins) "[$tag] có unins000.exe"
  if (-not (Test-Path -LiteralPath $unins)) { return }
  Say "== Gỡ [$tag]"
  $p = Start-Process $unins -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$(Join-Path $Report "unins-$tag.log")`"" -PassThru -Wait
  # Trình gỡ của Inno có thể trả về trước khi bản sao tạm làm xong: đợi tới 120 giây
  $t = 0
  while ((Test-Path $uninstKey) -and $t -lt 120) { Start-Sleep 2; $t += 2 }
  Start-Sleep 3
  Ok ($p.ExitCode -eq 0) "[$tag] trình gỡ thoát mã 0 (thực tế $($p.ExitCode))"
}

# ------------------------------------------------------------------------------------------------
Say "Bộ cài: $Setup ($([math]::Round((Get-Item $Setup).Length/1MB)) MB)"
$srcFiles = FileSet $DistApp
$dictFiles = if ($DistDict -and (Test-Path $DistDict)) { FileSet $DistDict } else { @() }
Say "Nguồn: $($srcFiles.Count) tệp ứng dụng, $($dictFiles.Count) tệp từ điển"
Ok ($srcFiles.Count -gt 100) "nguồn đóng gói có đủ tệp"

# Một người dùng đã có phần mềm khác mở .pdf: bộ cài không được đè
$pdfKey = "HKCU:\Software\Classes\.pdf"
New-Item -Force -Path $pdfKey | Out-Null
Set-ItemProperty -Path $pdfKey -Name "(default)" -Value "OtherApp.pdf"

$before = Snapshot

# ============================== Kịch bản 1: đầy đủ, thư mục mặc định, mọi liên kết ==============================
$tasksAll = "desktopicon,startmenu,assoc_docx,assoc_xlsx,assoc_pptx,assoc_pdf"
Install "full" "main,dict_vi" $tasksAll $null
$dir1 = InstallDirFromRegistry
Ok ([bool]$dir1) "[full] mục gỡ cài đặt có InstallLocation: $dir1"
if (-not $dir1) { $dir1 = Join-Path $env:LOCALAPPDATA "Programs\DungOffice" }
$dir1 = $dir1.TrimEnd('\')
Ok ($dir1 -like "$env:LOCALAPPDATA\Programs\DungOffice") "[full] cài vào thư mục mặc định ($dir1)"
Ok (Test-Path -LiteralPath "$dir1\DungOffice.exe") "[full] có DungOffice.exe"
Ok (-not (Test-Path -LiteralPath (Join-Path $DistApp "ppt-player"))) "[full] không đóng gói player trình duyệt đã gỡ"
Ok (-not (Test-Path -LiteralPath (Join-Path $dir1 "ppt-player"))) "[full] không cài player trình duyệt đã gỡ"
$inst = FileSet $dir1
$missing = @($srcFiles | Where-Object { $inst -notcontains $_ })
Ok ($missing.Count -eq 0) "[full] đủ mọi tệp ứng dụng (thiếu $($missing.Count))"
$missing | Select-Object -First 10 | ForEach-Object { Say "    thiếu: $_" }
foreach ($pat in "engine\program\*.dll", "qpdf\*") { Ok ($inst | Where-Object { $_ -like $pat.ToLower() }) "[full] có $pat" }
Ok ($inst | Where-Object { $_ -match '^qt6core\.dll$' }) "[full] có Qt6Core.dll"
foreach ($relative in "qt6printsupport.dll","qt6pdf.dll","platforms\qwindows.dll","qpdf\qpdf.exe","build-info.json","ppt-native\dung-pptnativeprobe.exe","ppt-native\Qt6Quick.dll","ppt-native\platforms\qwindows.dll","ppt-native\BUILD-COMMIT.txt") {
  Ok ($inst -contains $relative) "[full] có thành phần Basic $relative"
}
try {
  $buildInfo = Get-Content -LiteralPath (Join-Path $dir1 "BUILD-INFO.json") -Raw -ErrorAction Stop | ConvertFrom-Json -ErrorAction Stop
  $sourceInfo = Get-Content -LiteralPath (Join-Path $DistApp "BUILD-INFO.json") -Raw -ErrorAction Stop | ConvertFrom-Json -ErrorAction Stop
  $installedHash = (Get-FileHash -LiteralPath (Join-Path $dir1 "DungOffice.exe") -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant()
  Ok ($buildInfo.schema -eq 1 -and $buildInfo.checkout_sha -eq $sourceInfo.checkout_sha) "[full] manifest khớp bản đóng gói"
  $setupName = Split-Path $Setup -Leaf
  Ok ($buildInfo.application_version -and $buildInfo.application_version -eq $sourceInfo.application_version -and
      $setupName -eq "DungOffice-Setup-$($buildInfo.application_version)-x64.exe") "[full] app/package/installer filename version aligned"
  $installedVersion = (Get-ItemProperty $uninstKey -ErrorAction Stop).DisplayVersion
  Ok ($installedVersion -eq $buildInfo.application_version) "[full] Windows registry version matches build metadata"
  Ok ($installedHash -eq $buildInfo.application_sha256 -and $installedHash -eq $sourceInfo.application_sha256) "[full] SHA256 ứng dụng đã cài khớp manifest"
  $nativeRelative = "ppt-native\dung-pptnativeprobe.exe"
  $nativeHash = (Get-FileHash -LiteralPath (Join-Path $dir1 $nativeRelative)).Hash
  $nativeExpected = (Get-FileHash -LiteralPath (Join-Path $DistApp $nativeRelative)).Hash
  Ok ($nativeHash -eq $nativeExpected) "[full] Native PPTX executable installed byte-for-byte"
  $nativeCommit = (Get-Content -LiteralPath (Join-Path $dir1 "ppt-native\BUILD-COMMIT.txt") -Raw).Trim()
  Ok ($nativeCommit -eq $buildInfo.checkout_sha) "[full] Native PPTX and Office are built from the same commit"
  if ($env:GITHUB_ACTIONS -eq "true") {
    Ok ($buildInfo.checkout_sha -eq $env:GITHUB_SHA -and $buildInfo.run_id -eq $env:GITHUB_RUN_ID) "[full] bản cài đúng commit và lượt CI"
  }
} catch { Ok $false "[full] không kiểm tra được manifest: $($_.Exception.Message)" }
$dictInst = @($inst | Where-Object { $_ -like "dictionaries\vi\*" })
$dictMissing = @($dictFiles | Where-Object { $dictInst -notcontains ("dictionaries\vi\" + $_) })
if ($dictFiles.Count) {
  Ok ($dictMissing.Count -eq 0 -and $dictInst.Count -eq $dictFiles.Count) "[full] dictionaries\vi có $($dictInst.Count)/$($dictFiles.Count) tệp, gồm giấy phép GPL"
  Ok ($dictInst -contains "dictionaries\vi\gpl-2.0.txt" -and $dictInst -contains "dictionaries\vi\gpl-3.0.txt") "[full] có GPL-2.0.txt và GPL-3.0.txt"
} else { Note "[full] không có thư mục từ điển nguồn (tải từ điển lỗi?): bỏ qua kiểm tra dictionaries\vi" }
$appDictBad = @($inst | Where-Object { $_ -notlike "dictionaries\vi\*" -and $_ -match '(^|\\)vi[_-][^\\]*\.(dic|aff)$|(^|\\)vi\.(dic|aff)$' })
Ok ($appDictBad.Count -eq 0) "[full] không có tệp từ điển vi nằm ngoài dictionaries\vi"

# Registry
$ud = Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue
Ok ($ud -and $ud.DisplayName -like "Dũng Office*") "[full] mục gỡ cài: DisplayName = $($ud.DisplayName)"
Ok ($ud -and $ud.UninstallString) "[full] mục gỡ cài có UninstallString: $($ud.UninstallString)"
$cmd = RegDefault "HKCU:\Software\Classes\Applications\DungOffice.exe\shell\open\command"
Ok ($cmd -and $cmd -like "*$dir1\DungOffice.exe*") "[full] Applications\DungOffice.exe\shell\open\command = $cmd"
foreach ($e in $exts) {
  Ok (Test-Path "HKCU:\Software\Classes\.$e\OpenWithList\DungOffice.exe") "[full] .$e\OpenWithList\DungOffice.exe"
  $c = RegDefault "HKCU:\Software\Classes\DungOffice.$e\shell\open\command"
  Ok ($c -and $c -like "*$dir1\DungOffice.exe*%1*") "[full] ProgID DungOffice.$e có lệnh mở: $c"
  $ow = (Get-Item "HKCU:\Software\Classes\.$e\OpenWithProgids" -ErrorAction SilentlyContinue)
  Ok ($ow -and ($ow.GetValueNames() -contains "DungOffice.$e")) "[full] .$e\OpenWithProgids có DungOffice.$e"
}
foreach ($e in "docx", "xlsx", "pptx") { Ok ((RegDefault "HKCU:\Software\Classes\.$e") -eq "DungOffice.$e") "[full] giá trị mặc định .$e = DungOffice.$e (đuôi chưa có phần mềm khác) -> $((RegDefault "HKCU:\Software\Classes\.$e"))" }
Ok ((RegDefault "HKCU:\Software\Classes\.pdf") -eq "OtherApp.pdf") "[full] .pdf đã có phần mềm khác: KHÔNG bị đè (giá trị = $((RegDefault "HKCU:\Software\Classes\.pdf")))"
# Lối tắt
Ok (Test-Path -LiteralPath $startMenu) "[full] lối tắt Start Menu"
Ok ((LnkTarget $startMenu) -eq "$dir1\DungOffice.exe") "[full] lối tắt Start Menu trỏ đúng: $(LnkTarget $startMenu)"
Ok (Test-Path -LiteralPath $desktopLnk) "[full] lối tắt màn hình nền"
Ok ((LnkTarget $desktopLnk) -eq "$dir1\DungOffice.exe") "[full] lối tắt màn hình nền trỏ đúng"

RunInstalledApp "full" "$dir1\DungOffice.exe"
RunInstalledApp "fulldiag" "$dir1\DungOffice.exe" -CleanDiag

# Exercise the packaged helper outside the application installation.
# No network, user data or installer execution is involved.
$helperSmoke = Join-Path $Report "update-helper-smoke"
try {
  New-Item -ItemType Directory -Force -Path $helperSmoke | Out-Null
  Copy-Item -Path (Join-Path $dir1 "update-helper\*") -Destination $helperSmoke -Recurse -Force -ErrorAction Stop
  $helper = Start-Process -FilePath (Join-Path $helperSmoke "DungOfficeUpdateHelper.exe") -WorkingDirectory $helperSmoke -ArgumentList "--self-test" -PassThru
  if (-not $helper.WaitForExit(30000)) {
    $helper.Kill()
    $helper.WaitForExit()
    Ok $false "[update-helper] isolated runtime timed out"
  } else {
    Ok ($helper.ExitCode -eq 0) "[update-helper] isolated installed helper and TLS backend start"
  }
} catch {
  Ok $false "[update-helper] $($_.Exception.Message)"
}
# Measure the actual installed executable, not an isolated build-tree binary.
$warmReport = Join-Path $Report "office-warmup"
New-Item -ItemType Directory -Force -Path $warmReport | Out-Null
$warmLog = Join-Path $warmReport "office-warmup.log"
Remove-Item -LiteralPath $warmLog -ErrorAction SilentlyContinue
$previousWarm = $env:DUNG_OFFICE_WARMUP_TEST_DIR
try {
  $env:DUNG_OFFICE_WARMUP_TEST_DIR = (Resolve-Path -LiteralPath $warmReport).Path
  $warmProcess = Start-Process -FilePath "$dir1\DungOffice.exe" -PassThru
  if (-not $warmProcess.WaitForExit(120000)) {
    $warmProcess.Kill()
    $warmProcess.WaitForExit()
    Ok $false "[warmup] timeout"
  } else {
    Ok ($warmProcess.ExitCode -eq 0) "[warmup] installed executable exits successfully"
  }
  if (Test-Path -LiteralPath $warmLog) {
    Get-Content -LiteralPath $warmLog | ForEach-Object { Say "    $_" }
    foreach ($kind in @("Word","Excel","PowerPoint","PDF")) {
      Ok (Select-String -LiteralPath $warmLog -Pattern "^PASS $kind first_ms=\d+ repeat_ms=\d+ no_hidden_documents=1$" -Quiet) "[warmup] $kind measured twice without hidden documents"
    }
  } else { Ok $false "[warmup] missing measurement log" }
} catch {
  Ok $false "[warmup] $($_.Exception.Message)"
} finally {
  if ($null -eq $previousWarm) { Remove-Item Env:DUNG_OFFICE_WARMUP_TEST_DIR -ErrorAction SilentlyContinue }
  else { $env:DUNG_OFFICE_WARMUP_TEST_DIR = $previousWarm }
}

# Repair over a previous installation: simulate the retired browser player
# and verify that cleanup cannot remove a separate user-owned file.
$oldPlayer = Join-Path $dir1 "ppt-player"
$keepFile = Join-Path $dir1 "cleanup-user-sentinel.docx"
New-Item -ItemType Directory -Force -Path (Join-Path $oldPlayer "web\assets") | Out-Null
Set-Content -LiteralPath (Join-Path $oldPlayer "DungPptPlayer.exe") -Value "retired test marker"
Set-Content -LiteralPath (Join-Path $oldPlayer "web\index.html") -Value "<html>retired</html>"
Set-Content -LiteralPath (Join-Path $oldPlayer "web\assets\old.js") -Value "old player"
Copy-Item -LiteralPath $Docx -Destination $keepFile
$keepHash = (Get-FileHash -LiteralPath $keepFile).Hash
$programManifest = Join-Path $dir1 "PROGRAM-FILES.sha256"
$staleBinary = Join-Path $dir1 "ppt-native\cleanup-fixture-old.dll"
$modifiedBinary = Join-Path $dir1 "ppt-native\cleanup-fixture-modified.dll"
$unlistedBinary = Join-Path $dir1 "ppt-native\cleanup-fixture-unlisted.dll"
Set-Content -LiteralPath $staleBinary -Value "old shipped binary fixture"
Set-Content -LiteralPath $modifiedBinary -Value "original shipped binary fixture"
Set-Content -LiteralPath $unlistedBinary -Value "unlisted fixture"
$staleHash = (Get-FileHash -LiteralPath $staleBinary).Hash.ToLowerInvariant()
$modifiedHash = (Get-FileHash -LiteralPath $modifiedBinary).Hash.ToLowerInvariant()
Ok (Test-Path -LiteralPath $programManifest) "[repair] installed program inventory exists"
Add-Content -LiteralPath $programManifest -Encoding UTF8 -Value "$staleHash  ppt-native\cleanup-fixture-old.dll","$modifiedHash  ppt-native\cleanup-fixture-modified.dll"
Set-Content -LiteralPath $modifiedBinary -Value "changed after installation"
$keepModifiedHash = (Get-FileHash -LiteralPath $modifiedBinary).Hash
$keepUnlistedHash = (Get-FileHash -LiteralPath $unlistedBinary).Hash
if ($RecoveryTest) {
  $repairReport = Join-Path $Report "recovery-repair"
  New-Item -ItemType Directory -Force -Path $repairReport | Out-Null
  $repairVersion = $buildInfo.application_version
  $repairHash = (Get-FileHash -LiteralPath $Setup -Algorithm SHA256).Hash.ToLowerInvariant()
  $repairExe = (Resolve-Path -LiteralPath $RecoveryTest).Path
  $repairArgs = @("--installed-repair-smoke", (Resolve-Path -LiteralPath $Setup).Path, $dir1, $repairVersion, $repairHash, $repairReport)
  & $repairExe @repairArgs *>&1 | Tee-Object -FilePath (Join-Path $repairReport "adapter.log")
  $repairCode = $LASTEXITCODE
  Ok ($repairCode -eq 0) "[repair] real Windows recovery adapter, startup gate and health probe (exit $repairCode)"
  $adapterSetupLog = Join-Path $repairReport "setup-$repairVersion.log"
  if (Test-Path -LiteralPath $adapterSetupLog) {
    Copy-Item -LiteralPath $adapterSetupLog -Destination (Join-Path $Report "setup-repair-cleanup.log") -Force
  } else {
    Ok $false "[repair] missing real adapter setup log"
  }
} else {
  Install "repair-cleanup" "main,dict_vi" $tasksAll $dir1
}
Ok (-not (Test-Path -LiteralPath $staleBinary)) "[repair] removes unchanged obsolete inventoried binary"
Ok ((Test-Path -LiteralPath $modifiedBinary) -and ((Get-FileHash -LiteralPath $modifiedBinary).Hash -eq $keepModifiedHash)) "[repair] preserves modified obsolete binary"
Ok ((Test-Path -LiteralPath $unlistedBinary) -and ((Get-FileHash -LiteralPath $unlistedBinary).Hash -eq $keepUnlistedHash)) "[repair] preserves unlisted binary"
Ok ((Select-String -LiteralPath (Join-Path $Report "setup-repair-cleanup.log") -SimpleMatch "OBSOLETE_PROGRAM_REMOVED: ppt-native\cleanup-fixture-old.dll" -Quiet)) "[repair] obsolete binary cleanup logged"
Remove-Item -LiteralPath $modifiedBinary,$unlistedBinary -ErrorAction SilentlyContinue
Ok (-not (Test-Path -LiteralPath $oldPlayer)) "[repair] removed retired browser player directory"
Ok ((Select-String -LiteralPath (Join-Path $Report "setup-repair-cleanup.log") -SimpleMatch "RETIRED_PPT_PLAYER_REMOVED" -Quiet)) "[repair] cleanup logged"
Ok ((Test-Path -LiteralPath $keepFile) -and ((Get-FileHash -LiteralPath $keepFile).Hash -eq $keepHash)) "[repair] user document unchanged"
Ok (Test-Path -LiteralPath (Join-Path $dir1 "ppt-native\dung-pptnativeprobe.exe")) "[repair] native OOXML retained"
# A malformed previous inventory must fail closed, not delete even a
# correctly hashed entry that appeared before the malformed line.
$invalidFixture = Join-Path $dir1 "ppt-native\cleanup-fixture-invalid.dll"
Set-Content -LiteralPath $invalidFixture -Value "preserve when inventory invalid"
$invalidHash = (Get-FileHash -LiteralPath $invalidFixture).Hash.ToLowerInvariant()
Add-Content -LiteralPath $programManifest -Encoding UTF8 -Value "$invalidHash  ppt-native\cleanup-fixture-invalid.dll","malformed inventory"
Install "repair-invalid-inventory" "main,dict_vi" $tasksAll $dir1
Ok ((Test-Path -LiteralPath $invalidFixture) -and ((Get-FileHash -LiteralPath $invalidFixture).Hash.ToLowerInvariant() -eq $invalidHash)) "[repair] malformed old inventory prevents deletion"
Ok ((Select-String -LiteralPath (Join-Path $Report "setup-repair-invalid-inventory.log") -SimpleMatch "Program cleanup skipped: previous inventory missing or invalid" -Quiet)) "[repair] invalid inventory refusal logged"
Remove-Item -LiteralPath $invalidFixture -ErrorAction SilentlyContinue

# Deliberately unhealthy next-version fixture. It is a tiny QA-only Inno
# package, NOT a distributable Dũng Office release. The recovery package is
# this run's actual complete installer. No fixture goes into installer/Output.
if ($RecoveryTest -and $env:GITHUB_ACTIONS -eq "true" -and $script:fails -eq 0) {
  $rollbackReport = Join-Path $Report "recovery-rollback"
  $fixtureRoot = Join-Path $env:RUNNER_TEMP ("rollback-fixture-" + [guid]::NewGuid().ToString("N"))
  try {
    New-Item -ItemType Directory -Force -Path $rollbackReport,$fixtureRoot -ErrorAction Stop | Out-Null
    $previous = [string]$buildInfo.application_version
    $parts = $previous.Split('.')
    if ($parts.Count -ne 3 -or $previous -notmatch '^[0-9]{1,9}\.[0-9]{1,9}\.[0-9]{1,9}

# Gỡ
Uninstall "full" $dir1
Ok (-not (Test-Path $uninstKey)) "[full] mục gỡ cài đặt đã xoá"
$left = FileSet $dir1
Ok ($left.Count -eq 0) "[full] thư mục cài sạch sau khi gỡ (còn $($left.Count) tệp)"
$left | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[full] lối tắt Start Menu đã xoá"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[full] lối tắt màn hình nền đã xoá"
Ok (-not (Test-Path "HKCU:\Software\Classes\Applications\DungOffice.exe")) "[full] khoá Applications\DungOffice.exe đã xoá"
foreach ($e in $exts) {
  Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.$e")) "[full] ProgID DungOffice.$e đã xoá"
  Ok (-not (Test-Path "HKCU:\Software\Classes\.$e\OpenWithList\DungOffice.exe")) "[full] .$e\OpenWithList đã xoá"
  $ow = (Get-Item "HKCU:\Software\Classes\.$e\OpenWithProgids" -ErrorAction SilentlyContinue)
  Ok (-not ($ow -and ($ow.GetValueNames() -contains "DungOffice.$e"))) "[full] .$e\OpenWithProgids sạch"
}
foreach ($e in "docx", "xlsx", "pptx") { Ok ((RegDefault "HKCU:\Software\Classes\.$e") -ne "DungOffice.$e") "[full] giá trị mặc định .$e đã gỡ" }
Ok ((RegDefault "HKCU:\Software\Classes\.pdf") -eq "OtherApp.pdf") "[full] .pdf vẫn là OtherApp.pdf sau khi gỡ"
Remove-Item -Recurse -Force "HKCU:\Software\Classes\.pdf" -ErrorAction SilentlyContinue
$afterRemove = Snapshot
$diff = @(Compare-Object $before $afterRemove | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff.Count -eq 0) "[full] không còn khoá registry nào do bộ cài tạo (thừa $($diff.Count))"
$diff | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# ============ Kịch bản 2: tối thiểu (không từ điển), đường dẫn có dấu cách + tiếng Việt, chỉ liên kết .docx ============
$dir2 = Join-Path $env:RUNNER_TEMP "Thư mục có dấu cách\Dũng Office Cài đặt"
$before2 = Snapshot
Install "compact" "main" "startmenu,assoc_docx" $dir2
Ok (Test-Path -LiteralPath "$dir2\DungOffice.exe") "[compact] có DungOffice.exe trong đường dẫn có dấu cách và tiếng Việt: $dir2"
$inst2 = FileSet $dir2
$missing2 = @($srcFiles | Where-Object { $inst2 -notcontains $_ })
Ok ($missing2.Count -eq 0) "[compact] đủ mọi tệp ứng dụng (thiếu $($missing2.Count))"
Ok (-not (Test-Path -LiteralPath "$dir2\dictionaries\vi")) "[compact] KHÔNG có thư mục dictionaries\vi khi không chọn từ điển"
Ok ((@($inst2 | Where-Object { $_ -match '(^|\\)vi[_-][^\\]*\.(dic|aff)$|(^|\\)vi\.(dic|aff)$' })).Count -eq 0) "[compact] không có tệp từ điển vi nào"
$cmd2 = RegDefault "HKCU:\Software\Classes\DungOffice.docx\shell\open\command"
Ok ($cmd2 -eq "`"$dir2\DungOffice.exe`" `"%1`"") "[compact] lệnh mở .docx đúng và có ngoặc kép quanh đường dẫn: $cmd2"
Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.xlsx")) "[compact] không tạo liên kết .xlsx khi không chọn"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[compact] không có lối tắt màn hình nền khi không chọn"
Ok ((LnkTarget $startMenu) -eq "$dir2\DungOffice.exe") "[compact] lối tắt Start Menu trỏ đúng đường dẫn có dấu: $(LnkTarget $startMenu)"
# Mô phỏng Explorer: chạy đúng lệnh trong registry với tệp .docx
if ($cmd2) {
  $exe2 = "$dir2\DungOffice.exe"
  RunInstalledApp "compact" $exe2
}
Uninstall "compact" $dir2
Ok (-not (Test-Path $uninstKey)) "[compact] mục gỡ cài đặt đã xoá"
$left2 = FileSet $dir2
Ok ($left2.Count -eq 0) "[compact] thư mục cài sạch sau khi gỡ (còn $($left2.Count) tệp)"
$left2 | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[compact] lối tắt Start Menu đã xoá"
$diff2 = @(Compare-Object $before2 (Snapshot) | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff2.Count -eq 0) "[compact] không còn khoá registry thừa ($($diff2.Count))"
$diff2 | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# Dữ liệu người dùng cố ý để lại (cài đặt, bản phục hồi...)
foreach ($d in (Join-Path $env:APPDATA "DungOffice"), (Join-Path $env:LOCALAPPDATA "DungOffice"), (Join-Path $env:APPDATA "Dung Office")) {
  if (Test-Path -LiteralPath $d) { Note "dữ liệu người dùng còn lại sau khi gỡ (bộ cài không xoá, có chủ ý?): $d ($(@(Get-ChildItem -LiteralPath $d -Recurse -File -ErrorAction SilentlyContinue).Count) tệp)" }
}
Get-ChildItem "HKCU:\Software" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "Dung|Dũng" } | ForEach-Object { Note "khoá cài đặt của app còn lại: $($_.Name)" }

Say ""
Say "TỔNG KẾT: $script:fails lỗi"
exit ([int]($script:fails -gt 0))
 -or [long]$parts[2] -ge 999999999) {
      throw "Rollback QA requires a stable numeric previous version"
    }
    $target = "$($parts[0]).$($parts[1]).$([long]$parts[2]+1)"
    $fixtureExe = Join-Path $fixtureRoot "DungOffice.exe"
    Copy-Item -LiteralPath $RecoveryTest -Destination $fixtureExe -ErrorAction Stop
    $fixtureHash = (Get-FileHash -LiteralPath $fixtureExe -Algorithm SHA256).Hash.ToLowerInvariant()
    @{schema=1;application_version=$target;application_sha256=$fixtureHash} |
      ConvertTo-Json | Set-Content -LiteralPath (Join-Path $fixtureRoot "BUILD-INFO.json") -Encoding UTF8
    $iss = Join-Path $fixtureRoot "broken-upgrade.iss"
    @"
[Setup]
AppId=DungOffice-Rollback-QA-Fixture
AppName=DungOffice QA broken upgrade
AppVersion=$target
DefaultDirName={localappdata}\Programs\DungOffice
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
Uninstallable=no
CreateUninstallRegKey=no
DisableDirPage=yes
DisableReadyPage=yes
UsePreviousAppDir=no
CloseApplications=no
RestartApplications=no
OutputDir=$fixtureRoot
OutputBaseFilename=DungOffice-Setup-$target-x64
Compression=lzma2
[Files]
Source: "$fixtureExe"; DestDir: "{app}"; Flags: ignoreversion
Source: "$fixtureRoot\BUILD-INFO.json"; DestDir: "{app}"; Flags: ignoreversion
"@ | Set-Content -LiteralPath $iss -Encoding UTF8
    $iscc = Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"
    & $iscc $iss *>&1 | Tee-Object -FilePath (Join-Path $rollbackReport "fixture-build.log")
    if ($LASTEXITCODE -ne 0) { throw "Broken-upgrade fixture compilation failed" }
    $badSetup = Join-Path $fixtureRoot "DungOffice-Setup-$target-x64.exe"
    $badHash = (Get-FileHash -LiteralPath $badSetup -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant()
    $goodHash = (Get-FileHash -LiteralPath $Setup -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant()
    $runnerArgs = @("--installed-rollback-smoke",$dir1,$previous,$target,$goodHash,$badHash,(Resolve-Path -LiteralPath $Setup).Path,$badSetup)
    $runnerLog = Join-Path $rollbackReport "supervisor.log"
    & $RecoveryTest @runnerArgs *>&1 | Tee-Object -FilePath $runnerLog
    $rollbackCode = $LASTEXITCODE
    Ok ($rollbackCode -eq 0) "[rollback] failed target health triggers actual full previous installer (exit $rollbackCode)"
    Ok ((Test-Path -LiteralPath $keepFile) -and ((Get-FileHash -LiteralPath $keepFile).Hash -eq $keepHash)) "[rollback] user document unchanged"
    Ok ((Get-FileHash -LiteralPath (Join-Path $dir1 "DungOffice.exe") -Algorithm SHA256).Hash.ToLowerInvariant() -eq $buildInfo.application_sha256) "[rollback] actual previous executable restored"
    $txnLine = Select-String -LiteralPath $runnerLog -Pattern '^RECOVERY_QA_TRANSACTION (.+)

# Gỡ
Uninstall "full" $dir1
Ok (-not (Test-Path $uninstKey)) "[full] mục gỡ cài đặt đã xoá"
$left = FileSet $dir1
Ok ($left.Count -eq 0) "[full] thư mục cài sạch sau khi gỡ (còn $($left.Count) tệp)"
$left | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[full] lối tắt Start Menu đã xoá"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[full] lối tắt màn hình nền đã xoá"
Ok (-not (Test-Path "HKCU:\Software\Classes\Applications\DungOffice.exe")) "[full] khoá Applications\DungOffice.exe đã xoá"
foreach ($e in $exts) {
  Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.$e")) "[full] ProgID DungOffice.$e đã xoá"
  Ok (-not (Test-Path "HKCU:\Software\Classes\.$e\OpenWithList\DungOffice.exe")) "[full] .$e\OpenWithList đã xoá"
  $ow = (Get-Item "HKCU:\Software\Classes\.$e\OpenWithProgids" -ErrorAction SilentlyContinue)
  Ok (-not ($ow -and ($ow.GetValueNames() -contains "DungOffice.$e"))) "[full] .$e\OpenWithProgids sạch"
}
foreach ($e in "docx", "xlsx", "pptx") { Ok ((RegDefault "HKCU:\Software\Classes\.$e") -ne "DungOffice.$e") "[full] giá trị mặc định .$e đã gỡ" }
Ok ((RegDefault "HKCU:\Software\Classes\.pdf") -eq "OtherApp.pdf") "[full] .pdf vẫn là OtherApp.pdf sau khi gỡ"
Remove-Item -Recurse -Force "HKCU:\Software\Classes\.pdf" -ErrorAction SilentlyContinue
$afterRemove = Snapshot
$diff = @(Compare-Object $before $afterRemove | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff.Count -eq 0) "[full] không còn khoá registry nào do bộ cài tạo (thừa $($diff.Count))"
$diff | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# ============ Kịch bản 2: tối thiểu (không từ điển), đường dẫn có dấu cách + tiếng Việt, chỉ liên kết .docx ============
$dir2 = Join-Path $env:RUNNER_TEMP "Thư mục có dấu cách\Dũng Office Cài đặt"
$before2 = Snapshot
Install "compact" "main" "startmenu,assoc_docx" $dir2
Ok (Test-Path -LiteralPath "$dir2\DungOffice.exe") "[compact] có DungOffice.exe trong đường dẫn có dấu cách và tiếng Việt: $dir2"
$inst2 = FileSet $dir2
$missing2 = @($srcFiles | Where-Object { $inst2 -notcontains $_ })
Ok ($missing2.Count -eq 0) "[compact] đủ mọi tệp ứng dụng (thiếu $($missing2.Count))"
Ok (-not (Test-Path -LiteralPath "$dir2\dictionaries\vi")) "[compact] KHÔNG có thư mục dictionaries\vi khi không chọn từ điển"
Ok ((@($inst2 | Where-Object { $_ -match '(^|\\)vi[_-][^\\]*\.(dic|aff)$|(^|\\)vi\.(dic|aff)$' })).Count -eq 0) "[compact] không có tệp từ điển vi nào"
$cmd2 = RegDefault "HKCU:\Software\Classes\DungOffice.docx\shell\open\command"
Ok ($cmd2 -eq "`"$dir2\DungOffice.exe`" `"%1`"") "[compact] lệnh mở .docx đúng và có ngoặc kép quanh đường dẫn: $cmd2"
Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.xlsx")) "[compact] không tạo liên kết .xlsx khi không chọn"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[compact] không có lối tắt màn hình nền khi không chọn"
Ok ((LnkTarget $startMenu) -eq "$dir2\DungOffice.exe") "[compact] lối tắt Start Menu trỏ đúng đường dẫn có dấu: $(LnkTarget $startMenu)"
# Mô phỏng Explorer: chạy đúng lệnh trong registry với tệp .docx
if ($cmd2) {
  $exe2 = "$dir2\DungOffice.exe"
  RunInstalledApp "compact" $exe2
}
Uninstall "compact" $dir2
Ok (-not (Test-Path $uninstKey)) "[compact] mục gỡ cài đặt đã xoá"
$left2 = FileSet $dir2
Ok ($left2.Count -eq 0) "[compact] thư mục cài sạch sau khi gỡ (còn $($left2.Count) tệp)"
$left2 | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[compact] lối tắt Start Menu đã xoá"
$diff2 = @(Compare-Object $before2 (Snapshot) | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff2.Count -eq 0) "[compact] không còn khoá registry thừa ($($diff2.Count))"
$diff2 | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# Dữ liệu người dùng cố ý để lại (cài đặt, bản phục hồi...)
foreach ($d in (Join-Path $env:APPDATA "DungOffice"), (Join-Path $env:LOCALAPPDATA "DungOffice"), (Join-Path $env:APPDATA "Dung Office")) {
  if (Test-Path -LiteralPath $d) { Note "dữ liệu người dùng còn lại sau khi gỡ (bộ cài không xoá, có chủ ý?): $d ($(@(Get-ChildItem -LiteralPath $d -Recurse -File -ErrorAction SilentlyContinue).Count) tệp)" }
}
Get-ChildItem "HKCU:\Software" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "Dung|Dũng" } | ForEach-Object { Note "khoá cài đặt của app còn lại: $($_.Name)" }

Say ""
Say "TỔNG KẾT: $script:fails lỗi"
exit ([int]($script:fails -gt 0))
 | Select-Object -Last 1
    if ($txnLine) {
      $txnPath = $txnLine.Matches[0].Groups[1].Value
      foreach ($name in @("result.json","install.claim","rollback.claim","setup-$previous.log","setup-$target.log")) {
        $source = Join-Path $txnPath $name
        if (Test-Path -LiteralPath $source -PathType Leaf) { Copy-Item -LiteralPath $source -Destination $rollbackReport -Force }
      }
    }
  } catch {
    Ok $false "[rollback] $($_.Exception.Message)"
  } finally {
    # Only remove the random CI-only fixture directory, never the installation.
    if (Test-Path -LiteralPath $fixtureRoot) { Remove-Item -LiteralPath $fixtureRoot -Recurse -Force -ErrorAction SilentlyContinue }
  }
}
Remove-Item -LiteralPath $keepFile -ErrorAction SilentlyContinue

# Gỡ
Uninstall "full" $dir1
Ok (-not (Test-Path $uninstKey)) "[full] mục gỡ cài đặt đã xoá"
$left = FileSet $dir1
Ok ($left.Count -eq 0) "[full] thư mục cài sạch sau khi gỡ (còn $($left.Count) tệp)"
$left | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[full] lối tắt Start Menu đã xoá"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[full] lối tắt màn hình nền đã xoá"
Ok (-not (Test-Path "HKCU:\Software\Classes\Applications\DungOffice.exe")) "[full] khoá Applications\DungOffice.exe đã xoá"
foreach ($e in $exts) {
  Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.$e")) "[full] ProgID DungOffice.$e đã xoá"
  Ok (-not (Test-Path "HKCU:\Software\Classes\.$e\OpenWithList\DungOffice.exe")) "[full] .$e\OpenWithList đã xoá"
  $ow = (Get-Item "HKCU:\Software\Classes\.$e\OpenWithProgids" -ErrorAction SilentlyContinue)
  Ok (-not ($ow -and ($ow.GetValueNames() -contains "DungOffice.$e"))) "[full] .$e\OpenWithProgids sạch"
}
foreach ($e in "docx", "xlsx", "pptx") { Ok ((RegDefault "HKCU:\Software\Classes\.$e") -ne "DungOffice.$e") "[full] giá trị mặc định .$e đã gỡ" }
Ok ((RegDefault "HKCU:\Software\Classes\.pdf") -eq "OtherApp.pdf") "[full] .pdf vẫn là OtherApp.pdf sau khi gỡ"
Remove-Item -Recurse -Force "HKCU:\Software\Classes\.pdf" -ErrorAction SilentlyContinue
$afterRemove = Snapshot
$diff = @(Compare-Object $before $afterRemove | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff.Count -eq 0) "[full] không còn khoá registry nào do bộ cài tạo (thừa $($diff.Count))"
$diff | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# ============ Kịch bản 2: tối thiểu (không từ điển), đường dẫn có dấu cách + tiếng Việt, chỉ liên kết .docx ============
$dir2 = Join-Path $env:RUNNER_TEMP "Thư mục có dấu cách\Dũng Office Cài đặt"
$before2 = Snapshot
Install "compact" "main" "startmenu,assoc_docx" $dir2
Ok (Test-Path -LiteralPath "$dir2\DungOffice.exe") "[compact] có DungOffice.exe trong đường dẫn có dấu cách và tiếng Việt: $dir2"
$inst2 = FileSet $dir2
$missing2 = @($srcFiles | Where-Object { $inst2 -notcontains $_ })
Ok ($missing2.Count -eq 0) "[compact] đủ mọi tệp ứng dụng (thiếu $($missing2.Count))"
Ok (-not (Test-Path -LiteralPath "$dir2\dictionaries\vi")) "[compact] KHÔNG có thư mục dictionaries\vi khi không chọn từ điển"
Ok ((@($inst2 | Where-Object { $_ -match '(^|\\)vi[_-][^\\]*\.(dic|aff)$|(^|\\)vi\.(dic|aff)$' })).Count -eq 0) "[compact] không có tệp từ điển vi nào"
$cmd2 = RegDefault "HKCU:\Software\Classes\DungOffice.docx\shell\open\command"
Ok ($cmd2 -eq "`"$dir2\DungOffice.exe`" `"%1`"") "[compact] lệnh mở .docx đúng và có ngoặc kép quanh đường dẫn: $cmd2"
Ok (-not (Test-Path "HKCU:\Software\Classes\DungOffice.xlsx")) "[compact] không tạo liên kết .xlsx khi không chọn"
Ok (-not (Test-Path -LiteralPath $desktopLnk)) "[compact] không có lối tắt màn hình nền khi không chọn"
Ok ((LnkTarget $startMenu) -eq "$dir2\DungOffice.exe") "[compact] lối tắt Start Menu trỏ đúng đường dẫn có dấu: $(LnkTarget $startMenu)"
# Mô phỏng Explorer: chạy đúng lệnh trong registry với tệp .docx
if ($cmd2) {
  $exe2 = "$dir2\DungOffice.exe"
  RunInstalledApp "compact" $exe2
}
Uninstall "compact" $dir2
Ok (-not (Test-Path $uninstKey)) "[compact] mục gỡ cài đặt đã xoá"
$left2 = FileSet $dir2
Ok ($left2.Count -eq 0) "[compact] thư mục cài sạch sau khi gỡ (còn $($left2.Count) tệp)"
$left2 | Select-Object -First 20 | ForEach-Object { Say "    còn lại: $_" }
Ok (-not (Test-Path -LiteralPath $startMenu)) "[compact] lối tắt Start Menu đã xoá"
$diff2 = @(Compare-Object $before2 (Snapshot) | Where-Object { $_.SideIndicator -eq "=>" } | ForEach-Object { $_.InputObject })
Ok ($diff2.Count -eq 0) "[compact] không còn khoá registry thừa ($($diff2.Count))"
$diff2 | Select-Object -First 20 | ForEach-Object { Say "    thừa: $_" }

# Dữ liệu người dùng cố ý để lại (cài đặt, bản phục hồi...)
foreach ($d in (Join-Path $env:APPDATA "DungOffice"), (Join-Path $env:LOCALAPPDATA "DungOffice"), (Join-Path $env:APPDATA "Dung Office")) {
  if (Test-Path -LiteralPath $d) { Note "dữ liệu người dùng còn lại sau khi gỡ (bộ cài không xoá, có chủ ý?): $d ($(@(Get-ChildItem -LiteralPath $d -Recurse -File -ErrorAction SilentlyContinue).Count) tệp)" }
}
Get-ChildItem "HKCU:\Software" -ErrorAction SilentlyContinue | Where-Object { $_.Name -match "Dung|Dũng" } | ForEach-Object { Note "khoá cài đặt của app còn lại: $($_.Name)" }

Say ""
Say "TỔNG KẾT: $script:fails lỗi"
exit ([int]($script:fails -gt 0))
