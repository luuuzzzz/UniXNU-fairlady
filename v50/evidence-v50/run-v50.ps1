# v50 real-device run: resident Ace5-style loader on CPU0 + XNU live mailbox on CPU4.
# One RAM-only attempt only. No flash, no erase, no UFS/GPT/userdata/NVRAM writes, no persistent set_active.
# Flow: fastboot boot v50 firmware -> wait fairlady-uefi -> stage v50 payload -> oem ramdisk
#       -> poll oem live-log + oem screenshot through the resident loader -> oem reboot -> observe re-enumeration.
$ErrorActionPreference = 'Continue'
$adb = 'C:\Program Files\沙漏验机\Resources\Application\adb\winnt-x64\adb.exe'
$fb  = 'C:\Program Files\沙漏验机\Resources\Application\adb\winnt-x64\fastboot.exe'
$adbPort = 5037
$old = '3B164G01TZH00000'
$uefiSerial = 'fairlady-uefi'
$firmware = Join-Path $PSScriptRoot 'Mu-fairlady-v50.img'
$payload  = Join-Path $PSScriptRoot 'Mu-fairlady-payload-v50.img'
$runlog   = Join-Path $PSScriptRoot 'fastboot_v50.log'
$script:lines = New-Object System.Collections.Generic.List[string]
$script:captures = New-Object System.Collections.Generic.List[object]

function W([string]$s) {
    $line = "[{0}] {1}" -f (Get-Date -Format 'HH:mm:ss.fff'), $s
    [void]$script:lines.Add($line)
    Write-Host $line
}
function Flush-Log { $script:lines | Set-Content -LiteralPath $runlog -Encoding UTF8 }
function Get-AdbDevices { return ((& $adb -P $adbPort devices -l 2>&1 | Out-String).Trim()) }
function Get-FastbootDevices { return ((& $fb devices 2>&1 | Out-String).Trim()) }
function Resolve-AdbPort {
    $candidates = New-Object System.Collections.Generic.List[int]
    [void]$candidates.Add(5037)
    try {
        Get-CimInstance Win32_Process -Filter "Name='adb.exe'" -ErrorAction SilentlyContinue | ForEach-Object {
            if ($_.CommandLine -match 'tcp:(\d+)') {
                $cand = [int]$Matches[1]
                if (-not $candidates.Contains($cand)) { [void]$candidates.Add($cand) }
            }
        }
    } catch {}
    foreach ($p in $candidates) {
        $probe = ((& $adb -P $p devices -l 2>&1 | Out-String).Trim())
        if ($probe -match [regex]::Escape($old)) { return $p }
    }
    return 5037
}
function Invoke-Fb([string[]]$argsList, [string]$label) {
    $out = (& $fb @argsList 2>&1 | Out-String).Trim()
    $rc = $LASTEXITCODE
    W "$label => exit=$rc`n$out"
    return @{ Out = $out; Exit = $rc }
}
function Invoke-FbTimed([string[]]$argsList, [string]$label, [int]$timeoutMs = 1500, [switch]$Quiet) {
    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $fb
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $psi.Arguments = (($argsList | ForEach-Object { '"' + ([string]$_ -replace '"','\"') + '"' }) -join ' ')
    $p = [System.Diagnostics.Process]::new()
    $p.StartInfo = $psi
    [void]$p.Start()
    $outTask = $p.StandardOutput.ReadToEndAsync()
    $errTask = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit($timeoutMs)) {
        try { $p.Kill() } catch {}
        Start-Sleep -Milliseconds 80
        if (-not $Quiet) { W "$label => TIMEOUT after ${timeoutMs}ms" }
        return @{ Out = ''; Exit = -999; TimedOut = $true }
    }
    $p.WaitForExit()
    $out = (($outTask.Result + "`n" + $errTask.Result).Trim())
    $rc = $p.ExitCode
    if (-not $Quiet) { W "$label => exit=$rc`n$out" }
    return @{ Out = $out; Exit = $rc; TimedOut = $false }
}

if (Test-Path -LiteralPath $runlog) { Remove-Item -LiteralPath $runlog -Force }
W '=== v50 real-device run: resident CPU0 loader + XNU live mailbox, one RAM-only fastboot; no flash/erase ==='
$fwHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $firmware).Hash.ToLower()
$plHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $payload).Hash.ToLower()
W "firmware: $firmware | $((Get-Item -LiteralPath $firmware).Length) bytes | sha256 $fwHash"
W "payload : $payload | $((Get-Item -LiteralPath $payload).Length) bytes | sha256 $plHash"
if ($fwHash -ne '2de26c5dc4718cd7d1984b54c5b9244dde1f989ec7a087b533b67e10f80f13d0') { W 'ABORT: firmware sha256 mismatch'; Flush-Log; exit 10 }
if ($plHash -ne '652b1729ac4a8cc56abc84a828c4c202c3b37588b42c68776934fe2008c1c90e') { W 'ABORT: payload sha256 mismatch'; Flush-Log; exit 11 }

