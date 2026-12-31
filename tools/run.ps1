# Runs the recompiled OPGA executable for a bounded time and keeps its log.
#   powershell -File tools/run.ps1 [-Seconds 20] [-Headless] [-Shot] [-ShotAt '10,14'] [-Exe <path>] [-ConfigExtra <toml>] [-QuickStart]
# Uses the portable layout of the runtime: build/native/portable.txt marks the root, so Config.toml, the memory card,
# cache and logs live in build/native/UserData. The disc is served from the extracted GameCube disc data/extract (sys/, files/) at the repo root
# (paths.dvd_root); memory-card saves (GCI files) go to build/native/UserData/USA/Card A. Output: build/logs/run.log.
param(
    [int] $Seconds = 20,
    [switch] $Headless,
    [switch] $Shot,          # capture the game window to build/logs/run.png right before the timeout
    [string] $ShotAt = '',   # extra captures at these seconds, e.g. '10,14.5,20' -> build/logs/run_<sec>.png
    [string] $Exe = '',
    [string] $ConfigExtra = '',  # TOML appended to the generated Config.toml, e.g. "[controller]`nrumble = false"
    [switch] $QuickStart         # keep [mods.quick-start] auto_load_save / skip_logos / skip_opening_movie at their defaults (on)
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$data = Join-Path $root 'data'   # folder or directory link, never committed
$native = Join-Path $root 'build/native'
if (-not $Exe) {
    $Exe = Get-ChildItem $native -Filter *.exe | Where-Object { $_.Name -notmatch 'test|probe' } |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Exe -or -not (Test-Path $Exe)) { Write-Error "no game executable under $native (run build.ps1 -Stage compile)"; exit 2 }

# One run at a time: two processes would share the memory-card folder and build/logs.
$exeName = [IO.Path]::GetFileNameWithoutExtension($Exe)
$running = Get-Process $exeName -ErrorAction SilentlyContinue
if ($running) { Write-Error "$exeName is already running (pid $($running.Id -join ',')); another run owns UserData and build/logs"; exit 3 }

$userData = Join-Path $native 'UserData'
New-Item -ItemType Directory -Force $userData | Out-Null
Set-Content -Encoding ascii (Join-Path $native 'portable.txt') 'One Piece: Grand Recompilation portable root (tools/run.ps1)'
# GOQEAF is a GameCube game: the only user state is Config.toml and the memory card (aurora::card makes USA/Card A).
$dvd = (Join-Path $data 'extract') -replace '\\', '/'
$extra = $ConfigExtra
# The timed input scripts of the check tools follow the game's own start (memory-card window, logos, movie), so a run turns
# the quicker start off unless -QuickStart is given or the extra TOML has a [mods.quick-start] table of its own.
if (-not $QuickStart -and $extra -notmatch '(?m)^\s*\[mods\.quick-start\]') {
    $extra = "[mods.quick-start]`nauto_load_save = false`nskip_logos = false`nskip_opening_movie = false`n" + $extra
}
@"
# Written by tools/run.ps1
[paths]
dvd_root = "$dvd"
"@ + "`n" + $extra + "`n" | Set-Content -Encoding utf8 (Join-Path $userData 'Config.toml')

$logs = Join-Path $root 'build/logs'
New-Item -ItemType Directory -Force $logs | Out-Null
$out = Join-Path $logs 'run.stdout.log'
$err = Join-Path $logs 'run.stderr.log'
$runArgs = @()
if ($Headless) { $runArgs += '--headless' }
# OPGA_RUN_EXTRA_ARGS: more runtime options for every run, e.g. '--disable-mod cheats-menu' (a check tool run with a
# bundled mod turned off; the runtime accepts only --headless and --disable-mod <id>).
if ($env:OPGA_RUN_EXTRA_ARGS) { $runArgs += ($env:OPGA_RUN_EXTRA_ARGS -split '\s+' | Where-Object { $_ }) }
$llvm = (Get-ChildItem "$env:LOCALAPPDATA/Microsoft/WinGet/Packages/MartinStorsjo.LLVM-MinGW.UCRT*/llvm-mingw-*/bin" -Directory |
    Sort-Object Name -Descending | Select-Object -First 1).FullName
if ($llvm) { $env:Path = "$llvm;" + $env:Path }   # libc++/libunwind DLLs when the exe is not statically linked

Write-Host "[opga-run] $Exe $runArgs (timeout ${Seconds}s)"
$sw = [Diagnostics.Stopwatch]::StartNew()
$startArgs = @{ FilePath = $Exe; WorkingDirectory = $native; PassThru = $true; NoNewWindow = $true
    RedirectStandardOutput = $out; RedirectStandardError = $err }
if ($runArgs.Count) { $startArgs.ArgumentList = $runArgs }   # Windows PowerShell rejects an empty -ArgumentList
$p = Start-Process @startArgs
$shotPath = Join-Path $logs 'run.png'
function Save-Shot([string] $path) {
    Add-Type -AssemblyName System.Drawing
    if (-not ('OpgaShot' -as [type])) {
        Add-Type @'
using System; using System.Runtime.InteropServices;
public static class OpgaShot {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
}
'@
    }
    $p.Refresh()
    $h = $p.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { Write-Warning "no main window to capture"; return }
    $r = New-Object OpgaShot+RECT
    [void][OpgaShot]::GetWindowRect($h, [ref]$r)
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    if ($w -le 0 -or $hh -le 0) { return }
    $bmp = New-Object System.Drawing.Bitmap $w, $hh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [void][OpgaShot]::PrintWindow($h, $dc, 2)   # PW_RENDERFULLCONTENT: works for D3D windows
    $g.ReleaseHdc($dc); $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    Write-Host "[opga-run] screenshot $path"
}
if ($ShotAt) {
    Get-ChildItem $logs -Filter 'run_*.png' | Remove-Item -ErrorAction SilentlyContinue
    $inv = [Globalization.CultureInfo]::InvariantCulture
    foreach ($t in ($ShotAt -split ',' | ForEach-Object { [double]::Parse($_.Trim(), $inv) } | Sort-Object)) {
        $wait = [int](($t - $sw.Elapsed.TotalSeconds) * 1000)
        if ($wait -gt 0 -and $p.WaitForExit($wait)) { break }
        # invariant culture: run_23.5.png, not run_23,5.png on a German locale
        Save-Shot (Join-Path $logs ([string]::Format($inv, 'run_{0}.png', $t)))
    }
}
if ($Shot) {
    Remove-Item $shotPath -ErrorAction SilentlyContinue
    $exited = $p.WaitForExit([int][Math]::Max(1000, ($Seconds - 2 - $sw.Elapsed.TotalSeconds) * 1000))
    if (-not $exited) {
        Save-Shot $shotPath
        $exited = $p.WaitForExit(2000)
    }
} else {
    $exited = $p.WaitForExit([int][Math]::Max(0, ($Seconds - $sw.Elapsed.TotalSeconds) * 1000))
}
if (-not $exited) { Stop-Process -Id $p.Id -Force; $p.WaitForExit() }
$code = if ($exited) { $p.ExitCode } else { 'timeout' }
$log = Join-Path $logs 'run.log'
@("# run.ps1 $(Get-Date -Format s) exe=$Exe seconds=$Seconds exit=$code elapsed=$([int]$sw.Elapsed.TotalSeconds)s",
  '## stdout') + (Get-Content $out -ErrorAction SilentlyContinue) + @('## stderr') + (Get-Content $err -ErrorAction SilentlyContinue) |
    Set-Content -Encoding utf8 $log
Write-Host "[opga-run] exit=$code log=$log"
Get-Content $log -Tail 40
