# Alien: Isolation Multiplayer -- co-op on (Together) or off (Solo). Who hosts is not set here: a game started with Steam's
# "Join Game" is the friend, any other start is the host. Host and Join fix one side, as before 0.10.32.
# Edits only aimp.ini next to the game (and keeps a backup). Run with the game closed.
param([Parameter(Mandatory = $true)][ValidateSet('Together', 'Solo', 'Host', 'Join')][string]$Mode)
$ErrorActionPreference = 'Stop'

function Done($code) { Read-Host "`nPress Enter to close"; exit $code }

# --- locate the game through Steam (same as Install.ps1) --------------------
$steamPath = $null
foreach ($key in @('HKCU:\Software\Valve\Steam', 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam')) {
    try {
        $p = Get-ItemProperty -Path $key -ErrorAction Stop
        if ($p.SteamPath) { $steamPath = $p.SteamPath; break }
        if ($p.InstallPath) { $steamPath = $p.InstallPath; break }
    } catch {}
}
if (-not $steamPath) { Write-Host 'Steam not found in the registry.' -ForegroundColor Red; Done 1 }
$steamPath = $steamPath -replace '/', '\'
$libraries = @($steamPath)
$vdf = Join-Path $steamPath 'steamapps\libraryfolders.vdf'
if (Test-Path $vdf) {
    foreach ($m in [regex]::Matches((Get-Content $vdf -Raw), '"path"\s*"([^"]+)"')) { $libraries += ($m.Groups[1].Value -replace '\\\\', '\') }
}
$gameDir = $null
foreach ($lib in $libraries) {
    $candidate = Join-Path $lib 'steamapps\common\Alien Isolation'
    if (Test-Path (Join-Path $candidate 'AI.exe')) { $gameDir = $candidate; break }
}
if (-not $gameDir) { Write-Host 'Alien: Isolation is not installed in any Steam library.' -ForegroundColor Red; Done 1 }
$ini = Join-Path $gameDir 'aimp.ini'
if (-not (Test-Path (Join-Path $gameDir 'xinput1_3.dll')) -or -not (Test-Path $ini)) {
    Write-Host 'The mod is not installed yet. Run Install.bat first.' -ForegroundColor Red; Done 1
}
$exe = [IO.Path]::GetFullPath((Join-Path $gameDir 'AI.exe'))
foreach ($proc in @(Get-Process AI -ErrorAction SilentlyContinue)) {
    if ($proc.Path -and [IO.Path]::GetFullPath($proc.Path) -eq $exe) {
        Write-Host 'Close Alien: Isolation first, then run this again.' -ForegroundColor Red; Done 1
    }
}

# --- edit aimp.ini -----------------------------------------------------------
$text = [IO.File]::ReadAllText($ini)
Copy-Item $ini "$ini.bak" -Force
function Set-IniValue([string]$Section, [string]$Key, [string]$Value) {
    $sectionPattern = '(?ims)^\[' + [regex]::Escape($Section) + '\][^\r\n]*\r?\n(?<body>.*?)(?=^\[|\z)'
    $match = [regex]::Match($script:text, $sectionPattern)
    $line = "$Key = $Value"
    if (-not $match.Success) { $script:text += "`r`n[$Section]`r`n$line`r`n"; return }
    $body = $match.Groups['body'].Value
    $keyPattern = '(?im)^\s*' + [regex]::Escape($Key) + '\s*=[^\r\n]*'
    if ([regex]::IsMatch($body, $keyPattern)) { $body = [regex]::Replace($body, $keyPattern, [System.Text.RegularExpressions.MatchEvaluator] { param($m) $line }) }
    else { $body += "$line`r`n" }
    $script:text = $script:text.Substring(0, $match.Index) + "[$Section]`r`n$body" + $script:text.Substring($match.Index + $match.Length)
}
switch ($Mode) {
    'Together' {
        Set-IniValue 'net' 'mode' 'auto'; Set-IniValue 'net' 'multiplayer_alpha' '1'; Set-IniValue 'net' 'transport' 'steam'
        Set-IniValue 'net' 'peer_steamid' '0'
        Set-IniValue 'lobby' 'enabled' '1'; Set-IniValue 'lobby' 'type' 'friends'; Set-IniValue 'lobby' 'max_members' '2'
    }
    'Host' {
        Set-IniValue 'net' 'mode' 'host'; Set-IniValue 'net' 'multiplayer_alpha' '1'; Set-IniValue 'net' 'transport' 'steam'
        Set-IniValue 'net' 'peer_steamid' '0'
        Set-IniValue 'lobby' 'enabled' '1'; Set-IniValue 'lobby' 'type' 'friends'; Set-IniValue 'lobby' 'max_members' '2'
    }
    'Join' {
        Set-IniValue 'net' 'mode' 'client'; Set-IniValue 'net' 'multiplayer_alpha' '1'; Set-IniValue 'net' 'transport' 'steam'
        Set-IniValue 'net' 'peer_steamid' '0'
        Set-IniValue 'lobby' 'enabled' '0'
    }
    'Solo' {
        Set-IniValue 'net' 'mode' 'off'; Set-IniValue 'net' 'multiplayer_alpha' '0'
        Set-IniValue 'lobby' 'enabled' '0'
    }
}
Set-IniValue 'ownership' 'mode' 'window'; Set-IniValue 'ownership' 'yaw_gate' '1'
[IO.File]::WriteAllText($ini, $text)
Write-Host "Set to $Mode in $ini (previous copy: aimp.ini.bak)" -ForegroundColor Green
switch ($Mode) {
    'Together' { Write-Host 'Co-op is on. To host: start the game from Steam. To join: keep it CLOSED, right-click your friend in Steam and choose Join Game.' }
    'Host' { Write-Host 'Now start Alien: Isolation from Steam and wait in the main menu for your friend.' }
    'Join' { Write-Host 'Keep the game CLOSED. In your Steam friends list, right-click the host and choose Join Game.' }
    'Solo' { Write-Host 'Multiplayer is off. The game plays as normal single player.' }
}
Done 0
