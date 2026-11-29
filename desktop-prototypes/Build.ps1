#requires -Version 5.1
[CmdletBinding()]
param(
    [switch]$NativeOnly,
    [switch]$NoVendorAudio,
    [switch]$RequireAdministrator,
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$ProductVersion,
    [string]$OutputRoot
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$out = if ($OutputRoot) { $OutputRoot } else { Join-Path $root 'out' }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$studio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $studio) { throw 'Install the Visual Studio Desktop development with C++ workload.' }
$vcvars = Join-Path $studio 'VC\Auxiliary\Build\vcvars64.bat'
foreach ($candidate in 'Win32', 'Replacement') {
    $destination = Join-Path $out $candidate
    [void][IO.Directory]::CreateDirectory($destination)
}

$nativeOut = Join-Path $out 'Win32'
$nativeSource = Join-Path $root 'Win32.cpp'
$nativeResource = Join-Path $root 'Win32.rc'
$batch = Join-Path $nativeOut 'build-native.cmd'
$versionOptions = ''
$manifestOptions = if ($RequireAdministrator) { '/MANIFESTUAC:"level=''requireAdministrator'' uiAccess=''false''"' } else { '' }
if ($ProductVersion) {
    $versionHeader = Join-Path $nativeOut 'HonorVersion.h'
    @(
        '#define HONOR_VERSION ' + $ProductVersion.Replace('.', ',') + ',0'
        '#define HONOR_VERSION_TEXT "' + $ProductVersion + '"'
    ) | Set-Content -LiteralPath $versionHeader -Encoding Ascii
    $versionOptions = '/d HONOR_WITH_VERSION /i "' + $nativeOut + '"'
}
@"
@echo off
call "$vcvars" >nul
if errorlevel 1 exit /b 1
rc.exe /nologo /i "$root" $versionOptions /fo Win32.res "$nativeResource"
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /O2 /DNDEBUG /EHsc /MT "$nativeSource" Win32.res /Fo:Win32.obj /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED $manifestOptions user32.lib gdi32.lib comctl32.lib shell32.lib /DELAYLOAD:mf.dll /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /OUT:HonorWin32.exe
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++17 /utf-8 /O2 /DNDEBUG /EHsc /MT "$root\ReplacementProbe.cpp" /Fo:ReplacementProbe.obj /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib ole32.lib oleaut32.lib wbemuuid.lib hid.lib /OUT:"$out\Replacement\HonorReplacementProbe.exe"
"@ | Set-Content -LiteralPath $batch -Encoding Ascii
Push-Location $nativeOut
try {
    & cmd.exe /d /c build-native.cmd
    if ($LASTEXITCODE) { throw 'Win32 compilation failed.' }
} finally {
    Pop-Location
    foreach ($temporary in $batch, (Join-Path $nativeOut 'Win32.res'), (Join-Path $nativeOut 'Win32.obj'),
             (Join-Path $nativeOut 'ReplacementProbe.obj')) {
        Remove-Item -LiteralPath $temporary -ErrorAction SilentlyContinue
    }
}

if (!$NoVendorAudio) {
    $audioSource = Split-Path -Parent $root
    $audioOut = Join-Path $nativeOut 'audio'
    [void][IO.Directory]::CreateDirectory($audioOut)
    foreach ($name in 'SpatialForManagerApi.dll', 'AwinicAPOUser.dll', 'SenaryInterface.dll') {
        $library = Join-Path $audioSource $name
        if (Test-Path -LiteralPath $library -PathType Leaf) {
            Copy-Item -LiteralPath $library -Destination (Join-Path $audioOut $name) -Force
        }
    }
    $honor = Join-Path $env:ProgramFiles 'HONOR\PCManager'
    foreach ($name in 'DTSApo4xWinRTComponent.dll', 'msvcp140_app.dll', 'vccorlib140_app.dll',
                      'vcruntime140_1_app.dll', 'vcruntime140_app.dll') {
        $library = Join-Path $honor $name
        if (Test-Path -LiteralPath $library -PathType Leaf) {
            Copy-Item -LiteralPath $library -Destination (Join-Path $audioOut $name) -Force
        }
    }
}

if ($NativeOnly) {
    Get-Item -LiteralPath (Join-Path $nativeOut 'HonorWin32.exe'), (Join-Path $out 'Replacement\HonorReplacementProbe.exe') |
        Select-Object FullName, Length
    return
}

$webSdk = & $vswhere -all -products '*' -property installationPath | ForEach-Object {
    Join-Path $_ 'Common7\IDE\PrivateAssemblies'
} | Where-Object {
    (Test-Path -LiteralPath (Join-Path $_ 'Microsoft.Web.WebView2.Core.dll')) -and (Test-Path -LiteralPath (Join-Path $_ 'WebView2Loader.dll'))
} | Select-Object -First 1
if (-not $webSdk) { throw 'No installed Visual Studio instance supplied the WebView2 SDK assemblies.' }
$core = Join-Path $webSdk 'Microsoft.Web.WebView2.Core.dll'
$loader = Join-Path $webSdk 'WebView2Loader.dll'
$compiler = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
foreach ($candidate in 'WinForms', 'WebView2') {
    $destination = Join-Path $out $candidate
    [void][IO.Directory]::CreateDirectory($destination)
    Copy-Item -LiteralPath (Join-Path $root 'settings.tsv') -Destination $destination
}

$source = Join-Path $root 'Desktop.cs'
$common = @('/nologo', '/target:winexe', '/platform:x64', '/optimize+', '/codepage:65001', '/r:System.Windows.Forms.dll', '/r:System.Drawing.dll')
$forms = Join-Path $out 'WinForms\HonorWinForms.exe'
& $compiler @common "/out:$forms" $source
if ($LASTEXITCODE) { throw 'WinForms compilation failed.' }

$webOut = Join-Path $out 'WebView2'
foreach ($dependency in $core, $loader) {
    if (-not (Test-Path -LiteralPath $dependency)) { throw "Missing WebView2 SDK assembly: $dependency" }
    Copy-Item -LiteralPath $dependency -Destination $webOut
}
Copy-Item -LiteralPath (Join-Path $root 'WebView.html') -Destination $webOut
$web = Join-Path $webOut 'HonorWebView2.exe'
& $compiler @common '/define:WEBVIEW' '/r:System.Web.Extensions.dll' "/r:$core" "/out:$web" $source
if ($LASTEXITCODE) { throw 'WebView2 compilation failed.' }

Get-Item -LiteralPath (Join-Path $nativeOut 'HonorWin32.exe'), $forms, $web | Select-Object FullName, Length
