# v42 real-device run: SHNGROOT 3-window root on unixnu + packed 44GiB Data seed + NVRAM reserved area (hibernate diagnostics + 30s panic auto-reset)
# One RAM-only attempt only. No flash, no erase, no UFS/GPT writes, no persistent set_active.
# Flow: fastboot boot v11 firmware -> wait fairlady-uefi -> stage v42 payload -> oem ramdisk
#       -> timed oem log/screenshot capture -> post-disappearance observation.
# v42 payload: v42 kernel (NativeUfsRoot + VerifiedRoot 3-policy + SMMU retarget + hibern8-exit diagnostics + PSCI panic auto-reset 30s) + packed owner-data-44gib.dbr + v11 loaders
# (UniXNU.efi + DarwinBoot.efi) required by the frozen v11 payload volume contract.
$ErrorActionPreference = 'Continue'
$adb = 'C:\Program Files\沙漏验机\Resources\Application\adb\winnt-x64\adb.exe'
$fb  = 'C:\Program Files\沙漏验机\Resources\Application\adb\winnt-x64\fastboot.exe'
$adbPort = 5037
$proj = Split-Path -Parent $PSScriptRoot
$old = '3B164G01TZH00000'
$uefiSerial = 'fairlady-uefi'
$firmware = Join-Path (Split-Path -Parent $PSScriptRoot) 'v37\Mu-fairlady.img'
$payload  = Join-Path $PSScriptRoot 'Mu-fairlady-payload-v42.img'
$runlog   = Join-Path $PSScriptRoot 'fastboot_v42.log'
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
function Invoke-Fb([string[]]$argsList, [string]$label) {
    $out = (& $fb @argsList 2>&1 | Out-String).Trim()
    $rc = $LASTEXITCODE
    W "$label => exit=$rc`n$out"
    return @{ Out = $out; Exit = $rc }
}
function Invoke-FbTimed([string[]]$argsList, [string]$label, [int]$timeoutMs = 1200) {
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
        W "$label => TIMEOUT after ${timeoutMs}ms"
        return @{ Out = ''; Exit = -999; TimedOut = $true }
    }
    $p.WaitForExit()
    $out = (($outTask.Result + "`n" + $errTask.Result).Trim())
    $rc = $p.ExitCode
    W "$label => exit=$rc`n$out"
    return @{ Out = $out; Exit = $rc; TimedOut = $false }
}

if (Test-Path -LiteralPath $runlog) { Remove-Item -LiteralPath $runlog -Force }
W '=== v42 real-device run: SHNGROOT 3-window root on unixnu + packed 44GiB Data seed, v11 payload v42 (one RAM-only fastboot; no flash/erase) ==='
$fwHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $firmware).Hash.ToLower()
$plHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $payload).Hash.ToLower()
W "firmware: $firmware | $((Get-Item -LiteralPath $firmware).Length) bytes | sha256 $fwHash"
W "payload : $payload | $((Get-Item -LiteralPath $payload).Length) bytes | sha256 $plHash"
if ($fwHash -ne '91974f659c0655c7ca259972f5e693f072703aa9784319328ea7f41abc36c494') { W 'ABORT: firmware sha256 mismatch'; Flush-Log; exit 10 }
if ($plHash -ne '5bbe97b60d7a8c588b9401cec5730c5f28499bfff570a76d2dbf74f069da8cb3') { W 'ABORT: payload sha256 mismatch'; Flush-Log; exit 11 }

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

$boot = Invoke-Fb @('-s', $old, 'boot', $firmware) 'fastboot boot Mu-fairlady.img (v11)'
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
$stage = Invoke-Fb @('-s', $uefiSerial, 'stage', $payload) 'fastboot stage v42 payload'
if ($stage.Exit -ne 0) { W 'ABORT: fastboot stage failed'; Flush-Log; exit 16 }
$ram = Invoke-Fb @('-s', $uefiSerial, 'oem', 'ramdisk') 'fastboot oem ramdisk'
$tRam = Get-Date
if ($ram.Exit -ne 0) { W 'ABORT: fastboot oem ramdisk failed'; Flush-Log; exit 17 }

