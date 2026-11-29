#requires -Version 5.1
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [string]$Wix = 'wix',
    [switch]$TestFailure,
    [switch]$NativeStageOnly
)

$ErrorActionPreference = 'Stop'
$parsed = [version]$Version
if ($parsed.Major -gt 255 -or $parsed.Minor -gt 255 -or $parsed.Build -gt 65535) {
    throw 'The version exceeds Windows Installer limits.'
}
$variant = if ($TestFailure) { "$Version-failure" } else { $Version }
$stage = Join-Path $PSScriptRoot "out\$variant"
$null = New-Item -ItemType Directory -Path $stage -Force
$nativeSource = Join-Path (Split-Path -Parent $PSScriptRoot) 'desktop-prototypes'
& (Join-Path $nativeSource 'Build.ps1') -NativeOnly -NoVendorAudio -InstalledEdition -ProductVersion $Version -OutputRoot $stage
if ($LASTEXITCODE -ne 0) { throw 'Win32 compilation failed.' }

$vswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$studio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$studio) { throw 'Visual Studio C++ workload not found.' }
$vcvars = Join-Path $studio 'VC\Auxiliary\Build\vcvars64.bat'
$versionHeader = Join-Path $stage 'HonorVersion.h'
@(
    '#define HONOR_VERSION ' + $Version.Replace('.', ',') + ',0'
    '#define HONOR_VERSION_TEXT "' + $Version + '"'
) | Set-Content -LiteralPath $versionHeader -Encoding Ascii
$mode = if ($TestFailure) { 'yes' } else { 'no' }
$testDefine = if ($TestFailure) { '/DHONOR_INSTALLER_TEST' } else { '' }
$batch = Join-Path $stage 'build-installer.cmd'
@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
rc /nologo /d HONOR_WITH_VERSION /i "$nativeSource" /i "$stage" /fo Background.res "$nativeSource\Win32.rc"
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O2 /DNDEBUG /DUNICODE /D_UNICODE /EHsc /MT /I"$nativeSource" "$PSScriptRoot\HonorBackground.cpp" Background.res /Fo:HonorBackground.obj /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED user32.lib gdi32.lib /OUT:HonorBackground.exe
if errorlevel 1 exit /b 1
cl /nologo /std:c++17 /utf-8 /O2 /DNDEBUG /DUNICODE /D_UNICODE /EHsc /MT /LD $testDefine "$PSScriptRoot\InstallerActions.cpp" /Fo:InstallerActions.obj /link /OUT:InstallerActions.dll
exit /b %errorlevel%
"@ | Set-Content -LiteralPath $batch -Encoding Ascii
Push-Location $stage
try {
    & cmd.exe /d /c build-installer.cmd
    if ($LASTEXITCODE -ne 0) { throw 'Installer helpers failed to build.' }
} finally { Pop-Location }

if ($NativeStageOnly) { return }
$definitions = @(
    '-d', "Version=$Version", '-d', "TestFailure=$mode",
    '-d', "NativeExe=$(Join-Path $stage 'Win32\HonorWin32.exe')",
    '-d', "BackgroundExe=$(Join-Path $stage 'HonorBackground.exe')",
    '-d', "ActionsDll=$(Join-Path $stage 'InstallerActions.dll')",
    '-d', "AppIcon=$(Join-Path $nativeSource 'branding\HardwareControl.ico')"
)
$msi = Join-Path $stage "HonorHardwareControl-$variant.msi"
& $Wix build -arch x64 @definitions -o $msi (Join-Path $PSScriptRoot 'Package.wxs')
if ($LASTEXITCODE -ne 0) { throw 'MSI packaging failed.' }
Get-Item -LiteralPath $msi
