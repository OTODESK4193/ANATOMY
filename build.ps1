<#
.SYNOPSIS
  ANATOMY 自動バージョンアップ・ビルド・Common Files コピースクリプト
.DESCRIPTION
  - VERSION ファイルを読み取り、デフォルトでパッチバージョンを +1 (1.3.0 -> 1.3.1 -> 1.3.2 ...)
  - VST3 / Standalone の両ターゲットをビルド
  - ビルド失敗時は VERSION を自動でロールバック
  - 成功時は dist/latest へコピーし、C:\Program Files\Common Files\VST3\ANATOMY.vst3 へクリーンコピー
.EXAMPLE
  .\build.ps1 -NoBump         # 初回 V1.3.0 のままビルド
  .\build.ps1                 # パッチ自動インクリメントしてビルド (1.3.1, 1.3.2 ...)
  .\build.ps1 -SkipCopy       # Common Files コピーをスキップ
  .\build.ps1 -SetVersion 1.3.0
#>
param(
    [switch]$NoBump,
    [string]$SetVersion = "",
    [switch]$SkipCopy,
    [string]$BuildDir = "out\build\x64-Release",
    [string]$Vst3DestDir = "C:\Program Files\Common Files\VST3"
)

$ErrorActionPreference = "Stop"

$RootDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$VersionFile = Join-Path $RootDir "VERSION"
$FullBuildDir = Join-Path $RootDir $BuildDir

if (-not (Test-Path $VersionFile)) {
    throw "VERSION file not found: $VersionFile"
}

$OldVersion = (Get-Content -Raw $VersionFile).Trim()
if ($OldVersion -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
    throw "Invalid VERSION format '$OldVersion'. Expected MAJOR.MINOR.PATCH (e.g. 1.3.0)"
}

$Major = [int]$Matches[1]
$Minor = [int]$Matches[2]
$Patch = [int]$Matches[3]