# Adaptive capture: fairlady-uefi can enumerate only briefly after oem ramdisk.
# Poll tightly and immediately try oem log + screenshot when it is visible.
$captureUntil = $tRam.AddSeconds(25)
$lastDev = '__init__'; $idx = 0; $attempt = 0; $lastSeen = $null
while ((Get-Date) -lt $captureUntil) {
    $el = ((Get-Date) - $tRam).TotalSeconds
    $dev = Get-FastbootDevices
    if ($dev -ne $lastDev) { W ("poll[{0:n2}s] devices: [{1}]" -f $el, ($dev -replace "`r?`n", ' | ')); $lastDev = $dev }
    if ($dev -match [regex]::Escape($uefiSerial)) {
        $lastSeen = Get-Date; $idx++
        $label = ('{0:0.0}s' -f $el) -replace '\.','p'
        $logPath = Join-Path $PSScriptRoot ("v42_oem_log_{0}.txt" -f $label)
        $bmpPath = Join-Path $PSScriptRoot ("v42_screen_{0}.bmp" -f $label)
        $lg = Invoke-FbTimed @('-s', $uefiSerial, 'oem', 'log') ("oem log at {0:n2}s" -f $el) 1800
        if ($lg.Exit -eq 0 -and $lg.Out -match 'OKAY') {
            $gs = Invoke-FbTimed @('-s', $uefiSerial, 'get_staged', $logPath) ("get_staged log {0}" -f $label) 2500
            if ((Test-Path -LiteralPath $logPath) -and ((Get-Item -LiteralPath $logPath).Length -gt 0)) {
                $li = Get-Item -LiteralPath $logPath; $lh = (Get-FileHash -Algorithm SHA256 -LiteralPath $logPath).Hash.ToLower()
                W ("LOG SAVED {0}: {1} bytes sha256 {2}" -f $label, $li.Length, $lh)
                [void]$script:captures.Add([pscustomobject]@{kind='log';label=$label;path=$logPath;bytes=$li.Length;sha256=$lh;at=$el})
            } else { W ("log {0} missing/empty" -f $label) }
        }
        $ss = Invoke-FbTimed @('-s', $uefiSerial, 'oem', 'screenshot') ("oem screenshot at {0:n2}s" -f $el) 1800
        if ($ss.Exit -eq 0 -and $ss.Out -match 'OKAY') {
            $gs2 = Invoke-FbTimed @('-s', $uefiSerial, 'get_staged', $bmpPath) ("get_staged screenshot {0}" -f $label) 2500
            if ((Test-Path -LiteralPath $bmpPath) -and ((Get-Item -LiteralPath $bmpPath).Length -gt 0)) {
                $si = Get-Item -LiteralPath $bmpPath; $sh = (Get-FileHash -Algorithm SHA256 -LiteralPath $bmpPath).Hash.ToLower()
                W ("SCREENSHOT SAVED {0}: {1} bytes sha256 {2}" -f $label, $si.Length, $sh)
                [void]$script:captures.Add([pscustomobject]@{kind='screenshot';label=$label;path=$bmpPath;bytes=$si.Length;sha256=$sh;at=$el})
            } else { W ("screenshot {0} missing/empty" -f $label) }
        }
        $attempt++
        Flush-Log
        if ($attempt -ge 12) { W 'capture attempt cap reached'; break }
        continue
    }
    if ($null -ne $lastSeen -and ((Get-Date) - $lastSeen).TotalSeconds -gt 5.0) {
        W ("{0} absent for 5s after last seen at {1:n2}s; stop capture" -f $uefiSerial, ((Get-Date) - $lastSeen).TotalSeconds)
        break
    }
    Start-Sleep -Milliseconds 60
}
# Final state observation: poll until 120s after oem ramdisk without sending any device command,
# watching for the phone serial to re-enumerate via adb/fastboot after the v42 PSCI SYSTEM_RESET (30s after panic).
$resetSeen = $false
$resetAt = $null
$resetDeadline = $tRam.AddSeconds(120)
while ((Get-Date) -lt $resetDeadline) {
    $elObs = ((Get-Date) - $tRam).TotalSeconds
    $fbObs = ((Get-FastbootDevices) -replace "`r?`n", ' | ')
    $adbObs = ((Get-AdbDevices) -replace "`r?`n", ' | ')
    if (($adbObs -match $old) -or ($fbObs -match [regex]::Escape($old))) {
        if (-not $resetSeen) {
            $resetSeen = $true
            $resetAt = $elObs
            W ("AUTO-RESET OBSERVED at {0:n2}s after oem ramdisk: adb=[{1}] fastboot=[{2}]" -f $elObs, $adbObs, $fbObs)
        }
        break
    }
    W ("post[{0:n2}s] fastboot=[{1}] adb=[{2}]" -f $elObs, $fbObs, $adbObs)
    Start-Sleep -Milliseconds 500
}
if (-not $resetSeen) {
    W 'AUTO-RESET NOT OBSERVED: no adb/fastboot re-enumeration within 120s after oem ramdisk'
}
W ("final fastboot devices: [{0}]" -f ((Get-FastbootDevices) -replace "`r?`n", ' | '))
W ("final adb -P $adbPort devices: [{0}]" -f ((Get-AdbDevices) -replace "`r?`n", ' | '))
if ($resetSeen) {
    W '=== done (no flash/erase/UFS write; panic auto-reset observed; capture screen photo quickly before reset if panic occurred) ==='
} else {
    W '=== done (no flash/erase/UFS write; no auto-reset observed; physical reboot may still be required) ==='
}
Flush-Log


