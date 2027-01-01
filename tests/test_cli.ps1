# Process-level checks. Nothing here contacts a search engine or HTTP server.
param([string]$Executable = "$PSScriptRoot\..\build\krown-cli.exe")
$ErrorActionPreference = 'Stop'
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$Executable = (Resolve-Path -LiteralPath $Executable).Path
$label = [string][char]0x5c71 + [char]0x6c34

function Start-KrownConsole([string]$Arguments) {
    $info = [Diagnostics.ProcessStartInfo]::new($Executable, $Arguments)
    $info.WorkingDirectory = Split-Path -Parent $Executable
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.StandardOutputEncoding = $utf8
    $info.RedirectStandardError = $true
    $info.StandardErrorEncoding = $utf8
    $info.RedirectStandardInput = $true
    $info.EnvironmentVariables.Remove('BRAVE_SEARCH_API_KEY')
    [Diagnostics.Process]::Start($info)
}

function Test-KrownCommand([string]$Arguments, [int]$Code, [string]$Reason) {
    $child = Start-KrownConsole $Arguments
    try {
        $child.StandardInput.Close()
        $stdout = $child.StandardOutput.ReadToEndAsync()
        $stderr = $child.StandardError.ReadToEndAsync()
        if (-not $child.WaitForExit(10000)) { throw 'CLI command timed out.' }
        if ($child.ExitCode -ne $Code -or $stdout.Result.TrimEnd().Contains([char]10)) {
            throw "Expected one line and exit $Code for $Arguments, got $($child.ExitCode)"
        }
        $item = ConvertFrom-Json -InputObject $stdout.Result
        if ($Code -eq 0) {
            if ($item.program -ne 'krown-cli' -or $stderr.Result) { throw 'Malformed help.' }
        } elseif ($item.exitCode -ne $Code -or $item.error -ne $Reason -or
                  $stderr.Result.Trim() -ne "krown-cli: $Reason") {
            throw "Unexpected JSON or diagnostic for $Arguments"
        }
        $item
    } finally { $child.Dispose() }
}

$null = Test-KrownCommand '--help' 0 ''
$null = Test-KrownCommand "search $label --limit 1 --read 2" 2 'usage'
$null = Test-KrownCommand "search $label --engine brave" 7 'authentication'
$blocked = Test-KrownCommand "read http://127.0.0.1/$label" 10 'blocked_url'
if ($blocked.url -cne "http://127.0.0.1/$label") { throw 'Unicode argument was lost.' }

function Write-KrownInput([byte[]]$Bytes) {
    $pipe.Write($Bytes, 0, $Bytes.Length)
    $pipe.Flush()
}
function Test-KrownReply($Id, [string]$Reason) {
    $line = $child.StandardOutput.ReadLineAsync()
    if (-not $line.Wait(10000)) { throw 'No JSONL response while stdin was open.' }
    if ($null -eq $line.Result) { throw "EOF while expecting $Reason ($Id). $($stderr.Result)" }
    $result = ConvertFrom-Json -InputObject $line.Result
    if ($result.id -cne $Id -or $result.error -ne $Reason) { throw "Unexpected reply $($line.Result)" }
}

$child = Start-KrownConsole 'jsonl'
try {
    $stderr = $child.StandardError.ReadToEndAsync()
    $pipe = $child.StandardInput.BaseStream
    Write-KrownInput ($utf8.GetBytes("bad input" + [char]10))
    Test-KrownReply $null 'invalid_json'
    Write-KrownInput ([byte[]](255, 10))
    Test-KrownReply $null 'invalid_json'
    Write-KrownInput ($utf8.GetBytes(('x' * 65537) + [char]10))
    Test-KrownReply $null 'usage'
    $head = '{"command":"read","id":"'
    $tail = '","url":"file:///test"}'
    $bytes = $utf8.GetBytes($head + $label + $tail + [char]13 + [char]10)
    Write-KrownInput $bytes[0..$head.Length]
    Write-KrownInput $bytes[($head.Length + 1)..($bytes.Length - 1)]
    Test-KrownReply $label 'blocked_url'
    Write-KrownInput ($utf8.GetBytes('{"command":"search","id":42,"query":"test","read":-1}'))
    $pipe.Close()
    Test-KrownReply 42 'usage'
    if (-not $child.WaitForExit(10000) -or $child.ExitCode -ne 0 -or
        $child.StandardOutput.ReadToEnd() -ne '' -or !$stderr.Result) { throw 'Bad JSONL shutdown.' }
} finally {
    $pipe.Dispose()
    $child.Dispose()
}
Write-Host 'CLI process and streaming JSONL tests passed.'
