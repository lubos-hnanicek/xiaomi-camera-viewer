<#
.SYNOPSIS
    Reports decoded resolution changes for quality and transport tests.

.DESCRIPTION
    Xiaomi's numeric quality profiles mean different things on different models
    and the mapping is not documented anywhere, so the only reliable way to pick
    a default is to ask the camera. This runs the app once per quality/transport
    combination with only the chosen camera enabled. It reports negotiated
    transport and every decoded output/surface size transition in the app log.

    The real config and any existing app log are backed up and restored,
    including if this is interrupted. Close Xiaomi Viewer before running.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Did,
    [string[]]$Qualities = @('0', '1', '2', '3', '4', '5'),
    [int]$SecondsPerRun = 14,
    [ValidateSet('current', 'auto', 'udp', 'tcp')][string[]]$Transports = @('current'),
    [int]$CooldownSeconds = 90,
    [string]$ViewerPath
)

$ErrorActionPreference = 'Stop'

$repoRoot   = Split-Path -Parent $PSScriptRoot
$exe        = if ([string]::IsNullOrWhiteSpace($ViewerPath)) {
    Join-Path $repoRoot 'dist\XiaomiViewer-RelWithDebInfo\XiaomiViewer.exe'
} else {
    $ViewerPath
}
$configPath = Join-Path $env:APPDATA 'XiaomiViewer\config.json'
$logPath    = Join-Path $env:APPDATA 'XiaomiViewer\xiaomi-viewer.log'
$backupPath = "$configPath.probe-backup"
$logBackupPath = "$logPath.probe-backup"

if (-not (Test-Path $exe -PathType Leaf)) { throw "Viewer executable not found: $exe" }
if (-not (Test-Path $configPath)) { throw "No config at $configPath" }
if (Get-Process -Name 'XiaomiViewer' -ErrorAction SilentlyContinue) {
    throw 'Close Xiaomi Viewer before running this probe.'
}
if ((Test-Path $backupPath) -or (Test-Path $logBackupPath)) {
    throw "A probe backup already exists. Inspect it before running again."
}
if ($SecondsPerRun -lt 1) { throw 'SecondsPerRun must be at least 1.' }
if ($CooldownSeconds -lt 0) { throw 'CooldownSeconds cannot be negative.' }

$hadLog = Test-Path $logPath
$backupCreated = $false
$logBackupCreated = $false
$results = @()
$cases = @(
    foreach ($transport in $Transports) {
        foreach ($q in $Qualities) {
            [PSCustomObject]@{
                Quality   = $q
                Transport = $transport
            }
        }
    }
)

try {
    Copy-Item $configPath $backupPath
    $backupCreated = $true
    if ($hadLog) {
        Copy-Item $logPath $logBackupPath
        $logBackupCreated = $true
    }
    Write-Host "config backed up to $backupPath" -ForegroundColor DarkGray

    for ($caseIndex = 0; $caseIndex -lt $cases.Count; $caseIndex++) {
        $case = $cases[$caseIndex]
        $config = Get-Content $backupPath -Raw | ConvertFrom-Json

        $found = $false
        foreach ($cam in $config.cameras) {
            if ($cam.did -eq $Did) {
                $cam.enabled = $true
                $cam.quality = $case.Quality
                if ($cam.PSObject.Properties['audio']) {
                    $cam.audio = $false
                }
                if ($case.Transport -eq 'auto') {
                    $cam.transport = ''
                } elseif ($case.Transport -ne 'current') {
                    $cam.transport = $case.Transport
                }
                $found = $true
            } else {
                $cam.enabled = $false
            }
        }
        if (-not $found) { throw "No camera with did $Did in the config." }

        $config | ConvertTo-Json -Depth 10 | Set-Content $configPath -Encoding UTF8
        Remove-Item $logPath -ErrorAction SilentlyContinue

        Write-Host "==> quality $($case.Quality), transport $($case.Transport)" -ForegroundColor Cyan
        $proc = Start-Process $exe -PassThru
        try {
            Start-Sleep -Seconds $SecondsPerRun
        } finally {
            if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
        }
        Start-Sleep -Seconds 2

        $log = if (Test-Path $logPath) { Get-Content $logPath -Raw } else { '' }

        $sizes = @(
            foreach ($match in [regex]::Matches(
                    $log,
                    'video output pipeline ready at (\d+x\d+) from a (\d+x\d+) decoder surface')) {
                '{0} (surface {1})' -f $match.Groups[1].Value, $match.Groups[2].Value
            }
        )
        $res = if ($sizes.Count -gt 0) { $sizes -join ' -> ' } else { '-' }
        $codec = if ($log -match 'first keyframe, codec=(\S+)') { $matches[1] } else { '-' }
        $proto = if ($log -match 'connected over (\S+) to') { $matches[1] } else { '-' }
        $ended = ([regex]::Matches($log, 'session ended')).Count
        $err = if ($log -match 'could not open stream: (.+)') { $matches[1].Trim() } else { '' }

        $results += [PSCustomObject]@{
            Quality            = $case.Quality
            RequestedTransport = $case.Transport
            ResolutionChanges  = $res
            Codec              = $codec
            Transport          = $proto
            SessionEnds        = $ended
            Error              = $err
        }

        Write-Host "    $res  $codec  $proto  session-ends=$ended $err" -ForegroundColor DarkGray

        if ($caseIndex -lt ($cases.Count - 1) -and $CooldownSeconds -gt 0) {
            Write-Host "    waiting $CooldownSeconds seconds before the next connection" -ForegroundColor DarkGray
            Start-Sleep -Seconds $CooldownSeconds
        }
    }
} finally {
    try {
        if ($backupCreated) {
            Copy-Item $backupPath $configPath -Force
            Remove-Item $backupPath -Force
        }
    } finally {
        if ($logBackupCreated) {
            Copy-Item $logBackupPath $logPath -Force
            Remove-Item $logBackupPath -Force
        } elseif (-not $hadLog) {
            Remove-Item $logPath -ErrorAction SilentlyContinue
        }
        Write-Host "config and prior log state restored" -ForegroundColor DarkGray
    }
}

Write-Host ""
$results | Format-Table -AutoSize
