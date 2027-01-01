# Opt in to one real search and its requested page reads. No retries or fallback.
param(
    [ValidateSet('freeserp','wikipedia','github','qiita','brave')]
    [string]$Engine = 'freeserp',
    [string]$Query = 'Klassic プログラミング言語',
    [ValidateRange(1,20)][int]$Limit = 10,
    [ValidateRange(1,10)][int]$Read = 3,
    [string]$Executable = "$PSScriptRoot\..\build\krown-cli.exe"
)
$ErrorActionPreference = 'Stop'
$Engine = $Engine.ToLowerInvariant()
if ($Read -gt $Limit) { throw '-Read cannot exceed -Limit.' }
if ([string]::IsNullOrWhiteSpace($Query) -or $Query.Contains([char]0)) { throw 'Invalid query.' }
if (Get-Process -Name Krown -ErrorAction SilentlyContinue) { throw 'Close the Krown GUI before this check.' }

# Quote one Windows argument, including embedded quotes and trailing backslashes.
# PowerShell 5.1 lacks ProcessStartInfo.ArgumentList. No command shell is involved.
$escaped = ($Query -replace '(\\*)"', '$1$1\"') -replace '(\\+)$', '$1$1'
$info = [Diagnostics.ProcessStartInfo]::new((Resolve-Path -LiteralPath $Executable).Path)
$info.Arguments = "search --engine $Engine --limit $Limit --read $Read -- " + '"' + $escaped + '"'
$info.UseShellExecute = $false
$info.CreateNoWindow = $true
$info.RedirectStandardOutput = $true
$info.RedirectStandardError = $true
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$out = [IO.MemoryStream]::new()
$err = [IO.MemoryStream]::new()
$started = [DateTime]::UtcNow.ToString('o')
$child = [Diagnostics.Process]::Start($info)
try {
    $stdout = $child.StandardOutput.BaseStream.CopyToAsync($out)
    $stderr = $child.StandardError.BaseStream.CopyToAsync($err)
    if (-not $child.WaitForExit(20000 + 16000 * (1 + $Read))) {
        $child.Kill()
        throw 'Live check timed out.'
    }
    $null = $stdout.GetAwaiter().GetResult()
    $null = $stderr.GetAwaiter().GetResult()
    $code = $child.ExitCode
    $line = $utf8.GetString($out.ToArray()).TrimEnd()
    $diagnostic = $utf8.GetString($err.ToArray()).Trim()
} finally {
    $child.Dispose()
    $out.Dispose()
    $err.Dispose()
}
if ($line -notmatch '^\{[^\r\n]*\}$') { throw 'Expected one JSON object on stdout.' }
try { $result = ConvertFrom-Json -InputObject $line } catch { throw 'Invalid JSON on stdout.' }
if ($null -eq $result.exitCode -or $result.exitCode -ne $code) { throw 'JSON and process exit codes differ.' }
if ($result.status -ne 'error' -and ($result.query -cne $Query -or $result.engine -cne $Engine)) {
    throw 'The CLI did not receive the original engine and query.'
}

# Print only provenance and counts, never page text, snippets, or diagnostics.
$sources = @(foreach ($hit in $result.results) {
    $page = $hit.page
    [ordered]@{
        rank = $hit.rank
        url = $hit.url
        finalUrl = $page.finalUrl
        fetchedAt = $page.fetchedAt
        status = if ($page) { $page.status } else { 'not_read' }
        httpStatus = $page.httpStatus
        totalChars = $page.totalChars
        error = $page.error
    }
})
[ordered]@{
    startedAt = $started
    finishedAt = [DateTime]::UtcNow.ToString('o')
    engine = $Engine
    status = $result.status
    exitCode = $code
    error = $result.error
    httpStatus = $result.httpStatus
    count = $result.count
    readCount = $result.readCount
    failedCount = $result.failedCount
    sources = $sources
} | ConvertTo-Json -Depth 4

if ($code -ne 0) { throw "Live request failed with CLI exit $code." }
if ($diagnostic) { throw 'Unexpected stderr on success.' }
if ($result.status -eq 'empty') { throw 'Search succeeded but returned no results.' }
$pages = @($sources | Where-Object { $_.status -eq 'ok' -and $_.url -and $_.finalUrl -and $_.fetchedAt -and $_.totalChars -gt 0 })
if ($result.status -ne 'ok' -or $result.count -ne $sources.Count -or $result.failedCount -ne 0 -or
    $result.readCount -ne $Read -or $pages.Count -ne $Read) { throw "Expected $Read successful page reads with sources." }
