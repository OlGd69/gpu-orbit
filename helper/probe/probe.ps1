<#
GPU Orbit phase-1 probe. Read only except -MuxTest. Reads G-Helper's config, the ATKACPI "get" values for Eco/MUX,
the NVIDIA adapter's device node (present/absent, D-state), and the power source. Prints a line
every time something changes (polls every 500 ms) and appends it to probe.log next to this script.

  .\probe.ps1              live monitor (Ctrl+C to stop)
  .\probe.ps1 -Once        print the current state once
  .\probe.ps1 -OpenTest    after 3 s, press Ctrl+Shift+F12 (G-Helper's "show window" hotkey) and
                           report whether its window appeared. Run it again to hide the window.
  .\probe.ps1 -MuxTest     the one firmware WRITE: only in a Hybrid boot with Eco
                           off, dGPU present and Optimized off. Writes MUX=0 (Ultimate next boot),
                           reads it back, writes MUX=1 back, reads again. Answers: does the write work
                           unelevated, and does the read show the queued or the booted value?
Run in a normal (not admin) PowerShell.
#>
param([switch]$Once, [switch]$OpenTest, [switch]$MuxTest, [switch]$MuxRestore, [int]$Seconds = 0)   # -Seconds N: stop after N s

$ErrorActionPreference = 'Stop'
Add-Type -Path (Join-Path $PSScriptRoot 'Probe.cs')
$log = Join-Path $PSScriptRoot 'probe.log'
$cfgPath = Join-Path $env:APPDATA 'GHelper\config.json'

function Write-Probe([string]$line) {
    $l = (Get-Date -Format 'HH:mm:ss.fff') + '  ' + $line
    Write-Host $l
    Add-Content -Path $log -Value $l -Encoding utf8
}

function Get-GhWindow {
    $p = Get-Process GHelper -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $p) { return 'G-Helper not running' }
    $p.Refresh()
    if ($p.MainWindowHandle -ne 0) { "window visible ('$($p.MainWindowTitle)')" } else { 'no visible window' }
}

if ($OpenTest) {
    Write-Probe "OpenTest: before: $(Get-GhWindow). Pressing Ctrl+Shift+F12 in 3 s..."
    Start-Sleep 3
    [GpuOrbitProbe.Keys]::Chord([byte[]](0x11, 0x10), 0x7B)   # VK_CONTROL, VK_SHIFT, VK_F12
    Start-Sleep -Milliseconds 1500
    Write-Probe "OpenTest: after:  $(Get-GhWindow)"
    return
}

if ($MuxRestore) {
    $r = [GpuOrbitProbe.Acpi]::SetMux(1)
    Start-Sleep -Milliseconds 300
    Write-Probe "MuxRestore: wrote MUX=1 -> result $r; read back raw $([GpuOrbitProbe.Acpi]::Dsts([GpuOrbitProbe.Acpi]::GPUMux))"
    return
}

if ($MuxTest) {
    function Read-Acpi([uint32]$id) { $v = [GpuOrbitProbe.Acpi]::Dsts($id); if ($v -le [long]::MinValue + 100000) { $null } else { $v - 65536 } }
    if (-not [GpuOrbitProbe.Acpi]::Open()) { Write-Probe "MuxTest: ATKACPI: $([GpuOrbitProbe.Acpi]::OpenInfo)"; return }
    $eco = Read-Acpi ([GpuOrbitProbe.Acpi]::GPUEco)
    $mux = Read-Acpi ([GpuOrbitProbe.Acpi]::GPUMux)
    $cfg = Get-Content $cfgPath -Raw | ConvertFrom-Json
    $nvPresent = [bool](Get-PnpDevice -Class Display -PresentOnly -ErrorAction SilentlyContinue | Where-Object InstanceId -like 'PCI\VEN_10DE*')
    Write-Probe "MuxTest: before: eco=$eco mux=$mux gpu_auto=$($cfg.gpu_auto) dGPU present=$nvPresent"
    if ($eco -ne 0 -or $mux -ne 1 -or [int]$cfg.gpu_auto -ne 0 -or -not $nvPresent) {
        Write-Probe 'MuxTest: REFUSED. Needs a Hybrid boot (mux=1), Eco off, Optimized off, dGPU present.'
        return
    }
    $r0 = [GpuOrbitProbe.Acpi]::SetMux(0)
    Start-Sleep -Milliseconds 300
    $after0 = Read-Acpi ([GpuOrbitProbe.Acpi]::GPUMux)
    Write-Probe "MuxTest: wrote MUX=0 -> result $r0; read back mux=$after0 ($(if ($after0 -eq 0) {'QUEUED value'} elseif ($after0 -eq 1) {'BOOTED value'} else {'?'}))"
    # Always put it back, whatever the first write returned.
    $r1 = [GpuOrbitProbe.Acpi]::SetMux(1)
    Start-Sleep -Milliseconds 300
    $after1 = Read-Acpi ([GpuOrbitProbe.Acpi]::GPUMux)
    Write-Probe "MuxTest: wrote MUX=1 -> result $r1; read back mux=$after1"
    if ($r1 -ne 1) {
        Write-Probe 'MuxTest: WARNING: restoring MUX=1 did not report OK. Do not reboot yet: run .\probe.ps1 -MuxRestore and check that it says OK.'
    } else { Write-Probe 'MuxTest: restored. Next boot stays Hybrid.' }
    return
}

