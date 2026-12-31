<#
GPU Orbit: every project task in one script. Run in a normal (not admin) PowerShell.

  .\orbit.ps1 build               build the helper into helper\publish\
  .\orbit.ps1 install             copy it to %LOCALAPPDATA%\gpu-orbit\bin, register the logon task, start it
  .\orbit.ps1 deploy              build, then install
  .\orbit.ps1 uninstall [-Purge]  stop it, remove the task and the exe (-Purge: its log and state as well)
  .\orbit.ps1 check               compile-check the Windhawk mod (nothing is loaded)
  .\orbit.ps1 widget              offer this version of the Windhawk mod in the widget's menu (run check first): a click
                                  there compiles it and puts it in place. Each offer is a new build of the same version
  .\orbit.ps1 autoupdate on|off   (ADMIN, once) lets the widget put its updates in place without asking Windows each time
  .\orbit.ps1 share on|off        (ADMIN, once) shares the charge limit and battery history with Linux over the EFI partition
  .\orbit.ps1 scripts off         (ADMIN) removes what runs the menu's own buttons as admin, and their approved copies
  .\orbit.ps1 setup [beta|dev]    build the installer: setup\publish\OrbitSetup.exe, with the helper and widget in it (see Channels)
  .\orbit.ps1 setup demo [...]    show the installer with nothing read or changed. auto: it plays itself. declined | download |
                                  widget | asus: that problem, once. again: dual boot, begun on Linux. single: no Linux here.
                                  uninstall: the page for removing
  .\orbit.ps1 send <command>      send the running helper one command and print the reply
  .\orbit.ps1 watch [seconds]     print everything the helper sends (Ctrl+C to stop)
  .\orbit.ps1 log [pattern]       last lines of the helper's log, optionally only those matching
  .\orbit.ps1 release [beta]      build everything for the public repo and open its page for a new release (beta: pre-release), filled in. It takes
                                  a version number that isn't public yet, on both systems. You
                                  add the file and save a draft; the Linux packages go into it on Linux. Installed copies find it within a day
                                  of being published
  .\orbit.ps1 simulate <laptop>   show another laptop on the widget until Ctrl+C: strix | scar | tuf | g14 | zenbook | z13 | radeon.
                                  Nothing of this one is read or changed meanwhile
  .\orbit.ps1 limits              what became of recent charge-limit requests (helper, G-Helper, config)

Channels: what kind of build it is, shown in the setup and in the widget's settings, and where its new versions come from.
  Orbit Dev    build, install, widget: this source tree. New widgets come from `widget` and are compiled when clicked
  Orbit Beta   setup beta, release beta: GitHub releases and pre-releases
  Orbit        setup, release: GitHub's releases, without the pre-releases

The public copy (only in the private repo; PRIVATE lists what stays out):
  .\orbit.ps1 public [message]    make the next commit of the public copy, on the branch "public", from what is committed here. Nothing is sent

Helper commands: ping | state | open | kbd <cmd> | gpu eco|standard | profile silent|balanced|turbo|<number of a custom mode> |
  mux ultimate|hybrid|cancel | optimized 0|1 | limit <n> [once] | set keyboardSync|dgpuKeyboard 0|1 | reboot |
  reboot linux | dualboot (read the two setups' notes again) |
  swipe left|right (over the menu pill under the pointer) | fnlock 0|1 | pad 0|1 (touchpad listening) |
  updates check|run|system|log|widget | service orbitUpdates|appUpdates|queueUltimate 0|1 |
  diagnostics (to the clipboard) | widget (which one is connected) | ghelper get (its download page) | font pick [current] | font import
  On a simulated laptop:  sim plug usbc|adapter|battery   |   sim charge <percent>   |   sim update   |   sim stop   |
                          sim cooling cpufan|gpufan|fans|cputemp|all|stopped|ok
  Shown on the widget only, nothing is changed:  testjob failed|limit|slow|notcharging|fnlock|fnunlock|cooling
  Keyboard animations:  kbd once 00e5ff   |   kbd seq ff7a00 restore

Firmware reads and the MUX recovery write are kept apart, in helper\probe\probe.ps1.
#>
param(
    [Parameter(Position = 0)][string]$Task = 'help',
    [Parameter(Position = 1, ValueFromRemainingArguments)][string[]]$Rest,
    [switch]$Purge,
    [int]$Lines = 40
)
$ErrorActionPreference = 'Stop'
$taskName = 'GPU Orbit Helper'
$dataDir = Join-Path $env:LOCALAPPDATA 'gpu-orbit'
$built = Join-Path $PSScriptRoot 'helper\publish\GpuOrbitHelper.exe'
$text = "$Rest".Trim()

function Stop-Helper {
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) { Stop-ScheduledTask -TaskName $taskName }
    Get-Process GpuOrbitHelper -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 500
}