$adbPort = Resolve-AdbPort
$adbOut = Get-AdbDevices
W "adb -P $adbPort devices: [$($adbOut -replace "`r?`n", ' | ')]"
$fbNow = Get-FastbootDevices
W "fastboot devices: [$($fbNow -replace "`r?`n", ' | ')]"
if ($adbOut -match $old) {
    W "adb -P $adbPort -s $old reboot bootloader"
    $ro = (& $adb -P $adbPort -s $old reboot bootloader 2>&1 | Out-String).Trim()
    $rrc = $LASTEXITCODE
    W "adb reboot bootloader => exit=$rrc out=[$ro]"
} elseif ($fbNow -notmatch [regex]::Escape($old)) {
    W 'ABORT: phone neither in adb nor in bootloader fastboot'
    Flush-Log; exit 12
}
$t0 = Get-Date; $seen = $false; $last = ''
while (((Get-Date) - $t0).TotalSeconds -lt 60) {
    $o = Get-FastbootDevices
    if ($o -ne $last) { W ("fastboot devices (wait bootloader): [{0}]" -f ($o -replace "`r?`n", ' | ')); $last = $o }
    if ($o -match ([regex]::Escape($old) + '\s+fastboot')) { $seen = $true; break }
    Start-Sleep -Milliseconds 400
}
if (-not $seen) { W 'ABORT: bootloader fastboot device not seen'; Flush-Log; exit 13 }
W ("bootloader device seen after {0:n1}s" -f ((Get-Date) - $t0).TotalSeconds)

$boot = Invoke-Fb @('-s', $old, 'boot', $firmware) 'fastboot boot Mu-fairlady-v50.img'
$tBoot = Get-Date
if ($boot.Exit -ne 0) { W 'ABORT: fastboot boot failed'; Flush-Log; exit 14 }
$seenUefi = $false; $lastUefi = ''
while (((Get-Date) - $tBoot).TotalSeconds -lt 120) {
    $o = Get-FastbootDevices
    if ($o -ne $lastUefi) { W ("fastboot devices (wait {0}): [{1}]" -f $uefiSerial, ($o -replace "`r?`n", ' | ')); $lastUefi = $o }
    if ($o -match ([regex]::Escape($uefiSerial) + '\s+fastboot')) { $seenUefi = $true; break }
    Start-Sleep -Milliseconds 300
}
if (-not $seenUefi) { W "ABORT: $uefiSerial not seen within 120s"; Flush-Log; exit 15 }
W ("$uefiSerial seen after {0:n1}s" -f ((Get-Date) - $tBoot).TotalSeconds)
Start-Sleep -Milliseconds 600
$stage = Invoke-Fb @('-s', $uefiSerial, 'stage', $payload) 'fastboot stage v50 payload'
if ($stage.Exit -ne 0) { W 'ABORT: fastboot stage failed'; Flush-Log; exit 16 }
$ram = Invoke-Fb @('-s', $uefiSerial, 'oem', 'ramdisk') 'fastboot oem ramdisk'
$tRam = Get-Date
if ($ram.Exit -ne 0) { W 'ABORT: fastboot oem ramdisk failed'; Flush-Log; exit 17 }
Start-Sleep -Milliseconds 2000