$gpuNames  = @{ 0 = 'Eco'; 1 = 'Standard'; 2 = 'Ultimate' }
$perfNames = @{ 0 = 'Balanced'; 1 = 'Turbo'; 2 = 'Silent' }

$nv = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object InstanceId -like 'PCI\VEN_10DE*' | Select-Object -First 1
$nvId = if ($nv) { $nv.InstanceId } else { $null }
Write-Probe "probe start. NVIDIA instance: $nvId"
[void][GpuOrbitProbe.Acpi]::Open()
Write-Probe "ATKACPI: $([GpuOrbitProbe.Acpi]::OpenInfo)"

$script:start = Get-Date
$cfgStamp = $null; $cfgText = '?'
$lastLine = $null
$dRaw = $null; $dSince = Get-Date; $dSmooth = '?'

function Format-Acpi([long]$v) {
    if ($v -le [long]::MinValue + 100000) { return "ERR($($v - [long]::MinValue))" }
    "$($v - 65536)(raw 0x{0:X})" -f $v
}

while ($true) {
    # --- G-Helper config (re-read on mtime change) ---
    try {
        $stamp = (Get-Item $cfgPath).LastWriteTimeUtc
        if ($stamp -ne $cfgStamp) {
            $cfgStamp = $stamp
            $c = Get-Content $cfgPath -Raw | ConvertFrom-Json
            $pm = [int]$c.performance_mode
            $perf = if ($pm -ge 3) { $b = [int]$c."mode_base_$pm"; "$pm '$($c."mode_name_$pm")' base=$b($($perfNames[$b]))" } else { "$pm($($perfNames[$pm]))" }
            $aura = if ($null -ne $c.aura_color) { '{0:x6}' -f ([int64]$c.aura_color -band 0xFFFFFF) } else { '-' }
            $cfgText = "gpu_mode=$($c.gpu_mode)($($gpuNames[[int]$c.gpu_mode])) gpu_auto=$($c.gpu_auto) perf=$perf aura=$aura aura_mode=$($c.aura_mode) kb=$($c.keyboard_brightness)/ac=$($c.keyboard_brightness_ac)"
        }
    } catch { $cfgText = "config read error: $($_.Exception.Message)" }

    # --- firmware (DSTS get only) ---
    $eco = Format-Acpi ([GpuOrbitProbe.Acpi]::Dsts([GpuOrbitProbe.Acpi]::GPUEco))
    $mux = Format-Acpi ([GpuOrbitProbe.Acpi]::Dsts([GpuOrbitProbe.Acpi]::GPUMux))

    # --- dGPU device node + smoothing (~2 s stable before announcing) ---
    $dev = if ($nvId) { [GpuOrbitProbe.Dev]::Read($nvId) } else { 'no NVIDIA instance id' }
    $dKey = ($dev -split ' ')[0..1] -join ' '
    if ($dKey -ne $dRaw) { $dRaw = $dKey; $dSince = Get-Date }
    if (((Get-Date) - $dSince).TotalSeconds -ge 2) { $dSmooth = $dRaw }

    $pwr = [GpuOrbitProbe.Power]::Read()

    $line = "cfg[$cfgText] | acpi eco=$eco mux=$mux | dgpu[$dev] smoothed=$dSmooth | $pwr"
    if ($line -ne $lastLine) { Write-Probe $line; $lastLine = $line }
    if ($Once) { break }
    if ($Seconds -gt 0 -and ((Get-Date) - $script:start).TotalSeconds -ge $Seconds) { break }
    Start-Sleep -Milliseconds 500
}