function Invoke-Build([string]$Channel = 'dev', [string]$To = $built) {
    $env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
    dotnet publish (Join-Path $PSScriptRoot 'helper\src\GpuOrbitHelper.csproj') -c Release -o (Split-Path $To) "-p:OrbitChannel=$Channel" --nologo -nodeReuse:false -p:UseSharedCompilation=false | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
    "Built $To ($Channel, $((Get-Item $To).Length) bytes)"
}

function Invoke-Install {
    if (-not (Test-Path $built)) { throw 'Nothing built yet: run .\orbit.ps1 build' }
    $exe = Join-Path $dataDir 'bin\GpuOrbitHelper.exe'
    New-Item -ItemType Directory -Force (Split-Path $exe) | Out-Null
    Stop-Helper                                        # so the exe can be replaced
    Copy-Item $built $exe -Force
    # the settings window opens it for dual boot and for removing Orbit
    $setup = Join-Path $PSScriptRoot 'setup\publish\OrbitSetup.exe'
    if (Test-Path $setup) { Copy-Item $setup (Split-Path $exe) -Force }
    # at your logon, as you, not elevated
    $user = [Security.Principal.WindowsIdentity]::GetCurrent().Name
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
        -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1) `
        -MultipleInstances IgnoreNew -StartWhenAvailable
    Register-ScheduledTask -TaskName $taskName -Action (New-ScheduledTaskAction -Execute $exe) `
        -Trigger (New-ScheduledTaskTrigger -AtLogOn -User $user) `
        -Principal (New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive -RunLevel Limited) `
        -Settings $settings -Description 'GPU Orbit taskbar widget helper (state polling, keyboard sync).' -Force | Out-Null
    Start-ScheduledTask -TaskName $taskName
    Start-Sleep 2
    $p = Get-Process GpuOrbitHelper -ErrorAction SilentlyContinue
    if ($p) { "Installed and running (pid $($p.Id))." } else { "Installed, but it isn't running: see .\orbit.ps1 log" }
}

function Invoke-Uninstall {
    Stop-Helper
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
        'Task removed.'
    }
    $state = Join-Path $dataDir 'state.json'
    if ((Test-Path $state) -and ((Get-Content $state -Raw | ConvertFrom-Json).MuxQueued -ge 0)) {
        'NOTE: a MUX change is still queued for the next boot. To undo it: helper\probe\probe.ps1 -MuxRestore'
    }
    Remove-Item (Join-Path $dataDir 'bin') -Recurse -Force -ErrorAction SilentlyContinue
    if (Get-ScheduledTask -TaskName 'GPU Orbit Widget Update' -ErrorAction SilentlyContinue) {
        'NOTE: the widget update task is still there. In an admin PowerShell: .\orbit.ps1 autoupdate off'
    }
    if (Get-ScheduledTask -TaskName 'GPU Orbit Shared Files' -ErrorAction SilentlyContinue) {
        'NOTE: the task that shares with Linux is still there. In an admin PowerShell: .\orbit.ps1 share off'
    }
    if (Get-ScheduledTask -TaskName 'GPU Orbit Scripts' -ErrorAction SilentlyContinue) {
        'NOTE: the task for scripts with admin rights is still there. In an admin PowerShell: .\orbit.ps1 scripts off'
    }
    if ($Purge) { Remove-Item $dataDir -Recurse -Force -ErrorAction SilentlyContinue; "Removed $dataDir." }
    'Done.'
}

