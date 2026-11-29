<#
.SYNOPSIS
    Builds everything installer\Setup.iss packages.

.DESCRIPTION
    Produces:
      AogCanBridge\bin\publish\                       self-contained .NET 8 broker (win-x64)
      PcanBasicBridgeClient\build\Release\PCANBasic.dll  bridge proxy for VT/TC
      InnoMakerNativeBridge\build\Release\InnoMakerNativeBridge.dll
      InnoMakerNativeBridge\build\Release\InnoMakerUsb2CanLib.dll   (vendor Release x64 build)
      installer\redist\vc_redist.x64.exe              Microsoft VC++ 2015-2022 x64 runtime

    Requirements: .NET 8 SDK, CMake 3.20+, Visual Studio 2022 with the C++ workload.
    Used by .github/workflows/ci.yml and release.yml; works the same way locally.

.PARAMETER Version
    Version stamped into the broker assembly.

.PARAMETER InnoMakerSdkRoot
    Existing InnoMaker C++ SDK folder (must contain Lib\ReleaseX64). When omitted,
    the pinned Release x64 SDK files are downloaded into <repo>\INNOMAKER_SDK and
    verified by SHA-256.

.PARAMETER SkipInnoMaker
    Build a PCAN-only set of inputs (compile Setup.iss with /DNoInnoMaker).

.PARAMETER Compile
    Also run ISCC.exe on installer\Setup.iss.
