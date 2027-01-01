<#
  RuBi - install the headset part on the Steam Frame over SSH.

  The headset part is Steam Link Pyrowave's Frame package (same author), shipped in frame\ next to this script and
  installed with full colour on. It rebuilds the packed full colour picture on the Frame. It needs SSH on the Frame
  once (Desktop Mode, Konsole: "passwd" to set a password, then "sudo systemctl enable --now sshd") and the Windows
  OpenSSH client (built into Windows 10/11). You type the Frame password yourself when ssh asks; it is never stored.

  Sign-in key: the first install makes an SSH key for this PC (%LOCALAPPDATA%\RuBi\ssh) and adds it to
  the Frame (~/.ssh/authorized_keys), so it asks for the password once and later installs need none. -Uninstall takes
  the key off the Frame again. -NoKey: no key, the password every time.

    Install-Frame.cmd                      asks for the Frame's address, then installs or updates
    .\Install-Frame.ps1 -Frame <address>   e.g. -Frame steamframe.local or the IP address from the Frame's Wi-Fi settings
    .\Install-Frame.ps1 -Uninstall         removes it from the Frame again
    -Reboot / -NoReboot   reboot the Frame afterwards / don't (default: the Frame asks)
    -Package <file>       install this Frame package instead of the one in frame\
    -NoKey                don't use or set up the sign-in key
    -Yes                  with -Uninstall: don't ask whether to remove it (the PC uninstaller has asked already)
#>
param(
    [string]$Frame = '',
    [string]$User = 'steamos',
    [switch]$Uninstall,
    [switch]$Reboot,
    [switch]$NoReboot,
    [string]$Package = '',
    [switch]$NoKey,
    [switch]$Yes,
    [switch]$FromApp    # started from the app: keep the window open at the end
)
$ErrorActionPreference = 'Stop'
$data = Join-Path $env:LOCALAPPDATA 'RuBi'
$state = Join-Path $data 'headset.txt'

