# One Piece: Grand Recompilation: static recompilation pipeline (default project opga = One Piece Grand Adventure, GameCube NTSC-U GOQEAF).
#   powershell -File tools/build.ps1 [-Stage all|map|rebind|translate|configure|compile] [-Jobs N] [-Project opga] [-NoTables] [-TableGuard]
# Stages (each one reruns the ones after it with -Stage all):
#   map        projects/<Project>/MAP.txt from Ghidra names + Dolphin SDK signatures (tools/build-function-map.mjs)
#   rebind     re-point the vendored runtime's HLE bindings at the project's addresses (tools/rebind-runtime.mjs)
#   translate  translator: translate-recursive, generate-data-init, emit-build-shards -> generated/ (the Release
#              translator is built first when it is missing or older than a source under translator/src)
#   configure  product icon from the dump's banner (tools/make-icon.mjs -> build/icon), then CMake + Ninja with LLVM-MinGW clang -> build/native
#   compile    ninja -> build/native/opga-recomp.exe (product target name comes from runtime/CMakeLists.txt)
# Inputs come from data/ at the repo root (a folder or a directory link, never committed): data/extract is the
# extracted GameCube disc (sys/ and files/, no partitions), data/totaldb.dsy Dolphin's signature DB (or OPGA_DOLPHIN_DSY).
# Logs go to build/logs/<stage>.log. Exit code is non-zero on the first failing stage.
# -NoTables (mod system phase 4 step 2, docs/mod-system-phase4.md G1): translate without the tables relocation (the
#   translation is then byte-identical to one without runtime.tables; the runtime keeps every table in place).
# -TableGuard (G17): the developer guard variant in build/guard: translate with --table-guard into build/guard/generated
#   (the data init and RuntimeConfig.h stay generated/'s, so run the normal translate first), configure and compile
#   build/guard/native. Every load and store whose address does not fold reports a read of an original table the map
#   missed ("[tables] guard: ..."). Only the guard check runs it (node tools/mods-check.mjs guard); logs build/logs/guard-*.
param(
    [ValidateSet('all', 'map', 'rebind', 'translate', 'configure', 'compile')] [string] $Stage = 'all',
    [int] $Jobs = 8,
    [string] $Target = '',
    [string] $Project = 'opga',
    [switch] $NoTables,
    [switch] $TableGuard
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path -replace '\\', '/'
$data = "$root/data"
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
$llvm = $env:OPGA_LLVM_MINGW
if (-not $llvm) {
    $llvm = (Get-ChildItem "$env:LOCALAPPDATA/Microsoft/WinGet/Packages/MartinStorsjo.LLVM-MinGW.UCRT*/llvm-mingw-*/bin" -Directory |
        Sort-Object Name -Descending | Select-Object -First 1).FullName
}
$llvm = $llvm -replace '\\', '/'
$env:Path = ($llvm -replace '/', '\') + ';' + $env:Path
$dolphinDb = if ($env:OPGA_DOLPHIN_DSY) { $env:OPGA_DOLPHIN_DSY } else { "$data/totaldb.dsy" }
$translator = "$root/translator/src/Translator.Cli/bin/Release/net11.0/Translator.Cli.dll"
$proj = "$root/projects/$Project"
if (-not (Test-Path "$proj/recomp.yml")) { throw "missing $proj/recomp.yml" }
$projectYml = "$proj/recomp.yml"
# The first translation entry point of the manifest (translation.entry_points), e.g. 0x80003154 for GOQEAF.
$entry = (Select-String -Path $projectYml -Pattern '^\s*-\s*(0x[0-9A-Fa-f]{8})' | Select-Object -First 1).Matches[0].Groups[1].Value
if (-not $entry) { throw "no translation entry point in $projectYml" }
$logs = "$root/build/logs"
New-Item -ItemType Directory -Force $logs | Out-Null
$tableArgs = @()
if ($NoTables) { $tableArgs += '--no-tables' }
if ($TableGuard) {
    if ($NoTables) { throw '-TableGuard needs the tables relocation (drop -NoTables)' }
    $tableArgs += '--table-guard'
}
# The guard variant's trees (G17); the release build keeps generated/ and build/native.
$gen = if ($TableGuard) { 'build/guard/generated' } else { 'generated' }
$native = if ($TableGuard) { "$root/build/guard/native" } else { "$root/build/native" }
$stepPrefix = if ($TableGuard) { 'guard-' } else { '' }

function Invoke-Step([string] $name, [scriptblock] $body) {
    $name = "$stepPrefix$name"
    $log = "$logs/$name.log"
    Write-Host "[opga-recomp] $name ..."
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # Windows PowerShell turns native stderr lines into terminating errors under 'Stop'; keep going and judge by
    # the exit code. Logs are UTF-8 so grep can read them.
    $ErrorActionPreference = 'Continue'
    & $body 2>&1 | ForEach-Object { "$_" } | Out-File -Encoding utf8 $log
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    Write-Host ("[opga-recomp] {0} exit={1} ({2:n1}s) log={3}" -f $name, $code, $sw.Elapsed.TotalSeconds, $log)
    if ($code -ne 0) { Get-Content $log -Tail 30; exit $code }
}

# The newest translator source (.cs, .csproj, .props, .targets under translator/src, bin/ and obj/ skipped), as UTC
# ticks; the same rule as tools/check-tables.mjs newestSource().
function Get-NewestTranslatorSource([string] $dir) {
    $newest = 0L
    foreach ($e in [IO.Directory]::EnumerateFileSystemEntries($dir)) {
        $name = [IO.Path]::GetFileName($e)
        if ([IO.Directory]::Exists($e)) {
            if ($name -eq 'bin' -or $name -eq 'obj') { continue }
            $newest = [Math]::Max($newest, (Get-NewestTranslatorSource $e))
        } elseif ($name -match '\.(cs|csproj|props|targets)$') {
            $newest = [Math]::Max($newest, [IO.File]::GetLastWriteTimeUtc($e).Ticks)
        }
    }
    return $newest
}

# The Release translator is rebuilt when it is missing or older than any of its sources (a worktree that switched to
# a branch with translator changes must not translate with the old dll).
function Test-TranslatorStale {
    if (-not (Test-Path $translator)) { return $true }
    return (Get-NewestTranslatorSource "$root/translator/src") -gt [IO.File]::GetLastWriteTimeUtc($translator).Ticks
}

$stages = @('map', 'rebind', 'translate', 'configure', 'compile')
$from = if ($Stage -eq 'all') { 0 } else { [array]::IndexOf($stages, $Stage) }
$run = if ($Stage -eq 'all') { $stages } else { @($Stage) }

foreach ($s in $run) {
    switch ($s) {
        'map' {
            Invoke-Step 'dsy-match' { node "$root/tools/dsy-match.mjs" "$data/extract/sys/main.dol" $dolphinDb "$proj/ghidra_functions.txt" "$proj/dsy_matches.txt" }
            Invoke-Step 'map' { node "$root/tools/build-function-map.mjs" "$data/extract/sys/main.dol" "$proj/ghidra_functions.txt" "$proj/dsy_matches.txt" "$proj/MAP.txt" "$proj/map_report.json" }
        }
        'rebind' { Invoke-Step 'rebind' { node "$root/tools/rebind-runtime.mjs" $root --project $Project } }
        'translate' {
            if (Test-TranslatorStale) {
                Invoke-Step 'translator-build' { dotnet build "$root/translator/src/Translator.Cli/Translator.Cli.csproj" -c Release }
                # msbuild leaves Translator.Cli.dll alone when only Translator.Core's implementation changed (the Cli is not
                # recompiled), so mark the build as current or every later translate would rebuild again.
                [IO.File]::SetLastWriteTimeUtc($translator, [DateTime]::UtcNow)
            }
            Push-Location $root
            try {
                if ($TableGuard) { New-Item -ItemType Directory -Force "$root/$gen/functions" | Out-Null }
                Invoke-Step 'translate' { dotnet $translator translate-recursive $entry --project $projectYml --outdir "$gen/functions" --output-metadata "$gen/base_translation_output.json" --production-source-bundle "$gen/base_translation_sources.bin" --no-function-files --prune-stale --threads 12 @tableArgs }
                if (-not $TableGuard) { Invoke-Step 'datainit' { dotnet $translator generate-data-init --project $projectYml } }
                Invoke-Step 'shards' { dotnet $translator emit-build-shards --project $projectYml --base-metadata "$gen/base_translation_output.json" --base-functions-dir "$gen/functions" --out "$gen/build_shards" }
            } finally { Pop-Location }
        }
        'configure' {
            # Product icon from the user's dump (the disc banner files/opening.bnr) -> build/icon
            Invoke-Step 'icon' { node "$root/tools/make-icon.mjs" --dvd "$data/extract" --out "$root/build/icon" }
            $shardArgs = @()
            if ($TableGuard) {
                $shardArgs += "-DMKW_TRANSLATED_SHARD_MANIFEST=$root/$gen/build_shards/shards.cmake"
                # The guard tree reuses the release tree's fetched dependencies and downloads nothing.
                $releaseCache = "$root/build/native/CMakeCache.txt"
                if (-not (Test-Path $releaseCache)) { throw "-TableGuard configures from the release build's dependencies: build build/native first" }
                foreach ($line in Get-Content $releaseCache) {
                    if ($line -match '^(FETCHCONTENT_SOURCE_DIR_[A-Z0-9_-]+):PATH=(.+)$') { $shardArgs += "-D$($Matches[1])=$($Matches[2])" }
                }
                $shardArgs += '-DFETCHCONTENT_FULLY_DISCONNECTED=ON'
            }
            Invoke-Step 'configure' {
                cmake -S "$root/runtime" -B $native -G Ninja -DCMAKE_BUILD_TYPE=Release @shardArgs `
                    "-DCMAKE_C_COMPILER=$llvm/clang.exe" "-DCMAKE_CXX_COMPILER=$llvm/clang++.exe" "-DCMAKE_RC_COMPILER=$llvm/llvm-windres.exe" `
                    "-DMKW_AURORA_DIR=$root/third_party/aurora" "-DMKW_TRANSLATED_COMPILE_JOBS=$Jobs" "-DOPGA_ICON_DIR=$root/build/icon"
            }
        }
        'compile' {
            $targetArgs = if ($Target) { @('--target', $Target) } else { @() }
            Invoke-Step 'compile' { cmake --build $native --parallel $Jobs @targetArgs }
        }
    }
}
