#requires -Version 7.4
<#
.SYNOPSIS
Expose one bhwinfo --publish file to authenticated local widgets.
.DESCRIPTION
Set BHWINFO_TOKEN to 32 random bytes in hexadecimal. See docs/coverage.md.
Run interactively and press Ctrl+C to stop.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$Snapshot,

    [ValidateRange(1024, 65535)]
    [int]$Port = 17851
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($env:BHWINFO_TOKEN -cnotmatch '\A[0-9A-Fa-f]{64}\z') {
    throw 'Set BHWINFO_TOKEN to 32 random bytes encoded as 64 hexadecimal characters.'
}
$expectedAuthorization = "Bearer $env:BHWINFO_TOKEN"
$snapshotPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Snapshot)
if ($snapshotPath.StartsWith('\\')) { throw 'Use a local snapshot file.' }
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$authority = "127.0.0.1:$Port"

function Send-JsonResponse {
    param([IO.Stream]$Stream, [string]$Status, [string]$Json)
    $payload = $utf8.GetBytes($Json)
    $headers = @(
        "HTTP/1.1 $Status"
        'Connection: close'
        'Cache-Control: no-store'
        'X-Content-Type-Options: nosniff'
        'Content-Type: application/json; charset=utf-8'
        "Content-Length: $($payload.Length)"
    )
    if ($Status.StartsWith('401')) { $headers += 'WWW-Authenticate: Bearer' }
    if ($Status.StartsWith('405')) { $headers += 'Allow: GET' }
    $head = [Text.Encoding]::ASCII.GetBytes(($headers -join "`r`n") + "`r`n`r`n")
    $Stream.Write($head, 0, $head.Length)
    # Closing the client on timeout cancels a stalled transfer.
    $null = $Stream.WriteAsync($payload, 0, $payload.Length).Wait(2000)
}

function Get-SnapshotJson {
    param([string]$Route)
    # Reopen the same path on each request so atomic replacement remains visible.
    $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $file = [IO.File]::Open($snapshotPath, 'Open', 'Read', $share)
    try {
        $length = $file.Length
        if ($length -lt 2 -or $length -gt 4MB) { throw 'Invalid snapshot length.' }
        $bytes = [byte[]]::new($length)
        $file.ReadExactly($bytes, 0, $bytes.Length)
    } finally {
        $file.Dispose()
    }
    $text = $utf8.GetString($bytes)
    $document = [Text.Json.JsonDocument]::Parse($text, [Text.Json.JsonDocumentOptions]::new())
    try {
        $root = $document.RootElement
        foreach ($name in 'system', 'cpu', 'memory') {
            if ($root.GetProperty($name).ValueKind -ne 'Object') { throw 'Invalid report.' }
        }
        foreach ($name in 'disks', 'network', 'pci', 'usb', 'sensors', 'power') {
            if ($root.GetProperty($name).ValueKind -ne 'Array') { throw 'Invalid report.' }
        }
        switch ($Route) {
            '/health' { return '{"ok":true}' }
            '/sensors' { return $root.GetProperty('sensors').GetRawText() }
            '/report' { return $text }
        }
    } finally {
        $document.Dispose()
    }
}

function Invoke-WidgetRequest {
    param([Net.Sockets.TcpClient]$Client)
    $stream = $Client.GetStream()
    $stream.WriteTimeout = 1000
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $buffer = [byte[]]::new(8192)
    $used = 0
    while ($true) {
        $remaining = 1500 - $clock.ElapsedMilliseconds
        if ($remaining -le 0) { return }
        $stream.ReadTimeout = [int]$remaining
        $count = $stream.Read($buffer, $used, $buffer.Length - $used)
        if (!$count) { return }
        $used += $count
        $request = [Text.Encoding]::ASCII.GetString($buffer, 0, $used)
        $end = $request.IndexOf("`r`n`r`n", [StringComparison]::Ordinal)
        if ($end -ge 0) { break }
        if ($used -eq $buffer.Length) {
            return Send-JsonResponse $stream '431 Request Header Fields Too Large' '{"error":"header too large"}'
        }
    }
    $lines = $request.Substring(0, $end) -split "`r`n"
    if ($end + 4 -ne $used -or $lines[0] -cnotmatch '^([A-Z]+) ([!-~]+) HTTP/1\.1$') {
        return Send-JsonResponse $stream '400 Bad Request' '{"error":"invalid request"}'
    }
    $method = $Matches[1]
    $route = $Matches[2]
    $headers = @{}
    for ($index = 1; $index -lt $lines.Count; $index++) {
        if ($lines[$index] -notmatch '^([a-z0-9-]+):[ \t]*([ -~]*)$' -or $headers.ContainsKey($Matches[1])) {
            return Send-JsonResponse $stream '400 Bad Request' '{"error":"invalid headers"}'
        }
        $headers[$Matches[1]] = $Matches[2].Trim()
    }
    if ($headers['Host'] -cne $authority -or $headers.ContainsKey('Origin') -or
        $headers.ContainsKey('Transfer-Encoding') -or
        ($headers.ContainsKey('Content-Length') -and $headers['Content-Length'] -ne '0')) {
        return Send-JsonResponse $stream '403 Forbidden' '{"error":"forbidden"}'
    }
    if (![string]::Equals($headers['Authorization'], $expectedAuthorization, [StringComparison]::Ordinal)) {
        return Send-JsonResponse $stream '401 Unauthorized' '{"error":"unauthorized"}'
    }
    if ($method -cne 'GET') {
        return Send-JsonResponse $stream '405 Method Not Allowed' '{"error":"GET only"}'
    }
    if ($route -cnotin '/health', '/sensors', '/report') {
        return Send-JsonResponse $stream '404 Not Found' '{"error":"unknown route"}'
    }
    try {
        $json = Get-SnapshotJson $route
    } catch {
        return Send-JsonResponse $stream '503 Service Unavailable' '{"error":"snapshot unavailable"}'
    }
    Send-JsonResponse $stream '200 OK' $json
}

$listener = [Net.Sockets.TcpListener]::new([Net.IPAddress]::Loopback, $Port)
$listener.ExclusiveAddressUse = $true
try {
    $listener.Start(8)
    Write-Host "Serving http://$authority on IPv4 loopback. Press Ctrl+C to stop."
    while ($true) {
        if (!$listener.Pending()) {
            Start-Sleep -Milliseconds 40
            continue
        }
        $client = $listener.AcceptTcpClient()
        try {
            Invoke-WidgetRequest $client
        } catch [IO.IOException] {
            # A client disconnected or exceeded the request deadline.
        } catch [Net.Sockets.SocketException], [AggregateException] {
            # The peer closed the connection while the response was in progress.
        } finally {
            $client.Dispose()
        }
    }
} finally {
    $listener.Stop()
}
