# download_imgui.ps1
# Downloads ALL ImGui source files needed to compile RexExecutor
# Run from the RexCPP folder - or BUILD_ME.bat runs it automatically

$ErrorActionPreference = "Stop"
$base   = "https://raw.githubusercontent.com/ocornut/imgui/master"
$outDir = Join-Path $PSScriptRoot "executor\src\imgui"

if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir | Out-Null
}

# Core ImGui files
$coreFiles = @(
    "imgui.h",
    "imgui.cpp",
    "imgui_draw.cpp",
    "imgui_tables.cpp",
    "imgui_widgets.cpp",
    "imgui_internal.h",
    "imconfig.h",
    "imstb_rectpack.h",
    "imstb_textedit.h",
    "imstb_truetype.h"
)

# Backend files (in backends/ subfolder on GitHub)
$backendFiles = @(
    "backends/imgui_impl_win32.h",
    "backends/imgui_impl_win32.cpp",
    "backends/imgui_impl_dx11.h",
    "backends/imgui_impl_dx11.cpp"
)

foreach ($f in $coreFiles) {
    $dest = Join-Path $outDir (Split-Path $f -Leaf)
    Write-Host "  Downloading $f..."
    Invoke-WebRequest -Uri "$base/$f" -OutFile $dest -UseBasicParsing
}

foreach ($f in $backendFiles) {
    $leaf = Split-Path $f -Leaf
    $dest = Join-Path $outDir $leaf
    Write-Host "  Downloading $leaf..."
    Invoke-WebRequest -Uri "$base/$f" -OutFile $dest -UseBasicParsing
}

Write-Host "  ImGui download complete."