#>
param(
    [string]$Version = '0.0.0-dev',
    [string]$InnoMakerSdkRoot,
    [switch]$SkipInnoMaker,
    [switch]$Compile
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$repo = Split-Path -Parent $PSScriptRoot

# INNO-MAKER/usb2can, pinned commit; files from "For Windows/C++(Visual Studio)/Lib/ReleaseX64"
# (the parentheses in that folder name are full-width characters, hence the encoded URL).
$innoMakerCommit = '99d6bc8a5f7258fda245648a88de8f541024bcf7'
$innoMakerLibUrl = "https://raw.githubusercontent.com/INNO-MAKER/usb2can/$innoMakerCommit/" +
    'For%20Windows/C%2B%2B%EF%BC%88Visual%20Studio%EF%BC%89/Lib/ReleaseX64'
$innoMakerFiles = [ordered]@{
    'InnoMakerUsb2CanLib.dll' = 'D1AA1741256BA104DC4C4AF4FF5B741D3468297823DDB852963B30F2E277AC1A'
    'InnoMakerUsb2CanLib.lib' = '686C9B72D2112F024A438E28536612FA20E6F745D0E792F7E4EE0492A2EF2E13'
    'InnoMakerUsb2CanLib.h'   = 'FEC379E775791EC5EFFF64AA589666ED52F3D2E4454342A3DB4301DF7650BB83'
    'libusb.h'                = 'F6F060B6F8340EF1677FD0ED1FCDD39C8A68D112EF5249CE3B0A3202CEE0A5AA'
}
$vcRedistUrl = 'https://aka.ms/vs/17/release/vc_redist.x64.exe'

function Invoke-Native([string]$What, [scriptblock]$Command) {
    Write-Host "==> $What" -ForegroundColor Cyan
    & $Command
    if ($LASTEXITCODE -ne 0) {
        throw "$What failed (exit code $LASTEXITCODE)."
    }
}

function Assert-File([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Expected build output is missing: $Path"
    }
}

function Get-InnoMakerSdk([string]$Root) {
    $libDir = Join-Path $Root 'Lib\ReleaseX64'
    New-Item -ItemType Directory -Force -Path $libDir | Out-Null
    foreach ($name in $innoMakerFiles.Keys) {
        $target = Join-Path $libDir $name
        $expected = $innoMakerFiles[$name]
        if ((Test-Path -LiteralPath $target) -and
            (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -eq $expected) {
            continue
        }
        Write-Host "    downloading $name"
        Invoke-WebRequest -Uri "$innoMakerLibUrl/$name" -OutFile $target -UseBasicParsing
        $actual = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
        if ($actual -ne $expected) {
            Remove-Item -LiteralPath $target -Force
            throw "SHA-256 mismatch for $name (expected $expected, got $actual)."
        }
    }
}

# 1. Broker: self-contained, so the tractor PC needs no .NET runtime.
$publishDir = Join-Path $repo 'AogCanBridge\bin\publish'
if (Test-Path -LiteralPath $publishDir) {
    Remove-Item -LiteralPath $publishDir -Recurse -Force
}
Invoke-Native 'Publish AogCanBridge (.NET 8, win-x64, self-contained)' {
    dotnet publish (Join-Path $repo 'AogCanBridge\AogCanBridge.csproj') -c Release -r win-x64 `
        --self-contained true -p:Version=$Version -o $publishDir
}
Assert-File (Join-Path $publishDir 'AogCanBridge.exe')
Assert-File (Join-Path $publishDir 'AogCanBridge.dll')

# 2. PCANBasic proxy for VT / Task Controller.
$proxySource = Join-Path $repo 'PcanBasicBridgeClient'
$proxyBuild = Join-Path $proxySource 'build'
Invoke-Native 'Configure bridge proxy' { cmake -S $proxySource -B $proxyBuild -A x64 }
Invoke-Native 'Build bridge proxy' { cmake --build $proxyBuild --config Release }
Assert-File (Join-Path $proxyBuild 'Release\PCANBasic.dll')

if (-not $SkipInnoMaker) {
    # 3. InnoMaker wrapper, linked against the vendor RELEASE x64 SDK.
    if (-not $InnoMakerSdkRoot) {
        $InnoMakerSdkRoot = Join-Path $repo 'INNOMAKER_SDK'
    }
    Write-Host "==> InnoMaker SDK: $InnoMakerSdkRoot" -ForegroundColor Cyan
    Get-InnoMakerSdk $InnoMakerSdkRoot

    $nativeSource = Join-Path $repo 'InnoMakerNativeBridge'
    $nativeBuild = Join-Path $nativeSource 'build'
    $sdkRootForCmake = (Resolve-Path -LiteralPath $InnoMakerSdkRoot).Path -replace '\\', '/'
    Invoke-Native 'Configure InnoMaker wrapper' {
        cmake -S $nativeSource -B $nativeBuild -A x64 "-DINNOMAKER_SDK_ROOT=$sdkRootForCmake"
    }
    Invoke-Native 'Build InnoMaker wrapper' { cmake --build $nativeBuild --config Release }
    Assert-File (Join-Path $nativeBuild 'Release\InnoMakerNativeBridge.dll')
    Assert-File (Join-Path $nativeBuild 'Release\InnoMakerUsb2CanLib.dll')

    # 4. VC++ runtime needed by both InnoMaker DLLs (MSVCP140 / VCRUNTIME140).
    $redistDir = Join-Path $PSScriptRoot 'redist'
    $redist = Join-Path $redistDir 'vc_redist.x64.exe'
    New-Item -ItemType Directory -Force -Path $redistDir | Out-Null
    Write-Host '==> Download Microsoft VC++ 2015-2022 x64 redistributable' -ForegroundColor Cyan
    Invoke-WebRequest -Uri $vcRedistUrl -OutFile $redist -UseBasicParsing
    $signature = Get-AuthenticodeSignature -LiteralPath $redist
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notlike '*O=Microsoft Corporation*') {
        Remove-Item -LiteralPath $redist -Force
        throw "vc_redist.x64.exe does not carry a valid Microsoft signature ($($signature.Status))."
    }
    Write-Host "    $((Get-Item -LiteralPath $redist).VersionInfo.ProductVersion)"
}

if ($Compile) {
    $iscc = Get-Command 'ISCC.exe' -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty Source
    if (-not $iscc) {
        $iscc = Get-ChildItem 'C:\Program Files*\Inno Setup 6\ISCC.exe' -ErrorAction SilentlyContinue |
            Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $iscc) {
        throw 'ISCC.exe (Inno Setup 6) not found on PATH or in Program Files.'
    }
    $defines = @("/DMyAppVersion=$Version")
    if ($SkipInnoMaker) {
        $defines += '/DNoInnoMaker'
    }
    Invoke-Native 'Compile installer' { & $iscc (Join-Path $PSScriptRoot 'Setup.iss') @defines }
}

Write-Host 'Installer inputs are ready.' -ForegroundColor Green
