<#
.SYNOPSIS
Records the owner's go-ahead for one Claude Code session to flash or enter the
bootloader of one device (Firmwright flash gate).

.DESCRIPTION
Run by the owner, by hand, in their own terminal. Claude never runs it: the
flash gate refuses any Claude command that names this script or writes to the
go-ahead folder, and this script refuses to run without an interactive console
or inside a Claude Code tool shell.

The file it writes is the only thing that lets the flash gate allow a flash or
bootloader command. It is valid for the one session named, the one device
named, and until it expires (12 hours by default).

.EXAMPLE
pwsh -File .claude\hooks\firmwright\New-GoAhead.ps1 -Device wio-tracker-l1-pro -Session 0f4c...
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Device,
    [Parameter(Mandatory)] [string] $Session,
    [ValidateRange(1, 24)] [int] $Hours = 12,
    [string] $Folder
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

if ($env:CLAUDECODE -or [Console]::IsInputRedirected) {
    throw 'Only the owner records a go-ahead, in their own terminal. This script does not run inside a Claude Code tool or with redirected input.'
}

$configPath = if ($env:FIRMWRIGHT_CONFIG) { $env:FIRMWRIGHT_CONFIG } else { Join-Path $PSScriptRoot 'config.json' }
$config = Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
$stateRoot = if ($env:FIRMWRIGHT_STATE_ROOT) { $env:FIRMWRIGHT_STATE_ROOT } else { $config.state_root }
if (-not $Folder) { $Folder = $config.go_ahead_dir.Replace('{state_root}', $stateRoot) }

$known = @($config.devices | ForEach-Object { $_.id }) + 'any'
if ($Device -notin $known) {
    throw "Unknown device '$Device'. Known: $($known -join ', ')."
}
if ($Session -notmatch '^[A-Za-z0-9._-]{8,}$') {
    throw 'The session ID looks wrong. Copy it from the flash gate message.'
}

Write-Host "Go-ahead for device '$Device', Claude Code session $Session, for $Hours hour(s)."
$words = Read-Host 'Your go-ahead, in your own words (for example: "Go ahead and flash the Wio on COM7")'
if ([string]::IsNullOrWhiteSpace($words)) { throw 'No go-ahead given; nothing recorded.' }
$words = ($words -replace '[\r\n]+', ' ').Trim()

$recorded = Get-Date
$expires = $recorded.AddHours($Hours)
New-Item -ItemType Directory -Force -Path $Folder | Out-Null
$name = '{0}-{1}-{2}.md' -f $recorded.ToString('yyyy-MM-dd'), $Device, $Session.Substring(0, 8)
$path = Join-Path $Folder $name

$lines = @(
    '# Firmwright go-ahead'
    ''
    "- device: $Device"
    "- session: $Session"
    "- owner-words: $words"
    "- recorded: $($recorded.ToString('yyyy-MM-ddTHH:mm:sszzz'))"
    "- expires: $($expires.ToString('yyyy-MM-ddTHH:mm:sszzz'))"
    '- scope: flash, bootloader'
    "- recorded-by: owner, New-GoAhead.ps1 run by hand on $env:COMPUTERNAME"
)
Set-Content -LiteralPath $path -Value $lines -Encoding utf8
Write-Host "Recorded: $path"
Write-Host 'Quote these words in the journal entry''s go-ahead field.'
