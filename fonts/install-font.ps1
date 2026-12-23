<#
Installs Google Sans Flex (SIL Open Font License, see OFL.txt) for the current user only: no admin.
Copies the font to %LOCALAPPDATA%\Microsoft\Windows\Fonts and registers it under HKCU.
Explorer picks up new fonts after a restart of explorer (or sign out / in).
#>
$ErrorActionPreference = 'Stop'
$src = Join-Path $PSScriptRoot 'GoogleSansFlex.ttf'
$dir = Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\Fonts'
New-Item -ItemType Directory -Force $dir | Out-Null
$dst = Join-Path $dir 'GoogleSansFlex.ttf'
Copy-Item $src $dst -Force
New-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows NT\CurrentVersion\Fonts' -Name 'Google Sans Flex (TrueType)' `
    -Value $dst -PropertyType String -Force | Out-Null
Add-Type -Namespace Win -Name Gdi -MemberDefinition '[DllImport("gdi32.dll", CharSet=CharSet.Unicode)] public static extern int AddFontResourceW(string f);
[DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);'
[void][Win.Gdi]::AddFontResourceW($dst)
$r = [IntPtr]::Zero
[void][Win.Gdi]::SendMessageTimeoutW([IntPtr]0xffff, 0x001D, [IntPtr]::Zero, [IntPtr]::Zero, 2, 1000, [ref]$r)   # WM_FONTCHANGE
"Installed Google Sans Flex for ${env:USERNAME}: $dst"