# Windhawk's own flags; {source}, {dll} and {lib} are filled in by whoever compiles (Build-Mod, or the helper)
function Get-ModFlags([string]$Version, [string]$Channel = 'dev') {
    '-std=c++23', '-target', 'x86_64-w64-mingw32', '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00',
    '-D_WIN32_WINNT=0x0A00', '-D_WIN32_IE=0x0A00', '-DNTDDI_VERSION=0x0A000008', '-D__USE_MINGW_ANSI_STDIO=0',
    '-DWH_MOD', '-DWH_MOD_ID=L"local@gpu-orbit"', "-DWH_MOD_VERSION=L`"$Version`"",
    "-DORBIT_CHANNEL=$([array]::IndexOf(@('dev', 'beta', 'release'), $Channel))", '-include', 'windhawk_api.h',
    '-Wno-pragma-pack', '-Wno-pragma-system-header-outside-header', '-Wall', '-O2', '-shared', '-Wl,--export-all-symbols',
    '-o', '{dll}', '{source}', '-lole32', '-loleaut32', '-lruntimeobject', '-lshell32', '{lib}'
}

function Build-Mod([string]$Out, [string]$Version, [string]$Channel = 'dev') {
    $src = Join-Path $PSScriptRoot 'windhawk\gpu-orbit.wh.cpp'
    $lib = (Get-ChildItem 'C:\Program Files\Windhawk\Engine\*\64\windhawk.lib' | Select-Object -Last 1).FullName
    # PowerShell 5.1 drops plain quotes in arguments of programs
    $flags = Get-ModFlags $Version $Channel | ForEach-Object { $_.Replace('{dll}', $Out).Replace('{source}', $src).Replace('{lib}', $lib).Replace('"', '\"') }
    $ErrorActionPreference = 'Continue'                 # the compiler's messages come on stderr
    & 'C:\Program Files\Windhawk\Compiler\bin\clang++.exe' @flags 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -eq 0) { 'BUILD OK' } else { "BUILD FAILED ($LASTEXITCODE)"; $script:failed = $true }
}

# what Windhawk reads from the source when it compiles: a change there needs Windhawk itself
function Get-ModHead([string]$File) {
    $t = [IO.File]::ReadAllText($File) -replace "`r", ''
    $head = [regex]::Match($t, '(?s)// ==WindhawkMod==.*?// ==/WindhawkMod==').Value -replace '// @(version|name|description|author) .*', ''
    $head + [regex]::Match($t, '(?s)// ==WindhawkModSettings==.*?// ==/WindhawkModSettings==').Value
}

function Invoke-Widget {
    $src = Join-Path $PSScriptRoot 'windhawk\gpu-orbit.wh.cpp'
    $version = [regex]::Match([IO.File]::ReadAllText($src), '// @version\s+([\d.]+)').Groups[1].Value
    $now = "$env:ProgramData\Windhawk\ModsSource\local@gpu-orbit.wh.cpp"
    if (-not (Test-Path $now)) { throw 'The widget has to be compiled in Windhawk the first time.' }
    if ((Get-ModHead $src) -ne (Get-ModHead $now)) { throw 'The mod''s settings or options changed: compile this one in Windhawk.' }
    $dir = Join-Path $dataDir 'widget'
    New-Item -ItemType Directory -Force $dir | Out-Null
    $list = Join-Path $dir 'widget.json'
    $version, $old = Get-WidgetBuild
    if ($old) { "This source is already offered as $version."; return }
    $hash = (Get-FileHash $src -Algorithm SHA256).Hash
    Remove-Item $list -ErrorAction SilentlyContinue           # nothing is offered while the files change
    Copy-Item $src (Join-Path $dir 'widget.wh.cpp') -Force
    [IO.File]::WriteAllText($list, (@{ version = $version; source = $hash; flags = @(Get-ModFlags $version) } | ConvertTo-Json))
    "Widget $version is ready: the menu offers it within a few seconds, if it is newer than the one running."
}

# The widget compiled for the setup last: version, channel, and the hash of its source
function Get-SetupWidget {
    $stamp = Join-Path $PSScriptRoot 'setup\publish\widget.txt'
    if (-not (Test-Path $stamp) -or -not (Test-Path (Join-Path $PSScriptRoot 'setup\publish\widget.dll'))) { return }
    $version, $channel, $hash = (Get-Content $stamp -Raw).Trim() -split ' '
    [pscustomobject]@{ version = $version; channel = $channel; source = $hash }
}

