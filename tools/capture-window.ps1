# Captures the main window of a process at given seconds after this script starts: <Prefix><second>.png
param([int] $Id, [string] $Times, [string] $Prefix)
$sw = [Diagnostics.Stopwatch]::StartNew()
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Cap {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
}
'@
$inv = [Globalization.CultureInfo]::InvariantCulture
$p = Get-Process -Id $Id
foreach ($t in ($Times -split ',' | ForEach-Object { [double]::Parse($_, $inv) } | Sort-Object)) {
    $wait = [int]($t * 1000 - $sw.ElapsedMilliseconds)
    if ($wait -gt 0) { Start-Sleep -Milliseconds $wait }
    $p.Refresh()
    if ($p.HasExited -or $p.MainWindowHandle -eq [IntPtr]::Zero) { continue }
    $r = New-Object Cap+RECT
    [void][Cap]::GetWindowRect($p.MainWindowHandle, [ref]$r)
    $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $dc = $g.GetHdc()
    [void][Cap]::PrintWindow($p.MainWindowHandle, $dc, 2)   # PW_RENDERFULLCONTENT: works for covered windows too
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($Prefix + $t.ToString($inv) + '.png', [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
}
