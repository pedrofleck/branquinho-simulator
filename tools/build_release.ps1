<#
.SYNOPSIS
    Compila o simulador em modo Release estatico e gera o pacote .zip minimo para distribuicao.

.EXAMPLE
    .\tools\build_release.ps1 -Version "0.1.0-alpha.1"
#>
param(
    [string]$Version = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $RepoRoot

if (-not (Get-Command mingw32-make -ErrorAction SilentlyContinue)) {
    foreach ($cand in @("C:\msys64\ucrt64\bin", "C:\Dev\msys64\ucrt64\bin", "C:\msys64\mingw64\bin", "C:\Dev\msys64\mingw64\bin")) {
        if (Test-Path (Join-Path $cand "mingw32-make.exe")) {
            $env:Path = "$cand;$env:Path"
            break
        }
    }
}

if ([string]::IsNullOrWhiteSpace($Version)) {
    $gitTag = (& git describe --tags --exact-match 2>$null)
    if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($gitTag)) {
        $Version = $gitTag.TrimStart("v")
    } else {
        $Version = "0.1.0-alpha.1"
    }
}

$BuildDir   = Join-Path $RepoRoot "build\release"
$ExePath    = Join-Path $RepoRoot "bin\Release\main.exe"
$PkgName    = "Branquinho-v$Version-win64"
$DistRoot   = Join-Path $RepoRoot "dist"
$StageDir   = Join-Path $DistRoot $PkgName
$ZipPath    = Join-Path $DistRoot "$PkgName.zip"

if (-not $SkipBuild) {
    Write-Host "[1/4] Configurando CMake (Release estatico GUI + strip)..." -ForegroundColor Cyan
    $jobs = [Math]::Max(1, [int]$env:NUMBER_OF_PROCESSORS)
    & cmake -S $RepoRoot -B $BuildDir -G "MinGW Makefiles" `
        -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_EXE_LINKER_FLAGS=-static -static-libgcc -static-libstdc++ -mwindows -s"
    if ($LASTEXITCODE -ne 0) { throw "Falha na configuracao do CMake." }

    Write-Host "[2/4] Compilando main.exe ($jobs threads)..." -ForegroundColor Cyan
    & cmake --build $BuildDir -j $jobs
    if ($LASTEXITCODE -ne 0) { throw "Falha na compilacao." }
}

if (-not (Test-Path $ExePath)) {
    throw "Executavel nao encontrado em: $ExePath"
}

Write-Host "[3/4] Montando pasta de release (somente arquivos de runtime)..." -ForegroundColor Cyan
if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
if (Test-Path $ZipPath)  { Remove-Item $ZipPath -Force }

$StageBin     = Join-Path $StageDir "bin\Release"
$StageShaders = Join-Path $StageDir "src\shaders"
$StageData    = Join-Path $StageDir "data"

New-Item -ItemType Directory -Force -Path $StageBin, $StageShaders, $StageData | Out-Null

Copy-Item $ExePath -Destination $StageBin
Copy-Item (Join-Path $RepoRoot "src\shaders\*.glsl") -Destination $StageShaders

if (Test-Path (Join-Path $RepoRoot "README.md")) {
    Copy-Item (Join-Path $RepoRoot "README.md") -Destination $StageDir
}

$LauncherSrc = Join-Path $PSScriptRoot "win_launcher.c"
$LauncherExe = Join-Path $StageDir "Branquinho.exe"
& gcc -O2 -Wall -mwindows -s -static $LauncherSrc -o $LauncherExe
if ($LASTEXITCODE -ne 0) { throw "Falha ao compilar Branquinho.exe." }

$DataRoot = Join-Path $RepoRoot "data"
$ExcludedExtensions = @(".blend", ".blend1", ".psd", ".exr", ".fbx", ".zip", ".rar", ".o3d")
$ExcludedDirRegex   = '\\(test-terrain|backup_mats|duck\\source|branquinho_v2\\Model)(\\|$)'
$ExcludedRelPaths   = @(
    "vale.png",
    "vale_backup.png",
    "vale_processed_backup.png",
    "vale_processed.pre_dam_lift.png",
    "vale_processed.pre_editor.png",
    "terrain\osm_cache.json",
    "terrain\valid_mask.png",
    "terrain\trees_base.txt",
    "terrain\instances.json",
    "textures\FONTES.txt"
)

$allDataFiles = Get-ChildItem $DataRoot -Recurse -File
$copiedCount  = 0
$skippedBytes = 0L

foreach ($file in $allDataFiles) {
    $rel = $file.FullName.Substring($DataRoot.Length).TrimStart('\')
    $ext = $file.Extension.ToLowerInvariant()

    $skip = $false
    if ($ExcludedExtensions -contains $ext) { $skip = $true }
    elseif ($file.FullName -match $ExcludedDirRegex) { $skip = $true }
    elseif ($ExcludedRelPaths -ccontains $rel) { $skip = $true }
    elseif ($file.Name -match '\.(backup|pre_)|_preview\.png$') { $skip = $true }

    if ($skip) {
        $skippedBytes += $file.Length
        continue
    }

    $destFile = Join-Path $StageData $rel
    $destDir  = Split-Path $destFile -Parent
    if (-not (Test-Path $destDir)) {
        New-Item -ItemType Directory -Force -Path $destDir | Out-Null
    }
    Copy-Item $file.FullName -Destination $destFile
    $copiedCount++
}

Write-Host "[4/4] Compactando $ZipPath (Compressao Optimal)..." -ForegroundColor Cyan
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $StageDir,
    $ZipPath,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $true
)

$stageMB   = (Get-ChildItem $StageDir -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1MB
$zipMB     = (Get-Item $ZipPath).Length / 1MB
$skippedMB = $skippedBytes / 1MB

Write-Host ""
Write-Host "Release gerado com sucesso!" -ForegroundColor Green
Write-Host ("  Versao:           v{0}" -f $Version)
Write-Host ("  Arquivos em data: {0} copiados ({1:N1} MB descartados)" -f $copiedCount, $skippedMB)
Write-Host ("  Pasta descompr.:  {0:N1} MB" -f $stageMB)
Write-Host ("  Arquivo .zip:     {0} ({1:N1} MB)" -f $ZipPath, $zipMB)