# The version this source gets, and whether it was offered already. It stays the same until both systems move on together:
# each offer counts as the next build of it.
function Get-WidgetBuild {
    $src = Join-Path $PSScriptRoot 'windhawk\gpu-orbit.wh.cpp'
    $version = [regex]::Match([IO.File]::ReadAllText($src), '// @version\s+([\d.]+)').Groups[1].Value
    $list = Join-Path $dataDir 'widget\widget.json'
    $hash = (Get-FileHash $src -Algorithm SHA256).Hash
    $base = [version]$version
    $before = @((Get-ItemProperty 'HKLM:\SOFTWARE\Windhawk\Engine\Mods\local@gpu-orbit' -ErrorAction SilentlyContinue).Version | Where-Object { $_ })
    $offered = if (Test-Path $list) { Get-Content $list -Raw | ConvertFrom-Json }
    if ($offered) { $before += $offered.version }
    $inSetup = Get-SetupWidget                          # counts too, when neither is there any more
    if ($inSetup) { $before += $inSetup.version }
    $build = 1 + [int](($before | ForEach-Object { [version]$_ } | Where-Object { $_.ToString(3) -eq $base.ToString(3) } |
        ForEach-Object { [Math]::Max(0, $_.Revision) } | Measure-Object -Maximum).Maximum)
    if ($offered -and $offered.source -eq $hash) { return $offered.version, $true }
    "$($base.ToString(3)).$build", $false
}

# One exe with everything in it: the helper, the widget already compiled, its source and the font. It runs on the .NET
# Framework that is part of Windows 11, so it needs nothing itself.
function Invoke-Setup([string]$Channel = 'release') {
    $Channel = $Channel.ToLower()
    $out = Join-Path $PSScriptRoot 'setup\publish'
    $pack = Join-Path $out 'pack'
    New-Item -ItemType Directory -Force $pack | Out-Null
    $src = Join-Path $PSScriptRoot 'windhawk\gpu-orbit.wh.cpp'
    $version, $offered = Get-WidgetBuild
    $last = Get-SetupWidget
    $hash = (Get-FileHash $src).Hash
    if (-not $offered -and $last -and $last.source -eq $hash) { $version = $last.version }      # nothing new in it: the same build
    $made = "$version $Channel $hash"
    $stamp = Join-Path $out 'widget.txt'
    $dll = Join-Path $out 'widget.dll'
    if (-not (Test-Path $dll) -or -not (Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $made) {
        if (-not (Test-Path 'C:\Program Files\Windhawk\Compiler\bin\clang++.exe')) { throw 'This widget is not compiled yet, and that takes Windhawk, which is not installed.' }
        Remove-Item $stamp -ErrorAction SilentlyContinue
        $said = Build-Mod $dll $version $Channel
        if ($script:failed) { $said; return }
        [IO.File]::WriteAllText($stamp, $made)
    }
    $helper = Join-Path $out 'helper\GpuOrbitHelper.exe'
    Invoke-Build $Channel $helper
    $parts = [ordered]@{ helper = $helper; 'widget.dll' = $dll; 'widget.wh.cpp' = $src; font = Join-Path $PSScriptRoot 'fonts\GoogleSansFlex.ttf'; version = $version; channel = $(if ($Channel -ne 'release') { $Channel }) }
    $res = foreach ($name in $parts.Keys) {
        if ($name -in 'version', 'channel') { $bytes = [Text.Encoding]::UTF8.GetBytes("$($parts[$name])") }      # "" too: not as the value of an if
        else { $bytes = [IO.File]::ReadAllBytes($parts[$name]) }
        $file = Join-Path $pack $name
        $zip = New-Object IO.Compression.GZipStream([IO.File]::Create($file), [IO.Compression.CompressionLevel]::Optimal)
        $zip.Write($bytes, 0, $bytes.Length)
        $zip.Dispose()
        "-res:$file,$name"
    }
    $info = Join-Path $pack 'info.cs'
    [IO.File]::WriteAllText($info, "using System.Reflection; [assembly: AssemblyTitle(`"GPU Orbit Setup`")] [assembly: AssemblyProduct(`"GPU Orbit`")] [assembly: AssemblyCompany(`"GPU Orbit`")] [assembly: AssemblyVersion(`"$version`")] [assembly: AssemblyFileVersion(`"$version`")]")
    $fx = Join-Path $env:windir 'Microsoft.NET\Framework64\v4.0.30319'
    $refs = 'mscorlib', 'System', 'System.Core', 'System.Xaml', 'Microsoft.CSharp', 'WPF\WindowsBase', 'WPF\PresentationCore', 'WPF\PresentationFramework' | ForEach-Object { "-r:$fx\$_.dll" }
    $sdk = dotnet --list-sdks | ForEach-Object { if ($_ -match '^(\S+) \[(.+)\]$') { Join-Path $Matches[2] "$($Matches[1])\Roslyn\bincore\csc.dll" } } | Where-Object { Test-Path $_ } | Select-Object -Last 1
    $exe = Join-Path $out 'OrbitSetup.exe'
    Remove-Item (Join-Path $out '*_OrbitSetup.exe') -ErrorAction SilentlyContinue       # what the compiler makes of one that was open
    $from = Join-Path $PSScriptRoot 'setup'
    dotnet $sdk -nologo -noconfig -nostdlib -langversion:12 -platform:x64 -optimize+ -deterministic+ -target:winexe "-out:$exe" "-win32icon:$from\orbit.ico" "-win32manifest:$from\setup.manifest" @refs @res "$from\*.cs" (Join-Path $PSScriptRoot 'helper\src\Esp.cs') $info | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "setup failed ($LASTEXITCODE)" }
    "Built $exe ($Channel, $version, $([Math]::Round((Get-Item $exe).Length / 1MB, 1)) MB)"
}

