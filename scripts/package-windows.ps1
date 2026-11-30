<#
.SYNOPSIS  Gom ứng dụng + Qt + runtime engine thành thư mục chạy được (dist\DungOffice).
#>
param(
  [Parameter(Mandatory = $true)][string]$BuildDir,
  [Parameter(Mandatory = $true)][string]$EngineDir,
  [Parameter(Mandatory = $true)][string]$QtDir,
  [Parameter(Mandatory = $true)][string]$OutDir,
  [string]$QpdfDir = "",
  [string]$PdfiumDir = "",
  [string]$OcrDir = "",
  # Thư mục chứa từ điển tiếng Việt đã tải (scripts\fetch-dict-vi.ps1). Từ điển là thành phần GPL RIÊNG:
  # được dựng ở <OutDir>\dict-vi (ngoài thư mục ứng dụng) để bộ cài đóng thành thành phần tuỳ chọn.
  [string]$DictViDir = ""
)
$ErrorActionPreference = "Stop"
$app = Join-Path $OutDir "DungOffice"
if (Test-Path $app) { Remove-Item -Recurse -Force $app }
New-Item -ItemType Directory -Force -Path $app | Out-Null

# Đích của target DungOffice nằm trong thư mục con app\ của thư mục build (xem app/CMakeLists.txt)
$exe = Join-Path $BuildDir "app\DungOffice.exe"
if (-not (Test-Path $exe)) { $exe = Join-Path $BuildDir "DungOffice.exe" }
if (-not (Test-Path $exe)) { throw "Không tìm thấy DungOffice.exe trong $BuildDir" }
Copy-Item $exe $app
if ($PdfiumDir) {
  $sdk = (Resolve-Path $PdfiumDir).Path
  $verified = Get-Content (Join-Path $sdk "verified-source.json") -Raw | ConvertFrom-Json
  $dll = Join-Path $sdk "bin\pdfium.dll"
  if (-not (Test-Path $dll) -or $verified.tag -ne "chromium/8179" -or $verified.digest -notmatch '^sha256:[0-9a-f]{64}$') { throw "Thiếu SDK PDFium đã xác minh" }
  $built = Join-Path (Split-Path $exe) "pdfium.dll"
  if (-not (Test-Path $built) -or (Get-FileHash $built).Hash -ne (Get-FileHash $dll).Hash) { throw "DLL PDFium không khớp bản build" }
  Copy-Item $dll $app
  $notices = Join-Path $app "pdfium-notices"
  New-Item -ItemType Directory -Force $notices | Out-Null
  Copy-Item (Join-Path $sdk "verified-source.json") $notices
  foreach ($name in $verified.license_files) {
    $target = Join-Path $notices $name
    New-Item -ItemType Directory -Force (Split-Path $target) | Out-Null
    Copy-Item (Join-Path $sdk $name) $target
  }
}
& (Join-Path $QtDir "bin\windeployqt.exe") --release --no-translations --no-system-d3d-compiler `
   --no-opengl-sw --no-compiler-runtime (Join-Path $app "DungOffice.exe")
if ($LASTEXITCODE) { throw "windeployqt lỗi" }

# Ship the actual native PPTX renderer alongside the editor, isolated from
# LibreOffice and the editor's Qt DLL search path. Never silently omit it in CI.
$nativeExe = Join-Path $BuildDir "dung-pptnativeprobe.exe"
if (Test-Path -LiteralPath $nativeExe -PathType Leaf) {
  $nativeDir = Join-Path $app "ppt-native"
  New-Item -ItemType Directory -Force -Path $nativeDir | Out-Null
  Copy-Item -LiteralPath $nativeExe -Destination $nativeDir
  & (Join-Path $QtDir "bin\windeployqt.exe") --release --no-translations (Join-Path $nativeDir "dung-pptnativeprobe.exe")
  if ($LASTEXITCODE) { throw "windeployqt native PPTX failed" }
  $nativeSha = (& git -C "$PSScriptRoot\.." rev-parse HEAD).Trim()
  if ($LASTEXITCODE -ne 0 -or $nativeSha -notmatch '^[0-9a-f]{40}

# Project avatars use bundled WebP. Ensure the release has its decoder even
# when windeployqt's dependency scan does not infer dynamically loaded codecs.
$webp = Join-Path $QtDir "plugins\imageformats\qwebp.dll"
if (-not (Test-Path $webp)) { throw "Thiếu Qt Image Formats (qwebp.dll); cài module qtimageformats." }
$imgPlugins = Join-Path $app "imageformats"
New-Item -ItemType Directory -Force -Path $imgPlugins | Out-Null
Copy-Item $webp (Join-Path $imgPlugins "qwebp.dll") -Force


# C++ runtime đặt cạnh ứng dụng (không cần cài VC++ Redistributable, không cần quyền admin)
if ($env:VCToolsRedistDir) {
  $crt = Get-ChildItem -Path (Join-Path $env:VCToolsRedistDir "x64") -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
  if ($crt) { Copy-Item (Join-Path $crt.FullName "*.dll") $app }
}

Write-Host "Sao chép engine…"
Copy-Item -Recurse $EngineDir (Join-Path $app "engine")
if ($crt) {
  foreach ($d in Get-ChildItem (Join-Path $crt.FullName "*.dll")) {
    $dst = Join-Path $app "engine\program\$($d.Name)"
    if (-not (Test-Path $dst)) { Copy-Item $d.FullName $dst }
  }
}

# qpdf (Apache-2.0) cho Công cụ PDF: đặt trong qpdf\ cạnh DungOffice.exe
if ($QpdfDir -and (Test-Path (Join-Path $QpdfDir "qpdf.exe"))) {
  Copy-Item -Recurse $QpdfDir (Join-Path $app "qpdf")
} else { Write-Warning "Không có qpdf: Công cụ PDF sẽ báo thiếu thành phần." }

$root = Resolve-Path "$PSScriptRoot\.."
if ($OcrDir) {
  python (Join-Path $PSScriptRoot "build-ocr-windows.py") $OcrDir --verify
  if ($LASTEXITCODE) { throw "Gói OCR chưa xác minh" }
  Copy-Item -Recurse $OcrDir (Join-Path $app "tesseract")
  python (Join-Path $PSScriptRoot "build-ocr-windows.py") (Join-Path $app "tesseract") --verify
  if ($LASTEXITCODE) { throw "Gói OCR đóng gói không hợp lệ" }
} elseif ($env:GITHUB_ACTIONS -eq "true") {
  throw "Thiếu OCR offline Windows"
}

# --- Từ điển tiếng Việt (GPL): KHÔNG để lẫn trong engine/ứng dụng ---
# 1) Gỡ mọi từ điển tiếng Việt nếu bản engine có sẵn (tránh phân phối dữ liệu GPL không tách bạch trong thư mục engine).
$removed = @()
$engineDir = Join-Path $app "engine"
foreach ($d in @(Get-ChildItem $engineDir -Recurse -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "dict-vi*" })) {
  $removed += $d.FullName.Substring($app.Length + 1); Remove-Item -Recurse -Force $d.FullName
}
foreach ($f in @(Get-ChildItem $engineDir -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^(vi[_-][A-Za-z]*|vi)\.(dic|aff)$' })) {
  $removed += $f.FullName.Substring($app.Length + 1); Remove-Item -Force $f.FullName
}
$dictOut = Join-Path $OutDir "dict-vi"
if (Test-Path $dictOut) { Remove-Item -Recurse -Force $dictOut }
if ($DictViDir -and (Test-Path (Join-Path $DictViDir "vi-DauMoi.dic"))) {
  New-Item -ItemType Directory -Force -Path $dictOut | Out-Null
  Copy-Item (Join-Path $DictViDir "*") $dictOut
  Copy-Item (Join-Path $root "third_party\dict-vi\*") $dictOut   # GPL-2.0.txt, GPL-3.0.txt, NOTICE-vi.txt
  Write-Host "Từ điển tiếng Việt (thành phần riêng): $dictOut"
} else { Write-Warning "Không có từ điển tiếng Việt: bộ cài sẽ không có thành phần này." }
$removed | Set-Content -Encoding UTF8 (Join-Path $OutDir "dict-vi-removed-from-engine.txt")
Write-Host ("Từ điển tiếng Việt gỡ khỏi engine: {0} mục" -f $removed.Count)
# Gói mẫu đi kèm: ứng dụng tự cài vào thư mục dữ liệu người dùng khi chạy lần đầu (hoặc khi gói mới hơn)
if (Test-Path (Join-Path $root "templates")) { Copy-Item -Recurse (Join-Path $root "templates") (Join-Path $app "templates") }
python (Join-Path $PSScriptRoot "build-ppt-animations.py") (Join-Path $app "templates")
if ($LASTEXITCODE) { throw "Không tạo được mẫu PowerPoint có hoạt ảnh" }
python (Join-Path $PSScriptRoot "build-ppt-animations.py") (Join-Path $app "templates") --verify
if ($LASTEXITCODE) { throw "Mẫu PowerPoint có hoạt ảnh không qua kiểm tra" }
python (Join-Path $PSScriptRoot "build-word-layouts.py") (Join-Path $app "templates\WORD_LAYOUTS")
if ($LASTEXITCODE) { throw "Không tạo được mẫu bố cục Word" }
Copy-Item (Join-Path $root "LICENSE") $app
Copy-Item (Join-Path $root "THIRD_PARTY_NOTICES.md") $app
Copy-Item (Join-Path $root "third_party\miniz\LICENSE") (Join-Path $app "LICENSE-miniz.txt")
Copy-Item (Join-Path $root "third_party\levenshtein\LICENSE") (Join-Path $app "LICENSE-levenshtein.txt")
Copy-Item (Join-Path $root "third_party\tinyxml2\LICENSE.txt") (Join-Path $app "LICENSE-tinyxml2.txt")

# The Basic Windows CI requires PDF preview and qpdf. Fail before producing
# an installer if packaging omitted a required component.
if ($env:GITHUB_ACTIONS -eq "true") {
  foreach ($relative in "DungOffice.exe","Qt6Core.dll","Qt6Widgets.dll","Qt6PrintSupport.dll","Qt6Pdf.dll","platforms\qwindows.dll","engine\program\mergedlo.dll","qpdf\qpdf.exe","LICENSE","THIRD_PARTY_NOTICES.md","LICENSE-miniz.txt","LICENSE-levenshtein.txt","LICENSE-tinyxml2.txt") {
    $path = Join-Path $app $relative
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Thiếu thành phần Basic: $relative" }
  }
}
$builtSha = (& git -C $root rev-parse HEAD 2>$null)
if ($LASTEXITCODE -ne 0) { $builtSha = "" }
$builtSha = ([string]$builtSha).Trim()
if ($env:GITHUB_ACTIONS -eq "true" -and ($builtSha -notmatch '^[0-9a-f]{40}$' -or $builtSha -ne $env:GITHUB_SHA)) {
  throw "Không xác minh được commit thực tế của bộ cài"
}
$manifest = [ordered]@{
  schema = 1
  checkout_sha = $builtSha
  run_id = [string]$env:GITHUB_RUN_ID
  engine_tag = [string]$env:ENGINE_TAG
  application_sha256 = (Get-FileHash -LiteralPath (Join-Path $app "DungOffice.exe") -Algorithm SHA256).Hash.ToLowerInvariant()
}
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $app "BUILD-INFO.json") -Encoding UTF8
Write-Host "BUILD-INFO: checkout=$builtSha, run=$($manifest.run_id), exe=$($manifest.application_sha256)"
$size = (Get-ChildItem $app -Recurse | Measure-Object -Property Length -Sum).Sum / 1MB
Write-Host ("Thư mục chạy được: {0}  ({1:N0} MB)" -f $app, $size)
) { throw "Cannot identify native PPTX build" }
  $nativeSha | Set-Content -LiteralPath (Join-Path $nativeDir "BUILD-COMMIT.txt") -Encoding ASCII
  foreach ($relative in "dung-pptnativeprobe.exe","Qt6Quick.dll","Qt6Core.dll","platforms\qwindows.dll","BUILD-COMMIT.txt") {
    if (-not (Test-Path -LiteralPath (Join-Path $nativeDir $relative) -PathType Leaf)) { throw "Missing native PPTX component: $relative" }
  }
} elseif ($env:GITHUB_ACTIONS -eq "true") {
  throw "Native PPTX renderer missing: build with DUNG_BUILD_PPT_NATIVE_PROBE=ON"
} else {
  Write-Warning "Native PPTX renderer was not built; this local package uses the legacy player."
}


# Project avatars use bundled WebP. Ensure the release has its decoder even
# when windeployqt's dependency scan does not infer dynamically loaded codecs.
$webp = Join-Path $QtDir "plugins\imageformats\qwebp.dll"
if (-not (Test-Path $webp)) { throw "Thiếu Qt Image Formats (qwebp.dll); cài module qtimageformats." }
$imgPlugins = Join-Path $app "imageformats"
New-Item -ItemType Directory -Force -Path $imgPlugins | Out-Null
Copy-Item $webp (Join-Path $imgPlugins "qwebp.dll") -Force


# C++ runtime đặt cạnh ứng dụng (không cần cài VC++ Redistributable, không cần quyền admin)
if ($env:VCToolsRedistDir) {
  $crt = Get-ChildItem -Path (Join-Path $env:VCToolsRedistDir "x64") -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
  if ($crt) { Copy-Item (Join-Path $crt.FullName "*.dll") $app }
}

Write-Host "Sao chép engine…"
Copy-Item -Recurse $EngineDir (Join-Path $app "engine")
if ($crt) {
  foreach ($d in Get-ChildItem (Join-Path $crt.FullName "*.dll")) {
    $dst = Join-Path $app "engine\program\$($d.Name)"
    if (-not (Test-Path $dst)) { Copy-Item $d.FullName $dst }
  }
}

# qpdf (Apache-2.0) cho Công cụ PDF: đặt trong qpdf\ cạnh DungOffice.exe
if ($QpdfDir -and (Test-Path (Join-Path $QpdfDir "qpdf.exe"))) {
  Copy-Item -Recurse $QpdfDir (Join-Path $app "qpdf")
} else { Write-Warning "Không có qpdf: Công cụ PDF sẽ báo thiếu thành phần." }

$root = Resolve-Path "$PSScriptRoot\.."
if ($OcrDir) {
  python (Join-Path $PSScriptRoot "build-ocr-windows.py") $OcrDir --verify
  if ($LASTEXITCODE) { throw "Gói OCR chưa xác minh" }
  Copy-Item -Recurse $OcrDir (Join-Path $app "tesseract")
  python (Join-Path $PSScriptRoot "build-ocr-windows.py") (Join-Path $app "tesseract") --verify
  if ($LASTEXITCODE) { throw "Gói OCR đóng gói không hợp lệ" }
} elseif ($env:GITHUB_ACTIONS -eq "true") {
  throw "Thiếu OCR offline Windows"
}

# --- Từ điển tiếng Việt (GPL): KHÔNG để lẫn trong engine/ứng dụng ---
# 1) Gỡ mọi từ điển tiếng Việt nếu bản engine có sẵn (tránh phân phối dữ liệu GPL không tách bạch trong thư mục engine).
$removed = @()
$engineDir = Join-Path $app "engine"
foreach ($d in @(Get-ChildItem $engineDir -Recurse -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like "dict-vi*" })) {
  $removed += $d.FullName.Substring($app.Length + 1); Remove-Item -Recurse -Force $d.FullName
}
foreach ($f in @(Get-ChildItem $engineDir -Recurse -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '^(vi[_-][A-Za-z]*|vi)\.(dic|aff)$' })) {
  $removed += $f.FullName.Substring($app.Length + 1); Remove-Item -Force $f.FullName
}
$dictOut = Join-Path $OutDir "dict-vi"
if (Test-Path $dictOut) { Remove-Item -Recurse -Force $dictOut }
if ($DictViDir -and (Test-Path (Join-Path $DictViDir "vi-DauMoi.dic"))) {
  New-Item -ItemType Directory -Force -Path $dictOut | Out-Null
  Copy-Item (Join-Path $DictViDir "*") $dictOut
  Copy-Item (Join-Path $root "third_party\dict-vi\*") $dictOut   # GPL-2.0.txt, GPL-3.0.txt, NOTICE-vi.txt
  Write-Host "Từ điển tiếng Việt (thành phần riêng): $dictOut"
} else { Write-Warning "Không có từ điển tiếng Việt: bộ cài sẽ không có thành phần này." }
$removed | Set-Content -Encoding UTF8 (Join-Path $OutDir "dict-vi-removed-from-engine.txt")
Write-Host ("Từ điển tiếng Việt gỡ khỏi engine: {0} mục" -f $removed.Count)
# Gói mẫu đi kèm: ứng dụng tự cài vào thư mục dữ liệu người dùng khi chạy lần đầu (hoặc khi gói mới hơn)
if (Test-Path (Join-Path $root "templates")) { Copy-Item -Recurse (Join-Path $root "templates") (Join-Path $app "templates") }
python (Join-Path $PSScriptRoot "build-ppt-animations.py") (Join-Path $app "templates")
if ($LASTEXITCODE) { throw "Không tạo được mẫu PowerPoint có hoạt ảnh" }
python (Join-Path $PSScriptRoot "build-ppt-animations.py") (Join-Path $app "templates") --verify
if ($LASTEXITCODE) { throw "Mẫu PowerPoint có hoạt ảnh không qua kiểm tra" }
python (Join-Path $PSScriptRoot "build-word-layouts.py") (Join-Path $app "templates\WORD_LAYOUTS")
if ($LASTEXITCODE) { throw "Không tạo được mẫu bố cục Word" }
Copy-Item (Join-Path $root "LICENSE") $app
Copy-Item (Join-Path $root "THIRD_PARTY_NOTICES.md") $app
Copy-Item (Join-Path $root "third_party\miniz\LICENSE") (Join-Path $app "LICENSE-miniz.txt")
Copy-Item (Join-Path $root "third_party\levenshtein\LICENSE") (Join-Path $app "LICENSE-levenshtein.txt")
Copy-Item (Join-Path $root "third_party\tinyxml2\LICENSE.txt") (Join-Path $app "LICENSE-tinyxml2.txt")

# The Basic Windows CI requires PDF preview and qpdf. Fail before producing
# an installer if packaging omitted a required component.
if ($env:GITHUB_ACTIONS -eq "true") {
  foreach ($relative in "DungOffice.exe","Qt6Core.dll","Qt6Widgets.dll","Qt6PrintSupport.dll","Qt6Pdf.dll","platforms\qwindows.dll","engine\program\mergedlo.dll","qpdf\qpdf.exe","LICENSE","THIRD_PARTY_NOTICES.md","LICENSE-miniz.txt","LICENSE-levenshtein.txt","LICENSE-tinyxml2.txt") {
    $path = Join-Path $app $relative
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Thiếu thành phần Basic: $relative" }
  }
}
$builtSha = (& git -C $root rev-parse HEAD 2>$null)
if ($LASTEXITCODE -ne 0) { $builtSha = "" }
$builtSha = ([string]$builtSha).Trim()
if ($env:GITHUB_ACTIONS -eq "true" -and ($builtSha -notmatch '^[0-9a-f]{40}$' -or $builtSha -ne $env:GITHUB_SHA)) {
  throw "Không xác minh được commit thực tế của bộ cài"
}
$manifest = [ordered]@{
  schema = 1
  checkout_sha = $builtSha
  run_id = [string]$env:GITHUB_RUN_ID
  engine_tag = [string]$env:ENGINE_TAG
  application_sha256 = (Get-FileHash -LiteralPath (Join-Path $app "DungOffice.exe") -Algorithm SHA256).Hash.ToLowerInvariant()
}
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $app "BUILD-INFO.json") -Encoding UTF8
Write-Host "BUILD-INFO: checkout=$builtSha, run=$($manifest.run_id), exe=$($manifest.application_sha256)"
$size = (Get-ChildItem $app -Recurse | Measure-Object -Property Length -Sum).Sum / 1MB
Write-Host ("Thư mục chạy được: {0}  ({1:N0} MB)" -f $app, $size)