if ($SetVersion -ne "") {
    if ($SetVersion -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
        throw "Invalid -SetVersion '$SetVersion'. Expected MAJOR.MINOR.PATCH"
    }
    $NewVersion = $SetVersion
}
elseif ($NoBump) {
    $NewVersion = $OldVersion
}
else {
    $Patch++
    $NewVersion = "$Major.$Minor.$Patch"
}

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host " ANATOMY Build Pipeline  |  V$OldVersion -> V$NewVersion" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# VERSION ファイルを更新（失敗時は finally でロールバック）
$VersionChanged = ($NewVersion -ne $OldVersion)
if ($VersionChanged) {
    [System.IO.File]::WriteAllText($VersionFile, "$NewVersion`n", (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "[1/4] Updated VERSION to $NewVersion" -ForegroundColor Green
} else {
    Write-Host "[1/4] Keeping VERSION at $NewVersion" -ForegroundColor Green
}

$BuildSucceeded = $false
try {
    # Visual Studio ツールチェーンの検索 (vswhere -> 既知パスフォールバック)
    $VsInstallPath = $null
    $VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $VsWhere) {
        $VsInstallPath = & $VsWhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
    }
    if (-not $VsInstallPath) {
        $Candidates = @(
            "C:\Program Files\Microsoft Visual Studio\18\Community",
            "C:\Program Files\Microsoft Visual Studio\18\Professional",
            "C:\Program Files\Microsoft Visual Studio\18\Enterprise",
            "C:\Program Files\Microsoft Visual Studio\2022\Community",
            "C:\Program Files\Microsoft Visual Studio\2022\Professional",
            "C:\Program Files\Microsoft Visual Studio\2022\Enterprise"
        )
        foreach ($c in $Candidates) {
            if (Test-Path $c) { $VsInstallPath = $c; break }
        }
    }

    if (-not $VsInstallPath) {
        throw "Visual Studio C++ toolchain not found."
    }

    $VsDevCmd = Join-Path $VsInstallPath "Common7\Tools\VsDevCmd.bat"
    $NinjaExe = Join-Path $VsInstallPath "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
    $CmakeExe = (Get-Command cmake -ErrorAction SilentlyContinue).Source
    if (-not $CmakeExe) {
        $CmakeExe = Join-Path $VsInstallPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    }

    Write-Host "[2/4] Configuring & Building VST3 + Standalone (V$NewVersion)..." -ForegroundColor Green

    # VsDevCmd.bat で x64 MSVC 環境を取り込んで CMake Configure & Build を実行
    $NeedConfigure = -not (Test-Path (Join-Path $FullBuildDir "build.ninja"))
    $CmdSteps = @()
    $CmdSteps += "set VSLANG=1033"
    $CmdSteps += "call `"$VsDevCmd`" -arch=x64 -host_arch=x64 >nul"
    $CmdSteps += "set _CL_=/Z7"
    if ($NeedConfigure) {
        $CmdSteps += "`"$CmakeExe`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$NinjaExe`" -DCMAKE_BUILD_TYPE=RelWithDebInfo -S `"$RootDir`" -B `"$FullBuildDir`""
    } else {
        # VERSION 変更を CMake に確実に再構成させる
        $CmdSteps += "`"$CmakeExe`" `"$FullBuildDir`""
    }
    $CmdSteps += "`"$CmakeExe`" --build `"$FullBuildDir`" --target ANATOMY_VST3 ANATOMY_Standalone"

    $CombinedCmd = $CmdSteps -join " && "
    & cmd.exe /c $CombinedCmd
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed with exit code $LASTEXITCODE"
    }

    $BuildSucceeded = $true

    # 成果物の検出 (RelWithDebInfo / Release 両対応)
    $ArtefactsBase = Join-Path $FullBuildDir "ANATOMY_artefacts"
    $ConfigSubDir = if (Test-Path (Join-Path $ArtefactsBase "RelWithDebInfo")) { "RelWithDebInfo" } else { "Release" }
    $BuiltVst3 = Join-Path $ArtefactsBase "$ConfigSubDir\VST3\ANATOMY.vst3"
    $BuiltStandalone = Join-Path $ArtefactsBase "$ConfigSubDir\Standalone\ANATOMY.exe"

    if (-not (Test-Path $BuiltVst3)) { throw "Built VST3 not found: $BuiltVst3" }
    if (-not (Test-Path $BuiltStandalone)) { throw "Built Standalone not found: $BuiltStandalone" }

    # dist/latest へ集約コピー (.ilk/.pdb 除外でクリーンなバンドルを生成)
    $DistDir = Join-Path $RootDir "dist\latest"
    New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
    Copy-Item -Path $BuiltStandalone -Destination (Join-Path $DistDir "ANATOMY.exe") -Force
    $DistVst3 = Join-Path $DistDir "ANATOMY.vst3"
    & robocopy $BuiltVst3 $DistVst3 /MIR /XF *.ilk *.pdb /NFL /NDL /NJH /NJS /NC /NS | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "Failed to stage VST3 bundle to $DistVst3 (robocopy exit $LASTEXITCODE)" }

    Write-Host "[3/4] Outputs staged to $DistDir" -ForegroundColor Green
    Write-Host "      - Standalone : $DistDir\ANATOMY.exe"
    Write-Host "      - VST3       : $DistVst3"

    # Common Files\VST3 へのクリーンコピー
    if (-not $SkipCopy) {
        $TargetVst3 = Join-Path $Vst3DestDir "ANATOMY.vst3"
        Write-Host "[4/4] Copying VST3 to $TargetVst3 ..." -ForegroundColor Green
        & robocopy $DistVst3 $TargetVst3 /MIR /R:1 /W:1 /NFL /NDL /NJH /NJS /NC /NS | Out-Null
        if ($LASTEXITCODE -lt 8) {
            Write-Host "      Copied successfully to $TargetVst3" -ForegroundColor Green
        }
        else {
            Write-Warning "Failed to copy VST3 to '$TargetVst3' (robocopy exit $LASTEXITCODE)."
            Write-Warning "Common Files へのコピーには管理者権限が必要です（または DAW が ANATOMY.vst3 をロック中です）。"
            Write-Warning "管理者権限の PowerShell で以下を実行してください:"
            Write-Host "  robocopy `"$DistVst3`" `"$TargetVst3`" /MIR" -ForegroundColor Yellow
        }
    }
    else {
        Write-Host "[4/4] Skipped Common Files copy (-SkipCopy)" -ForegroundColor Yellow
    }

    Write-Host "============================================================" -ForegroundColor Cyan
    Write-Host " BUILD COMPLETE  |  ANATOMY V$NewVersion" -ForegroundColor Cyan
    Write-Host "============================================================" -ForegroundColor Cyan
}
finally {
    if (-not $BuildSucceeded -and $VersionChanged) {
        [System.IO.File]::WriteAllText($VersionFile, "$OldVersion`n", (New-Object System.Text.UTF8Encoding($false)))
        Write-Warning "Build failed -> Rolled back VERSION to $OldVersion"
    }
}
