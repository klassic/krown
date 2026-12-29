# Windows x64, PowerShell 5.1 or later.
param(
    [string]$Compiler = $env:KLASSIC_EXE,
    [switch]$PrepareOnly,
    [switch]$Test,
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'build'
$sdk = Join-Path $out 'sdk'

function Initialize-WebViewSdk {
    $version = '1.0.4443.33'
    $sha = 'A570CB0767DB31C525040C4F889AA32CEDBD71FF92D5FC2E0E98B85F9530D44B'
    $archive = Join-Path $out "webview2-$version.zip"
    $stamp = Join-Path $sdk '.version'
    if (-not (Test-Path -LiteralPath $archive) -or (Get-FileHash -LiteralPath $archive).Hash -ne $sha) {
        Write-Host "Downloading Microsoft.Web.WebView2 $version"
        $ProgressPreference = 'SilentlyContinue'
        $url = "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg"
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive
        if ((Get-FileHash -LiteralPath $archive).Hash -ne $sha) {
            throw 'WebView2 SDK failed SHA-256 verification.'
        }
    }
    if ((Test-Path -LiteralPath $stamp) -and (Get-Content -LiteralPath $stamp -Raw).Trim() -eq $sha -and
        (Test-Path -LiteralPath "$sdk\build\native\include\WebView2.h") -and
        (Test-Path -LiteralPath "$sdk\build\native\x64\WebView2LoaderStatic.lib")) { return }
    Expand-Archive -LiteralPath $archive -DestinationPath $sdk -Force
    Set-Content -LiteralPath $stamp -Value $sha -Encoding Ascii
}

function Build-WebViewBridge {
    if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or -not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path -LiteralPath $vswhere) {
            $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        }
        if (-not $vs) { throw 'Install Visual Studio Build Tools with Desktop development with C++ and the Windows SDK.' }
        & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation -NoLogo
    }
    # Keep the object, import library and export file under build/ too.
    Push-Location -LiteralPath $out
    try {
        & cl.exe /nologo /std:c++17 /O2 /LD /MT /EHsc /utf-8 /FeKrownWeb.dll `
            /I sdk\build\native\include ..\native\webview.cpp `
            /link sdk\build\native\x64\WebView2LoaderStatic.lib `
            user32.lib comctl32.lib ole32.lib advapi32.lib version.lib
        if ($LASTEXITCODE -ne 0) { throw "WebView2 bridge build failed ($LASTEXITCODE)." }
    } finally { Pop-Location }
}

function Invoke-KlassicCompiler {
    & $Compiler @args
    if ($LASTEXITCODE -ne 0) { throw "klassic $args failed ($LASTEXITCODE)." }
}

function Test-KrownWindow {
    $testDir = Join-Path $out ("smoke-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $testDir | Out-Null
    $start = [Diagnostics.ProcessStartInfo]::new("$out\Krown.exe", '--smoke-test')
    $start.WorkingDirectory = $out
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.WindowStyle = 'Hidden'
    $start.EnvironmentVariables['KROWN_TEST_DIR'] = $testDir
    $process = [Diagnostics.Process]::Start($start)
    try {
        if (-not $process.WaitForExit(90000)) {
            $process.Kill()
            throw 'Krown smoke test timed out after 90 seconds.'
        }
        if ($process.ExitCode -ne 0) { throw "Krown smoke test failed ($($process.ExitCode))." }
    } catch {
        Write-Host "Smoke test files retained in $testDir"
        if (Test-Path -LiteralPath "$testDir\test.log") {
            Get-Content -LiteralPath "$testDir\test.log" -Encoding UTF8 | Write-Host
        }
        throw
    } finally { $process.Dispose() }
    Write-Host 'Krown smoke test passed.'
    # WebView2 can hold the profile open briefly after the window closes.
    if ((Split-Path -Parent (Resolve-Path -LiteralPath $testDir).Path) -eq $out) {
        for ($i = 0; $i -lt 10; $i++) {
            try {
                Remove-Item -LiteralPath $testDir -Recurse -Force
                return
            } catch { Start-Sleep -Milliseconds 300 }
        }
        Write-Warning "Could not remove test profile $testDir"
    }
}

function New-KrownPackage {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $files = [ordered]@{
        'Krown.exe' = "$out\Krown.exe"
        'KrownWeb.dll' = "$out\KrownWeb.dll"
        'README.md' = "$PSScriptRoot\README.md"
        'README-ja.md' = "$PSScriptRoot\README-ja.md"
        'docs/Krown.jpg' = "$PSScriptRoot\docs\Krown.jpg"
        'LICENSE-Klassic.txt' = "$PSScriptRoot\LICENSE-Klassic.txt"
        'LICENSE-WebView2.txt' = "$sdk\LICENSE.txt"
        'NOTICE-WebView2.txt' = "$sdk\NOTICE.txt"
    }
    $path = Join-Path $out 'Krown-Windows-x64.zip'
    $stream = [IO.File]::Create($path)
    try {
        $zip = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($name in $files.Keys) {
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $files[$name], $name) | Out-Null
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
    Get-Item -LiteralPath $path
}

New-Item -ItemType Directory -Path $out -Force | Out-Null
Initialize-WebViewSdk
if ($PrepareOnly) { return }
if (-not $Compiler) {
    $Compiler = Join-Path $PSScriptRoot '..\klassic\target\release\klassic.exe'
    if (-not (Test-Path -LiteralPath $Compiler -PathType Leaf)) {
        $Compiler = (Get-Command klassic -CommandType Application).Source
    }
}
if (Test-Path -LiteralPath $Compiler -PathType Leaf) {
    $Compiler = (Resolve-Path -LiteralPath $Compiler).Path
}
Push-Location -LiteralPath $PSScriptRoot
try {
    Invoke-KlassicCompiler --version
    Build-WebViewBridge
    if ($Test) {
        foreach ($case in Get-ChildItem -LiteralPath tests -Filter '*.kl' -File | Sort-Object Name) {
            Write-Host "Testing $($case.Name)"
            Invoke-KlassicCompiler $case.FullName
        }
    }
    Invoke-KlassicCompiler build
    if ($Test) { Test-KrownWindow }
    if ($Package) { New-KrownPackage }
    Get-Item -LiteralPath "$out\Krown.exe"
} finally { Pop-Location }