function Read-State {
    $s = @{}
    if (Test-Path $state) {
        foreach ($l in Get-Content $state) { if ($l -match '^([a-z_]+)=(.*)$') { $s[$Matches[1]] = $Matches[2] } }
    }
    return $s
}
function Save-State($s) {
    New-Item -ItemType Directory -Force -Path $data | Out-Null
    Set-Content -Encoding ASCII -Path $state -Value (($s.GetEnumerator() | Sort-Object Name | ForEach-Object { "$($_.Name)=$($_.Value)" }))
}
# ---- sign-in key ----
$keyDir = Join-Path $data 'ssh'
$key = Join-Path $keyDir 'id_ed25519'
$keyName = "rubi@$($env:COMPUTERNAME -replace '[^A-Za-z0-9_.-]', '')"
# ServerAlive: a Frame that restarts can leave the Wi-Fi without closing the connection, and ssh would wait for it for minutes
$base = @('-o', 'StrictHostKeyChecking=accept-new', '-o', 'ServerAliveInterval=5', '-o', 'ServerAliveCountMax=3')
# Windows' own OpenSSH first: other copies on PATH (Git, MSYS2, Cygwin) read "C:\..." as a host name and keep their
# own keys and known hosts.
function Find-Tool($name) {
    $p = Join-Path $env:SystemRoot "System32\OpenSSH\$name.exe"
    if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
    $c = Get-Command "$name.exe" -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($c) { return $c.Source }
    return $null
}
$sshExe = Find-Tool 'ssh'
$scpExe = Find-Tool 'scp'
# Only once this PC's key is known to work does ssh use it alone (IdentitiesOnly avoids "too many authentication
# failures" with many keys loaded). Until then ssh signs in exactly as it does in a normal PowerShell window: the
# user's own keys, agent and ~/.ssh/config, or the password.
$script:keyOk = $false
function Get-SshArgs { if ($script:keyOk) { return $base + @('-i', $key, '-o', 'IdentitiesOnly=yes') } return $base }
function Get-PublicKey { return (Get-Content "$key.pub" | Select-Object -First 1).Trim() }
function Test-Key($target) {
    if ($NoKey -or -not (Test-Path $key)) { return $false }
    # Windows PowerShell 5.1 (what the app starts) makes redirected ssh errors fatal under 'Stop': a key the Frame
    # doesn't have yet ended the whole install with "Permission denied (publickey,password)." before any password prompt.
    $ErrorActionPreference = 'Continue'
    & $sshExe @base -i $key -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10 $target true 2>&1 | Out-Null
    $script:keyOk = ($LASTEXITCODE -eq 0)
    return $script:keyOk
}
# Makes the key (once) and adds it to the Frame. Returns $true if the key works afterwards.
function Initialize-Key($target) {
    if ($NoKey) { return $false }
    if (Test-Key $target) { Write-Host 'Signing in with this PC''s key (no password needed).'; return $true }
    if (-not (Test-Path $key)) {
        $kg = Find-Tool 'ssh-keygen'
        if (-not $kg) { Write-Warning 'ssh-keygen is missing: continuing with the password.'; return $false }
        New-Item -ItemType Directory -Force -Path $keyDir | Out-Null
        # Start-Process passes the command line as written, so -N "" reaches ssh-keygen as an empty passphrase
        Start-Process -FilePath $kg -ArgumentList "-q -t ed25519 -N `"`" -C $keyName -f `"$key`"" -NoNewWindow -Wait
        if (-not (Test-Path "$key.pub")) { Write-Warning 'Could not make a key: continuing with the password.'; return $false }
    }
    $pub = Get-PublicKey
    Write-Host ''
    Write-Host 'Setting up a sign-in key so later installs need no password. Type the Frame password below (just this once).'
    Write-Host "  The key stays on this PC ($keyDir) and is added to ~/.ssh/authorized_keys on the Frame."
    Write-Host '  Anyone who can read your Windows files could use it to open a terminal on the Frame, like the password.'
    Write-Host '  Remove from the Frame takes it off the Frame again.'
    # Password only (PubkeyAuthentication=no): the user's own keys can't ask for their passphrase, which looks just like
    # the Frame's password prompt. The key goes in on stdin (no quotes for Windows to mangle), awk drops Windows' \r, and
    # the chmods are sshd's rule (it ignores authorized_keys that others can write to).
    $cmd = 'umask 077; mkdir -p ~/.ssh; awk ''{sub(/\r$/,e)} NF'' > ~/.ssh/.rubi_key; touch ~/.ssh/authorized_keys; ' +
           'chmod go-w ~; chmod 700 ~/.ssh; chmod 600 ~/.ssh/authorized_keys; ' +
           'grep -qxFf ~/.ssh/.rubi_key ~/.ssh/authorized_keys || cat ~/.ssh/.rubi_key >> ~/.ssh/authorized_keys; ' +
           'rm -f ~/.ssh/.rubi_key'
    $pub | & $sshExe @base -o PubkeyAuthentication=no $target $cmd
    if ($LASTEXITCODE -ne 0) { Write-Warning 'Could not add the key on the Frame: continuing with the password.'; return $false }
    if (Test-Key $target) { Write-Host 'Key set up: no more passwords for this Frame.' -ForegroundColor Green; return $true }
    Write-Warning 'The Frame did not accept the key: continuing with the password.'
    return $false
}

function Finish($code) {
    if ($FromApp) { Write-Host ''; Read-Host 'Press Enter to close this window' | Out-Null }
    exit $code
}