# This repo's history has the working notes in it, so the public one gets commits of its own: the same files without what PRIVATE
# lists. They are made from git's objects, so no file here is touched, and only the branch "public" may go to the public repo.
function Get-PublicTree {
    if (-not (Test-Path PRIVATE)) { throw 'This is the public copy already.' }
    if (git status --porcelain) { throw 'There are changes that aren''t committed: the public copy is made from a commit.' }
    $lines = Get-Content PRIVATE -Encoding UTF8 | ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notlike '#*' }
    $paths = @($lines | Where-Object { $_ -notlike '~*' })
    $traces = @($lines | Where-Object { $_ -like '~*' } | ForEach-Object { $_.Substring(1).Trim() })
    $git = git rev-parse --absolute-git-dir
    $ignore = Join-Path $git 'public-gitignore'
    try {
        $env:GIT_INDEX_FILE = Join-Path $git 'public-index'            # a list of files of its own
        git read-tree HEAD
        foreach ($p in $paths) {
            git rm -r -q --cached -- $p | Out-Null
            if ($LASTEXITCODE -ne 0) { throw "PRIVATE lists $p, which isn't here." }
        }
        # .gitignore names them too: only its part about build output goes along
        $own = ((git show HEAD:.gitignore) -join "`n") -replace '(?s)^.*?(?=# build output)', ''
        [IO.File]::WriteAllText($ignore, $own + "`n")
        $blob = git hash-object -w --no-filters $ignore
        git update-index --cacheinfo "100644,$blob,.gitignore"
        $tree = git write-tree
    } finally {
        Remove-Item Env:\GIT_INDEX_FILE -ErrorAction SilentlyContinue
        Remove-Item (Join-Path $git 'public-index'), $ignore -ErrorAction SilentlyContinue
    }
    if (-not $tree) { throw 'git made no copy.' }
    $found = @(foreach ($t in $traces) {
        git grep -n -I -P -e $t $tree --
        if ($LASTEXITCODE -gt 1) { throw "git can't look for: $t" }
    })
    if ($found) { $found | ForEach-Object { $_ -replace "^${tree}:", '  ' } | Out-Host; throw 'These would show the working notes or a private detail: nothing was made.' }
    $tree
}

function Invoke-Public([string]$Message) {
    Push-Location $PSScriptRoot
    try {
        $tree = Get-PublicTree
        # it goes on from what is public already, or starts anew
        $before = if ((git remote) -contains 'public') { git fetch -q public; git rev-parse --verify -q public/main }
        if ($before -and (git rev-parse "$before^{tree}") -eq $tree) { 'The public repo has all of this already.'; return }
        if (-not $Message) { $Message = "GPU Orbit $([regex]::Match([IO.File]::ReadAllText("$PSScriptRoot\windhawk\gpu-orbit.wh.cpp"), '// @version\s+(\d+\.\d+)').Groups[1].Value)" }
        $parent = if ($before) { '-p', $before } else { @() }
        $new = git commit-tree $tree @parent -m $Message
        if (-not $new) { throw 'git made no commit.' }
        git branch -f public $new | Out-Null
        "The public copy is ready on the branch 'public': $($new.Substring(0, 7)), $(@(git ls-tree -r --name-only $new).Count) files, $(git rev-list --count $new) commit(s)."
    } finally { Pop-Location }
}

