# Windows x64, PowerShell 5.1 or later.
param(
    [string]$Compiler = $env:KLASSIC_EXE,
    [switch]$PrepareOnly,
    [switch]$CliOnly,
    [switch]$GuiOnly,
    [switch]$Test,
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'build'
$sdk = Join-Path $out 'sdk'

function Get-KrownCompiler {
    # Native canvas hosting and module exports require a recent compiler.
    $local = Join-Path $PSScriptRoot '..\klassic\target\release\klassic.exe'
    $installed = Get-Command klassic -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    foreach ($candidate in $local, $installed.Source) {
        if ($candidate -and (Test-Path -LiteralPath $candidate -PathType Leaf) -and
            (& $candidate --version) -match '^klassic (\d+\.\d+\.\d+)' -and
            [version]$Matches[1] -ge [version]'0.17.0') { return $candidate }
    }

    $dir = Join-Path $out 'klassic-0.17.0'
    $exe = Join-Path $dir 'klassic.exe'
    $digest = '861E0C3E2E85B1CE311797726D60314CED24571E485ED9B54D2A060FA291D828'
    if (-not (Test-Path -LiteralPath $exe) -or (Get-FileHash -LiteralPath $exe).Hash -ne $digest) {
        Write-Host 'Downloading the Klassic 0.17.0 Windows x64 compiler into build/'
        $archive = Join-Path $out 'klassic-0.17.0.zip'
        $ProgressPreference = 'SilentlyContinue'
        $url = 'https://github.com/klassic/klassic/releases/download/v0.17.0/klassic-v0.17.0-x86_64-pc-windows-msvc.zip'
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $archive
        if ((Get-FileHash -LiteralPath $archive).Hash -ne '930177E13EFF8DE9486B26E14AEE3767BA7AB3C6DA9E0560B720D36DCAC58C57') {
            throw 'Klassic archive failed SHA-256 verification.'
        }
        Expand-Archive -LiteralPath $archive -DestinationPath $dir -Force
        if ((Get-FileHash -LiteralPath $exe).Hash -ne $digest) { throw 'Klassic failed SHA-256 verification.' }
    }
    return $exe
}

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
            user32.lib ole32.lib advapi32.lib version.lib
        if ($LASTEXITCODE -ne 0) { throw "WebView2 bridge build failed ($LASTEXITCODE)." }
    } finally { Pop-Location }
}

function Invoke-KlassicCompiler {
    & $Compiler @args
    if ($LASTEXITCODE -ne 0) { throw "klassic $args failed ($LASTEXITCODE)." }
}

function Test-KrownWindow([string]$Binaries = $out) {
    $testDir = Join-Path $out ("smoke-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $testDir | Out-Null
    $start = [Diagnostics.ProcessStartInfo]::new("$Binaries\Krown.exe", '--smoke-test')
    $start.WorkingDirectory = $Binaries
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
        if (-not (Select-String -LiteralPath "$testDir\test.log" -Encoding UTF8 -Pattern '^PASS$' -Quiet)) {
            throw 'GUI closed before finishing the smoke test.'
        }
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
        'krown-cli.exe' = "$out\krown-cli.exe"
        'README.md' = "$PSScriptRoot\README.md"
        'README-ja.md' = "$PSScriptRoot\README-ja.md"
        # Keep the local README image small in both downloads.
        'assets/pico/pico.png' = "$PSScriptRoot\src\assets\pico.png"
        'docs/Krown.jpg' = "$PSScriptRoot\docs\Krown.jpg"
        'docs/cli.md' = "$PSScriptRoot\docs\cli.md"
        'docs/cli-live-ja.md' = "$PSScriptRoot\docs\cli-live-ja.md"
        'docs/browser-goals-ja.md' = "$PSScriptRoot\docs\browser-goals-ja.md"
        'LICENSE-Klassic.txt' = "$PSScriptRoot\LICENSE-Klassic.txt"
    }
    if ($CliOnly) {
        $path = Join-Path $out 'Krown-CLI-Windows-x64.zip'
    } else {
        $files['Krown.exe'] = "$out\Krown.exe"
        $files['KrownWeb.dll'] = "$out\KrownWeb.dll"
        $files['LICENSE-WebView2.txt'] = "$sdk\LICENSE.txt"
        $files['NOTICE-WebView2.txt'] = "$sdk\NOTICE.txt"
        $path = Join-Path $out 'Krown-Windows-x64.zip'
    }
    $stream = [IO.File]::Create($path)
    try {
        $zip = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($name in $files.Keys) {
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $files[$name], $name) | Out-Null
            }
        } finally { $zip.Dispose() }
    } finally { $stream.Dispose() }
    if ($Test) {
        $unpacked = Join-Path $out ("unpacked-" + [guid]::NewGuid().ToString('N'))
        Write-Host "Verifying the extracted package in $unpacked"
        [IO.Compression.ZipFile]::ExtractToDirectory($path, $unpacked)
        & "$PSScriptRoot\tests\test_cli.ps1" -Executable "$unpacked\krown-cli.exe"
        if (-not $CliOnly) { Test-KrownWindow $unpacked }
        if ((Split-Path -Parent (Resolve-Path -LiteralPath $unpacked).Path) -eq $out) {
            Remove-Item -LiteralPath $unpacked -Recurse -Force
        }
    }
    Get-Item -LiteralPath $path
}

if ($CliOnly -and ($GuiOnly -or $PrepareOnly)) { throw '-CliOnly excludes -GuiOnly and -PrepareOnly.' }
if ($GuiOnly -and $Package) { throw 'Omit -GuiOnly to package both executables.' }
New-Item -ItemType Directory -Path $out -Force | Out-Null
if (-not $CliOnly) { Initialize-WebViewSdk }
if ($PrepareOnly) { return }
if (-not $Compiler) { $Compiler = Get-KrownCompiler }
if (Test-Path -LiteralPath $Compiler -PathType Leaf) {
    $Compiler = (Resolve-Path -LiteralPath $Compiler).Path
}
Push-Location -LiteralPath $PSScriptRoot
try {
    Invoke-KlassicCompiler --version
    if ($Test) {
        foreach ($case in Get-ChildItem -LiteralPath tests -Filter '*.kl' -File | Sort-Object Name) {
            if ($CliOnly -and $case.BaseName -in 'test_bookmarks','test_preferences') { continue }
            if ($GuiOnly -and $case.BaseName -notin 'test_address','test_bookmarks','test_preferences') { continue }
            Write-Host "Testing $($case.Name)"
            Invoke-KlassicCompiler $case.FullName
        }
    }
    if (-not $GuiOnly) {
        Invoke-KlassicCompiler build --no-cache src/console.kl -o build/krown-cli.exe
        if ($Test -and -not $Package) { & "$PSScriptRoot\tests\test_cli.ps1" -Executable "$out\krown-cli.exe" }
        Get-Item -LiteralPath "$out\krown-cli.exe"
    }
    if (-not $CliOnly) {
        Build-WebViewBridge
        # Cached std.http constants fail to compile in klassic/klassic#1040.
        Invoke-KlassicCompiler build --no-cache
        if ($Test -and -not $Package) { Test-KrownWindow }
        Get-Item -LiteralPath "$out\Krown.exe"
    }
    if ($Package) { New-KrownPackage }
} finally { Pop-Location }