try {
    $title = if ($Uninstall) { 'remove the headset part' } else { 'install the headset part' }
    Write-Host "RuBi - $title" -ForegroundColor Cyan
    if (-not $sshExe -or -not $scpExe) { throw 'The Windows OpenSSH client is missing: Settings > System > Optional features > add "OpenSSH Client".' }

    $s = Read-State
    if (-not $Frame) {
        $last = $s['frame']
        $prompt = if ($last) { "Steam Frame address [$last]" } else { 'Steam Frame address (its name, e.g. steamframe.local, or its IP address)' }
        $Frame = "$(Read-Host $prompt)".Trim()
        if (-not $Frame) { $Frame = $last }
        if (-not $Frame) { throw 'No address given.' }
    }
    # "steamos@address" typed as the address (as in a plain ssh command) is fine too
    if ($Frame -match '^([^@\s]+)@(.+)$') { $User = $Matches[1]; $Frame = $Matches[2] }
    $target = "$User@$Frame"
    $rb = if ($Reboot) { ' --reboot' } elseif ($NoReboot) { ' --no-reboot' } else { '' }

    if ($Uninstall) {
        if (-not $Yes) {
            Write-Host ''
            Write-Host 'This removes the headset part (~/.local/lib/slp and its Vulkan layer file) from the Frame, and this'
            Write-Host 'PC''s sign-in key from ~/.ssh/authorized_keys there.'
            Write-Host 'Steam Link Pyrowave uses the same headset part: if you also use Pyrowave, it stops working too.'
            if ("$(Read-Host 'Remove it? [y/N]')".Trim() -notmatch '^[yY]') { Write-Host 'Nothing changed.'; Finish 0 }
        }
        # Asked here, not by uninstall.sh: a reboot drops the connection, and ssh reports that exactly like a Frame it
        # never reached (255). So the removal is a session of its own that has to succeed, and the reboot comes after it.
        $restart = if ($Reboot) { $true } elseif ($NoReboot) { $false }
                   else { "$(Read-Host 'Reboot the Frame afterwards to finish? [Y/n]')".Trim() -notmatch '^[nN]' }
        $haveKey = Test-Key $target
        if (-not $haveKey) { Write-Host "Connecting to $target (ssh asks for the Frame password)..." }
        $unkey = ''
        if (Test-Path "$key.pub") {
            # goes last, together with the reboot: the sessions before it still sign in with the key
            $pub = Get-PublicKey
            $unkey = "f=~/.ssh/authorized_keys; if [ -f `$f ]; then (umask 077; grep -vxF '$pub' `$f > `$f.rubi; mv `$f.rubi `$f); fi; "
        }
        $quiet = if ($restart) { " | grep -v '^Not rebooting'" } else { '' }     # it reboots right after
        $remove = "if [ -f ~/.local/lib/slp/uninstall.sh ]; then bash ~/.local/lib/slp/uninstall.sh --no-reboot$quiet; else echo 'The headset part was not installed.'; fi"
        if (-not $restart) { $remove = "$remove && { $unkey true; }" }
        & $sshExe @(Get-SshArgs) -t $target $remove
        if ($LASTEXITCODE -eq 255) { throw 'Could not sign in to the Frame, so nothing was removed there. Is it on and awake, with SSH turned on, and is the address right?' }
        if ($LASTEXITCODE -ne 0) { throw "Removing failed (ssh exit code $LASTEXITCODE; see the messages above)." }
        $s['frame'] = $(if ($User -eq 'steamos') { $Frame } else { $target }); $s['version'] = ''; $s['removed'] = '1'; $s['when'] = (Get-Date -Format 'yyyy-MM-dd HH:mm')
        Save-State $s
        Write-Host 'Headset part removed.' -ForegroundColor Green
        if ($restart) {
            Write-Host 'Rebooting the Frame. If it does not restart by itself, please reboot it by hand.'
            if (-not $haveKey) { Write-Host 'ssh asks for the Frame password once more for this.' }
            & $sshExe @(Get-SshArgs) -t $target "$unkey systemctl reboot 2>/dev/null || sudo systemctl reboot"
        }
        Finish 0
    }

    $from = if ($Package) { $Package } else { Join-Path $PSScriptRoot 'frame' }
    if (Test-Path -LiteralPath $from -PathType Leaf) { $pkg = Get-Item -LiteralPath $from }
    else {
        $pkg = Get-ChildItem -LiteralPath $from -Filter 'SteamLinkPyrowave-Frame-*.tar.gz' -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | Select-Object -First 1
    }
    if (-not $pkg) { throw "The headset package is missing ($from\SteamLinkPyrowave-Frame-*.tar.gz). Reinstall RuBi." }
    $version = $pkg.Name -replace '^SteamLinkPyrowave-Frame-', '' -replace '\.tar\.gz$', ''
    $dir = $pkg.Name -replace '\.tar\.gz$', ''

    Write-Host ''
    Write-Host "Headset package $version. What it changes on the Frame:"
    Write-Host '  - adds ~/.local/lib/slp (the decoder layer and its tools) and one Vulkan layer file in'
    Write-Host '    ~/.local/share/vulkan/implicit_layer.d, both in your home folder'
    Write-Host '  - with full colour on, Steam Link and the SteamVR compositor load that layer: it rebuilds the packed'
    Write-Host '    full colour picture after decoding; normal streams pass straight through'
    Write-Host '  - nothing in SteamOS, SteamVR or the system is changed; Remove (or ~/.local/lib/slp/uninstall.sh) undoes it'
    Write-Host ''
    Write-Host 'Full colour hooks into the SteamVR compositor, so a SteamOS or SteamVR update can break it until a new' -ForegroundColor Yellow
    Write-Host 'headset part is out. If the picture looks wrong or SteamVR misbehaves after an update, set Colour to Off' -ForegroundColor Yellow
    Write-Host 'in the RuBi app; if that does not fix it, use Remove from the Frame.' -ForegroundColor Yellow
    Write-Host ''
    if (-not (Initialize-Key $target)) { Write-Host "ssh may ask for the Frame password twice: once to copy, once to install." }
    Write-Host "Copying to $target..."
    & $scpExe @(Get-SshArgs) $pkg.FullName "${target}:/tmp/$($pkg.Name)"
    if ($LASTEXITCODE -ne 0) { throw 'Copy failed. Is SSH turned on on the Frame, and is the address right? (see the steps on the Headset page)' }
    # Asked here, not by install.sh, and the restart is a session of its own, as for the removal: it drops the connection, and
    # ssh reports that exactly like a Frame it couldn't reach or sign in to (255). So the install has to succeed by itself.
    $restart = if ($Reboot) { $true } elseif ($NoReboot) { $false }
               else { "$(Read-Host 'Restart the Frame afterwards to finish? [Y/n]')".Trim() -notmatch '^[nN]' }
    $cmd = "set -o pipefail; cd /tmp && rm -rf '$dir' && tar -xzf '$($pkg.Name)' && bash '$dir/install.sh' --full-colour --no-reboot | grep -v '^Not rebooting'; r=`$?; " +
           "rm -rf '/tmp/$dir' '/tmp/$($pkg.Name)'; exit `$r"
    Write-Host 'Installing on the Frame...'
    & $sshExe @(Get-SshArgs) -t $target $cmd
    if ($LASTEXITCODE -ne 0) { throw "Install on the Frame failed (ssh exit code $LASTEXITCODE; see the messages above)." }
    $s['frame'] = $(if ($User -eq 'steamos') { $Frame } else { $target }); $s['version'] = $version; $s['removed'] = '0'; $s['restart'] = '1'; $s['when'] = (Get-Date -Format 'yyyy-MM-dd HH:mm')
    Save-State $s
    Write-Host ''
    Write-Host 'Headset part installed with full colour on.' -ForegroundColor Green
    if ($restart) {
        Write-Host 'Restarting the Frame (this can take up to 15 seconds to finish here). If it does not restart by itself, please restart it by hand.'
        $sshLog = [IO.Path]::GetTempFileName()
        & $sshExe @(Get-SshArgs) -E $sshLog -t $target 'systemctl reboot 2>/dev/null || sudo systemctl reboot'
        $code = $LASTEXITCODE
        $said = "$(Get-Content -Raw -LiteralPath $sshLog -ErrorAction SilentlyContinue)"
        Remove-Item -LiteralPath $sshLog -ErrorAction SilentlyContinue
        # 255 with one of these: it never got in. Any other 255 is the restart dropping the connection.
        $noEntry = $said -match 'Permission denied|ssh: connect to host|Could not resolve|Host key verification failed'
        if ($code -eq 0 -or ($code -eq 255 -and -not $noEntry)) { $s['restart'] = '0'; Save-State $s }
    }
    if ($s['restart'] -eq '1') {
        Write-Host ''
        Write-Host 'NOT FINISHED YET: restart the Frame. Until then full colour looks wrong.' -ForegroundColor Yellow
        Write-Host ''
    }
    Write-Host 'After the Frame has rebooted, start SteamVR and connect with Steam Link as usual.'
    Finish 0
} catch {
    Write-Host ''
    Write-Host $_.Exception.Message -ForegroundColor Red
    Finish 1
}