# Publishing is done by hand on GitHub: this builds from exactly what is pushed and fills its page in.
function Invoke-Release([string]$Channel) {
    Push-Location $PSScriptRoot
    [Net.ServicePointManager]::SecurityProtocol = 'Tls12'
    try {
        # what people download is built from what they can read
        if ((git remote) -notcontains 'public') { throw 'There is no public repo yet: git remote add public <its address>' }
        $url = (git remote get-url public) -replace '\.git$', ''
        $asks = [regex]::Match([IO.File]::ReadAllText("$PSScriptRoot\helper\src\Releases.cs"), 'Repo = "([^"]+)"').Groups[1].Value
        if (-not $url.EndsWith("/$asks")) { throw "Orbit looks for new versions in $asks (Releases.cs), not in $url." }
        # every public release has a version number of its own, builds only count the work between two of them. 2.0, 3.0: both systems,
        # with the same number. 2.1: only one of them
        $out = @(Invoke-RestMethod "https://api.github.com/repos/$asks/releases?per_page=100" -UserAgent 'gpu-orbit' | ForEach-Object { $_ })      # published ones only
        $win = [regex]::Match([IO.File]::ReadAllText("$PSScriptRoot\windhawk\gpu-orbit.wh.cpp"), '// @version\s+([\d.]+)').Groups[1].Value
        $lin = (Get-Content "$PSScriptRoot\reference\gpu-orbit\metadata.json" -Raw -Encoding UTF8 | ConvertFrom-Json).KPlugin.Version
        $short = ([version]$win).ToString(2)
        $both = $short -eq $lin
        if (-not $both -and ($short -like '*.0' -or [version]$short -lt [version]$lin)) { throw "Windows is $short and Linux $lin. A release for both has one number (2.0); one for Windows alone is the next point number (2.1)." }
        if ($out.tag_name -match "^v$([regex]::Escape($short))\." -or $out.assets.name -match "^gpu-orbit[-_]$([regex]::Escape($short))-") { throw "$short is public already: raise // @version in windhawk\gpu-orbit.wh.cpp, and for both systems the version in reference\gpu-orbit\metadata.json, with its build at 1." }
        $tree = Get-PublicTree
        git fetch -q public
        if ((git rev-parse 'public/main^{tree}') -ne $tree) { throw 'The public repo doesn''t have this source: .\orbit.ps1 public, then push it.' }
        Invoke-Setup $Channel
        if ($script:failed) { return }
        $version = (Get-SetupWidget).version
        $exe = Join-Path $PSScriptRoot 'setup\publish\OrbitSetup.exe'
        if ((Get-Item $exe).VersionInfo.FileVersion -ne $version) { throw "The setup isn't $version." }
        $n = [version]$version
        $title = "Orbit $(if (-not $both) { 'for Windows ' })$(if ($Channel -eq 'beta') { 'Beta ' })$($n.ToString($(if ($n.Build) { 3 } else { 2 })))$(if ($n.Revision -gt 1) { " build $($n.Revision)" })"
        Start-Process "$url/releases/new?tag=v$version&target=main&title=$([Uri]::EscapeDataString($title))$(if ($Channel -eq 'beta') { '&prerelease=1' })"
        "Add this file on the page that opened, make sure 'pre-release' is $(if ($Channel -eq 'beta') { 'on' } else { 'off' }), and press Save draft, not Publish:"
        "  $exe"
        if (-not $both) { return }
        'Then on Linux, with this same source, add its three packages to that draft. Publish it once they are there:'
        "  linux/orbit.sh release $(if ($Channel -eq 'beta') { 'beta ' })v$version"
    } finally { Pop-Location }
}