# Resident observation: CPU0 should stay on USB fastboot; CPU4 runs XNU. Poll live mailbox and screen.
$observeWindow = 120.0
$observeUntil = $tRam.AddSeconds($observeWindow)
$lastDev = '__init__'; $seq = 0; $lastShotAt = -99.0; $lastLiveText = ''
$resetSeen = $false; $resetAt = $null; $panicSeenAt = $null; $panicShot = $false
while ((Get-Date) -lt $observeUntil) {
    $el = ((Get-Date) - $tRam).TotalSeconds
    $dev = Get-FastbootDevices
    if ($dev -ne $lastDev) { W ("poll[{0:n2}s] devices: [{1}]" -f $el, ($dev -replace "`r?`n", ' | ')); $lastDev = $dev }
    if ($dev -match [regex]::Escape($uefiSerial)) {
        $seq++
        $label = ('{0:000}_{1:0.0}s' -f $seq, $el) -replace '\.','p'
        $lg = Invoke-FbTimed @('-s', $uefiSerial, 'oem', 'live-log') ("oem live-log #{0}" -f $seq) 1500
        if ($lg.Exit -eq 0 -and $lg.Out -match 'OKAY') {
            $livePath = Join-Path $PSScriptRoot ("v50_live_log_{0}.txt" -f $label)
            $gs = Invoke-FbTimed @('-s', $uefiSerial, 'get_staged', $livePath) ("get_staged live-log {0}" -f $label) 2500
            if ((Test-Path -LiteralPath $livePath) -and ((Get-Item -LiteralPath $livePath).Length -gt 0)) {
                $li = Get-Item -LiteralPath $livePath; $lh = (Get-FileHash -Algorithm SHA256 -LiteralPath $livePath).Hash.ToLower()
                $lt = [System.IO.File]::ReadAllText($livePath)
                $changed = ($lt -ne $lastLiveText); $lastLiveText = $lt
                W ("LIVE-LOG SAVED #{0} at {1:n2}s: {2} bytes sha256 {3} changed={4}" -f $seq, $el, $li.Length, $lh, $changed)
                [void]$script:captures.Add([pscustomobject]@{kind='live-log';seq=$seq;label=$label;path=$livePath;bytes=$li.Length;sha256=$lh;at=$el;changed=$changed})
                if (($lt -match 'owner=2\b') -and ($null -eq $panicSeenAt)) { $panicSeenAt = Get-Date; W ("PANIC OBSERVED IN LIVE-LOG at {0:n2}s" -f $el) }
            } else { W ("live-log {0} missing/empty" -f $label) }
        }
        if ((($el - $lastShotAt) -ge 5.0) -or (($null -ne $panicSeenAt) -and (-not $panicShot))) {
            $shotPath = Join-Path $PSScriptRoot ("v50_screen_{0}.bmp" -f $label)
            $ss = Invoke-FbTimed @('-s', $uefiSerial, 'oem', 'screenshot') ("oem screenshot at {0:n2}s" -f $el) 1500
            if ($ss.Exit -eq 0 -and $ss.Out -match 'OKAY') {
                $gs2 = Invoke-FbTimed @('-s', $uefiSerial, 'get_staged', $shotPath) ("get_staged screenshot {0}" -f $label) 2500
                if ((Test-Path -LiteralPath $shotPath) -and ((Get-Item -LiteralPath $shotPath).Length -gt 0)) {
                    $si = Get-Item -LiteralPath $shotPath; $sh = (Get-FileHash -Algorithm SHA256 -LiteralPath $shotPath).Hash.ToLower()
                    W ("SCREENSHOT SAVED {0}: {1} bytes sha256 {2}" -f $label, $si.Length, $sh)
                    [void]$script:captures.Add([pscustomobject]@{kind='screenshot';seq=$seq;label=$label;path=$shotPath;bytes=$si.Length;sha256=$sh;at=$el})
                } else { W ("screenshot {0} missing/empty" -f $label) }
            }
            $lastShotAt = $el
            if ($null -ne $panicSeenAt) { $panicShot = $true }
        }
        Flush-Log
        if (($null -ne $panicSeenAt) -and (((Get-Date) - $panicSeenAt).TotalSeconds -ge 3.0)) {
            W 'panic live-log captured; leaving observe loop to send oem reboot'
            break
        }
        Start-Sleep -Milliseconds 250
        continue
    }
    $adbObs = ((Get-AdbDevices) -replace "`r?`n", ' | ')
    if ($adbObs -match $old) {
        $resetSeen = $true; $resetAt = $el
        W ("ANDROID ADB OBSERVED at {0:n2}s after oem ramdisk: [{1}]" -f $el, $adbObs)
        break
    }
    Start-Sleep -Milliseconds 250
}

# Remote restart requested through the resident CPU0 loader when still present.
$rebootSent = $false
$devAtEnd = Get-FastbootDevices
if ($devAtEnd -match [regex]::Escape($uefiSerial)) {
    $el = ((Get-Date) - $tRam).TotalSeconds
    W ("sending oem reboot through resident loader at {0:n2}s" -f $el)
    $rb = Invoke-FbTimed @('-s', $uefiSerial, 'oem', 'reboot') 'oem reboot (resident)' 2500
    $rebootSent = ($rb.Exit -eq 0)
} else {
    W "resident $uefiSerial no longer visible at end of window"
}
if (-not $resetSeen) {
    $resetDeadline = (Get-Date).AddSeconds(90)
    while ((Get-Date) -lt $resetDeadline) {
        $elObs = ((Get-Date) - $tRam).TotalSeconds
        $fbObs = ((Get-FastbootDevices) -replace "`r?`n", ' | ')
        $adbObs = ((Get-AdbDevices) -replace "`r?`n", ' | ')
        if (($adbObs -match $old) -or ($fbObs -match [regex]::Escape($old))) {
            $resetSeen = $true; $resetAt = $elObs
            W ("REMOTE REBOOT OBSERVED at {0:n2}s after oem ramdisk: adb=[{1}] fastboot=[{2}]" -f $elObs, $adbObs, $fbObs)
            break
        }
        W ("post-reboot[{0:n2}s] fastboot=[{1}] adb=[{2}]" -f $elObs, $fbObs, $adbObs)
        Start-Sleep -Milliseconds 500
    }
}
W ("rebootSent={0} resetSeen={1} resetAt={2} captures={3}" -f $rebootSent, $resetSeen, $resetAt, $script:captures.Count)
W ("final fastboot devices: [{0}]" -f ((Get-FastbootDevices) -replace "`r?`n", ' | '))
W ("final adb -P $adbPort devices: [{0}]" -f ((Get-AdbDevices) -replace "`r?`n", ' | '))
W '=== done (RAM-only; no flash/erase/UFS write) ==='
Flush-Log