function Show-SetupDemo([string]$With) {
    $exe = Join-Path $PSScriptRoot 'setup\publish\OrbitSetup.exe'
    $newest = Get-ChildItem (Join-Path $PSScriptRoot 'setup') -File | Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not (Test-Path $exe) -or (Get-Item $exe).LastWriteTime -lt $newest.LastWriteTime) { Invoke-Setup }
    if ($script:failed) { return }
    Start-Process $exe -ArgumentList "--demo $With".Trim()
}

# Run by you in an admin PowerShell. Both tasks run as SYSTEM from a copy of the helper under Program Files, which programs of
# the user can't change; the user may only start them.
#   autoupdate: puts this one widget in place (WidgetUpdate.WorkFromTask).   share: Share.WorkFromTask, over the EFI partition.
function Set-AdminTask([string]$What, [string]$To) {
    $name, $file, $switch, $data, $does, $off = @{
        autoupdate = 'GPU Orbit Widget Update', 'WidgetUpdate.exe', '--install-widget-task', (Join-Path $dataDir 'widget'),
            'Puts a new build of the GPU Orbit taskbar widget in place when asked from its menu.', 'Off: Windows asks again for each widget update.'
        share = 'GPU Orbit Shared Files', 'SharedFiles.exe', '--share-task', $dataDir,
            'Exchanges the charge limit and battery history with Linux on the EFI partition for GPU Orbit.', 'Off: nothing goes to the EFI partition any more. What is there stays.'
        scripts = 'GPU Orbit Scripts', 'RunScript.exe', '', '', '', 'Off: buttons that run as admin have to be saved again.'
    }[$What]
    $home2 = Join-Path $env:ProgramFiles 'GPU Orbit'
    if ($To -notin 'on', 'off') { throw "$What on or off?" }
    if ($What -eq 'scripts' -and $To -eq 'on') { throw 'This one comes with the first button that runs as admin.' }
    if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'This one needs an admin PowerShell.'
    }
    if (Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue) { Unregister-ScheduledTask -TaskName $name -Confirm:$false }
    if ($To -eq 'off') {
        Remove-Item (Join-Path $home2 $file) -Force -ErrorAction SilentlyContinue
        if ($What -eq 'share') { Remove-Item (Join-Path $home2 'shared.json') -Force -ErrorAction SilentlyContinue }
        if ($What -eq 'scripts') { Remove-Item (Join-Path $home2 'scripts'), (Join-Path $home2 'RunScript.*.old') -Recurse -Force -ErrorAction SilentlyContinue }
        if ((Test-Path $home2) -and -not (Get-ChildItem $home2)) { Remove-Item $home2 }
        $off
        return
    }
    if (-not (Test-Path $built)) { throw 'Nothing built yet: run .\orbit.ps1 build' }
    New-Item -ItemType Directory -Force $home2 | Out-Null
    $exe = Join-Path $home2 $file
    Copy-Item $built $exe -Force
    $action = New-ScheduledTaskAction -Execute $exe -Argument "$switch `"$data`""
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew `
        -ExecutionTimeLimit (New-TimeSpan -Minutes 5)
    Register-ScheduledTask -TaskName $name -Action $action -Settings $settings `
        -Principal (New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest) `
        -Description $does | Out-Null
    # administrators and Windows: everything; you: see it and start it
    $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $service = New-Object -ComObject Schedule.Service
    $service.Connect()
    $service.GetFolder('\').GetTask($name).SetSecurityDescriptor("D:P(A;;FA;;;BA)(A;;FA;;;SY)(A;;GRGX;;;$sid)", 0)
    if ($What -eq 'share') { 'On: the charge limit and battery history are shared with Linux.' } else { 'On: widget updates no longer ask Windows for approval.' }
}

# Stands in for the widget on \\.\pipe\gpu-orbit. With -Send: one command, until its reply. $Seconds 0: forever.
function Connect-Helper([string]$Send, [int]$Seconds) {
    $pipe = New-Object IO.Pipes.NamedPipeClientStream('.', 'gpu-orbit', [IO.Pipes.PipeDirection]::InOut)
    try {
        $pipe.Connect(3000)
        $utf8 = New-Object Text.UTF8Encoding($false)
        $reader = New-Object IO.StreamReader($pipe, $utf8)
        $writer = New-Object IO.StreamWriter($pipe, $utf8)
        $writer.AutoFlush = $true
        if ($Send) { $writer.WriteLine($Send) }
        $until = if ($Seconds -gt 0) { (Get-Date).AddSeconds($Seconds) } else { [datetime]::MaxValue }
        $next = $reader.ReadLineAsync()
        while ((Get-Date) -lt $until) {
            if (-not $next.Wait(250)) { continue }
            $line = $next.Result
            if ($null -eq $line) { 'the helper closed the pipe'; break }
            (Get-Date -Format 'HH:mm:ss.fff') + '  ' + $line
            if ($Send -and $line -match '"t":"reply"') { break }
            $next = $reader.ReadLineAsync()
        }
    } finally { $pipe.Dispose() }
}

# The simulated helper takes the real one's place on the pipe, so the widget shows it; afterwards the real one is back.
function Invoke-Simulate([string]$Name) {
    $names = 'strix', 'scar', 'tuf', 'g14', 'zenbook', 'z13', 'radeon'
    if ($Name -notin $names) { throw "simulate which laptop? $($names -join ' | ')" }
    if (-not (Test-Path $built)) { throw 'Nothing built yet: run .\orbit.ps1 build' }
    $state = Join-Path $dataDir 'state.json'
    if ((Test-Path $state) -and ((Get-Content $state -Raw | ConvertFrom-Json).MuxQueued -ge 0)) {
        throw 'A mode is queued for the next restart, which the real helper has to look after. Cancel it first.'
    }
    Stop-Helper
    try {
        $p = Start-Process $built -ArgumentList '--simulate', $Name -PassThru
        "The widget now shows a simulated laptop ($Name). Ctrl+C, or Stop in its menu, brings the real one back."
        while (-not $p.HasExited) { Start-Sleep -Milliseconds 300 }
    } finally {
        if ($p -and -not $p.HasExited) { $p.Kill() }
        Start-Sleep -Milliseconds 500
        if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) { Start-ScheduledTask -TaskName $taskName }
    }
}

function Show-Log([string]$Match, [int]$Count) {
    Get-Content (Join-Path $dataDir 'helper.log') | Where-Object { -not $Match -or $_ -match $Match } | Select-Object -Last $Count
}

switch ($Task) {
    'build'     { Invoke-Build }
    'install'   { Invoke-Install }
    'deploy'    { Invoke-Build; Invoke-Install }
    'uninstall' { Invoke-Uninstall }
    'check'     { Build-Mod (Join-Path $env:TEMP 'gpu-orbit-check.dll') 'check' }
    'widget'    { Invoke-Widget }
    'public'    { Invoke-Public $text }
    'autoupdate' { Set-AdminTask autoupdate $text }
    'share' { Set-AdminTask share $text }
    'scripts' { Set-AdminTask scripts $text }
    'setup'     { if ($text -match '^demo\b\s*(.*)$') { Show-SetupDemo $Matches[1] } elseif ($text -notin '', 'beta', 'dev') { throw 'setup, setup beta, setup dev, or setup demo ...?' } else { Invoke-Setup $(if ($text) { $text } else { 'release' }) } }
    'send'      { if (-not $text) { throw 'send what? e.g. .\orbit.ps1 send ping' }; Connect-Helper $text 0 }
    'watch'     { Connect-Helper '' ([int]"0$text") }
    'log'       { Show-Log $text $Lines }
    'release'   { if ($text -notin '', 'beta') { throw 'release, or release beta?' }; Invoke-Release $(if ($text) { $text } else { 'release' }) }
    'simulate'  { Invoke-Simulate $text }
    'limits'    {
        Show-Log 'charge limit|restart:|limit|failed' 25
        '--- G-Helper log'
        Get-Content (Join-Path $env:APPDATA 'GHelper\log.txt') -Tail 400 | Select-String 'Battery|App launched|Limit' |
            Select-Object -Last 20 | ForEach-Object { $_.Line }
        '--- config'
        "charge_limit = $((Get-Content (Join-Path $env:APPDATA 'GHelper\config.json') -Raw | ConvertFrom-Json).charge_limit)"
    }
    default     {
        # the comment at the top is the help
        $src = [IO.File]::ReadAllText($PSCommandPath)
        $src.Substring(2, $src.IndexOf('#>') - 2).Trim()
        if ($Task -ne 'help') { Write-Error "unknown task: $Task" }
    }
}
if ($script:failed) { exit 1 }
