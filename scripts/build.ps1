[CmdletBinding()]
param(
    [ValidateSet('dev', 'release-win64', 'sdk', 'sdk-examples')]
    [string] $Profile = 'dev',
    [string] $Tag,
    [string] $OutputRoot,
    [switch] $Package,
    [switch] $InstallToGame
)

$ErrorActionPreference = 'Stop'
if ($InstallToGame) {
    throw 'Direct installation is disabled. Use .agents/workflow/scripts/version_build.py for verified local deployment.'
}
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $OutputRoot) {
    if ($env:GITHUB_ACTIONS -ne 'true') { throw 'Local builds require an explicit isolated -OutputRoot.' }
    $OutputRoot = Join-Path $repoRoot 'dist'
}
$OutputRoot = [IO.Path]::GetFullPath($OutputRoot).TrimEnd('\', '/')

function Assert-UnlinkedPath {
    param([string] $Path)
    if (Test-Path -LiteralPath $Path) {
        $item = Get-Item -LiteralPath $Path -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Build output cannot traverse a reparse point: $Path"
        }
    }
}

if ($env:GITHUB_ACTIONS -ne 'true') {
    $trees = & git -C $repoRoot worktree list --porcelain -z
    if ($LASTEXITCODE -ne 0 -or -not $trees) { throw 'Cannot determine the primary Git checkout.' }
    $primaryEntry = ($trees -split [char]0, 2)[0]
    if (-not $primaryEntry.StartsWith('worktree ')) { throw 'Cannot determine the primary Git checkout.' }
    $canonicalDist = [IO.Path]::GetFullPath((Join-Path $primaryEntry.Substring(9) 'dist')).TrimEnd('\', '/')
    if ($OutputRoot.Equals($canonicalDist, [StringComparison]::OrdinalIgnoreCase) -or
        $OutputRoot.StartsWith($canonicalDist + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'Local builds cannot write to the canonical dist directory.'
    }
    # Reject aliases through junctions/symlinks, including existing parents of a new output.
    $ancestor = $OutputRoot
    while ($ancestor) {
        Assert-UnlinkedPath $ancestor
        $parent = Split-Path $ancestor -Parent
        if (-not $parent -or $parent -eq $ancestor) { break }
        $ancestor = $parent
    }
}

function Invoke-Native {
    param([string] $Program, [string[]] $Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed with exit code $LASTEXITCODE"
    }
}

$versionMatch = [regex]::Match(
    (Get-Content -Raw (Join-Path $repoRoot 'src\loader\config.py')),
    "(?m)^VERSION\s*=\s*'(?<version>\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)'"
)
if (-not $versionMatch.Success) { throw 'Could not read VERSION from src/loader/config.py.' }
$version = $versionMatch.Groups['version'].Value

$hookVersionMatch = [regex]::Match(
    (Get-Content -Raw (Join-Path $repoRoot 'src\hook\state.hpp')),
    '(?m)^#define\s+MODLOADER_VERSION\s+"(?<version>\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)"'
)
if (-not $hookVersionMatch.Success -or $hookVersionMatch.Groups['version'].Value -ne $version) {
    throw "VERSION in src/loader/config.py ($version) and MODLOADER_VERSION in src/hook/state.hpp must match."
}

if ($Tag) {
    if ($Tag -notmatch '^v(?<version>\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)$') {
        throw "Invalid release tag '$Tag'; expected vX.Y.Z or vX.Y.Z-prerelease."
    }
    if ($Matches.version -ne $version) {
        throw "Tag $Tag does not match source version $version."
    }
    if (-not $Package) { throw 'A release tag can only be used together with -Package.' }
}
if ($Package -and -not $Tag) {
    $Tag = "v$version"
}

$sourceChanges = & git -C $repoRoot status --porcelain --untracked-files=all
if ($LASTEXITCODE -ne 0 -or $sourceChanges) {
    throw 'Build requires a clean committed source checkout.'
}
$null = & git -C $repoRoot rev-parse --verify HEAD
if ($LASTEXITCODE -ne 0) { throw 'Build requires a local source commit.' }

$pythonCommand = Get-Command python -ErrorAction Stop
if ($env:GITHUB_ACTIONS -eq 'true') {
    $python = $pythonCommand.Source
} else {
    $venvPython = Join-Path $repoRoot '.venv\Scripts\python.exe'
    if (-not (Test-Path -LiteralPath $venvPython)) {
        Invoke-Native $pythonCommand.Source @('-m', 'venv', (Join-Path $repoRoot '.venv'))
    }
    $python = $venvPython
}
$pythonVersionText = & $python -c "import sys; print(f'{sys.version_info.major}.{sys.version_info.minor}.{sys.version_info.micro}')"
if ($LASTEXITCODE -ne 0) { throw 'Could not read the Python version.' }
if ([version]$pythonVersionText -lt [version]'3.11') {
    throw 'The build requires Python 3.11 or newer.'
}

$buildRoot = Join-Path ([IO.Path]::GetTempPath()) ("DirtTownModLoaderBuild-" + [guid]::NewGuid().ToString('N'))
$buildRoot = [IO.Path]::GetFullPath($buildRoot)
$expectedTempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
$versionRoot = Join-Path $OutputRoot "v$version"
Assert-UnlinkedPath $versionRoot
Assert-UnlinkedPath (Join-Path $versionRoot 'modloader')
if (Test-Path -LiteralPath (Join-Path $versionRoot 'build-manifest.json')) {
    throw "Build output already has a manifest: $versionRoot"
}
New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
New-Item -ItemType Directory -Path $versionRoot -Force | Out-Null

try {
    if ($Profile -eq 'sdk' -or $Profile -eq 'sdk-examples') {
        Invoke-Native $python @((Join-Path $repoRoot 'scripts\sync_sdk.py'), '--check')
        $includeExamples = ($Profile -eq 'sdk-examples')
        $packagePrefix = if ($includeExamples) { "DirtTown-ModLoader-SDK-Examples-v$version" } else { "DirtTown-ModLoader-SDK-v$version" }
        $sdkStage = Join-Path $buildRoot $packagePrefix
        New-Item -ItemType Directory -Path $sdkStage -Force | Out-Null
        Invoke-Native $python @(
            '-c', 'import sys; sys.path.insert(0, sys.argv[1]); from scripts.verify_release import stage_tracked_sdk; stage_tracked_sdk(sys.argv[1], sys.argv[2], sys.argv[3] == str(True).lower())',
            $repoRoot, $sdkStage, $includeExamples.ToString().ToLowerInvariant()
        )
        Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination $sdkStage -Force
        Copy-Item -LiteralPath (Join-Path $repoRoot 'README.md') -Destination $sdkStage -Force

        $sdkArchive = Join-Path $versionRoot "$packagePrefix.zip"
        Compress-Archive -Path (Join-Path $sdkStage '*') -DestinationPath $sdkArchive -Force
        $sha256 = (Get-FileHash -LiteralPath $sdkArchive -Algorithm SHA256).Hash.ToLowerInvariant()
        [IO.File]::WriteAllText("$sdkArchive.sha256", "$sha256  $(Split-Path $sdkArchive -Leaf)`n", [Text.UTF8Encoding]::new($false))
        Invoke-Native $python @(
            (Join-Path $repoRoot 'scripts\verify_release.py'), $sdkArchive,
            '--checksum', "$sdkArchive.sha256",
            '--profile', $Profile
        )
        Write-Host "SDK package ($Profile): $sdkArchive"
        return
    }

    & $python -c "from importlib.util import find_spec; raise SystemExit(0 if find_spec('PyInstaller') and find_spec('sentry_sdk') else 1)" *> $null
    if ($LASTEXITCODE -ne 0 -or $env:GITHUB_ACTIONS -eq 'true') {
        Invoke-Native $python @('-m', 'pip', 'install', '--disable-pip-version-check', '-r', (Join-Path $repoRoot 'requirements-build.txt'))
    }

    if (-not (Get-Command gcc -ErrorAction SilentlyContinue) -and (Test-Path 'C:\mingw64\bin')) {
        $env:PATH = "C:\mingw64\bin;$env:PATH"
    }
    $gcc = Get-Command gcc -ErrorAction SilentlyContinue
    $gpp = Get-Command g++ -ErrorAction SilentlyContinue
    $objdump = Get-Command objdump -ErrorAction SilentlyContinue
    if (-not $gcc -or -not $gpp -or -not $objdump) {
        throw 'MinGW-w64 gcc, g++, and objdump must be available in PATH (or C:\mingw64\bin).'
    }

    $dllOutput = Join-Path $versionRoot 'modloader\dt_hook.dll'
    New-Item -ItemType Directory -Path (Split-Path $dllOutput -Parent) -Force | Out-Null

    $minhookRoot = Join-Path $repoRoot 'src\hook\third_party\minhook'
    $luaRoot = Join-Path $repoRoot 'src\hook\third_party\lua'
    $luaSrcRoot = Join-Path $luaRoot 'src'
    $sourceRoot = Join-Path $minhookRoot 'src'
    $includeRoot = Join-Path $minhookRoot 'include'
    $hookSrcRoot = Join-Path $repoRoot 'src\hook'
    $objectRoot = Join-Path $buildRoot 'minhook-objects'
    $luaObjectRoot = Join-Path $buildRoot 'lua-objects'
    New-Item -ItemType Directory -Path $objectRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $luaObjectRoot -Force | Out-Null

    $cSources = @(
        (Join-Path $sourceRoot 'buffer.c'),
        (Join-Path $sourceRoot 'hook.c'),
        (Join-Path $sourceRoot 'trampoline.c'),
        (Join-Path $sourceRoot 'hde\hde64.c')
    )
    $objects = @()
    for ($index = 0; $index -lt $cSources.Count; $index++) {
        $object = Join-Path $objectRoot "minhook-$index.o"
        Invoke-Native $gcc.Source @(
            '-c', '-O2', '-std=c11', '-D_WIN32_WINNT=0x0601',
            "-I$includeRoot", "-I$sourceRoot", "-I$(Join-Path $sourceRoot 'hde')",
            $cSources[$index], '-o', $object
        )
        $objects += $object
    }

    $luaSources = Get-ChildItem -LiteralPath $luaSrcRoot -Filter '*.c' | Sort-Object Name
    foreach ($luaFile in $luaSources) {
        $luaObj = Join-Path $luaObjectRoot ($luaFile.BaseName + '.o')
        Invoke-Native $gcc.Source @(
            '-c', '-O2', '-std=c99', '-D_WIN32_WINNT=0x0601',
            "-I$luaSrcRoot",
            $luaFile.FullName, '-o', $luaObj
        )
        $objects += $luaObj
    }

    $hookLibSources = @(
        (Join-Path $hookSrcRoot 'metadata.cpp'),
        (Join-Path $hookSrcRoot 'scanner.cpp'),
        (Join-Path $hookSrcRoot 'mod_storage.cpp'),
        (Join-Path $hookSrcRoot 'script_host.cpp'),
        (Join-Path $hookSrcRoot 'paint_shop.cpp'),
        (Join-Path $hookSrcRoot 'vehicle_paint.cpp'),
        (Join-Path $hookSrcRoot 'resource_hook.cpp'),
        (Join-Path $hookSrcRoot 'parser_hook.cpp'),
        (Join-Path $hookSrcRoot 'ui_panel.cpp'),
        (Join-Path $hookSrcRoot 'sim_input_hook.cpp'),
        (Join-Path $hookSrcRoot 'world_hud_hook.cpp')
    )
    $dllSources = @((Join-Path $hookSrcRoot 'main.cpp')) + $hookLibSources

    $linkArguments = @(
        '-shared', '-static', '-O2', '-Wall', '-Wextra', '-std=c++20',
        '-static-libgcc', '-static-libstdc++', '-D_WIN32_WINNT=0x0601',
        "-I$includeRoot", "-I$hookSrcRoot"
    ) + $dllSources + $objects + @('-luser32', '-lbcrypt', '-o', $dllOutput)
    Invoke-Native $gpp.Source $linkArguments

    $dllImports = & $objdump.Source '-p' $dllOutput
    if ($LASTEXITCODE -ne 0) { throw 'Could not inspect hook DLL imports.' }
    $runtimeImports = @($dllImports | Select-String 'DLL Name:\s*(libwinpthread-1|libstdc\+\+-6|libgcc_s_(seh|sjlj|dw2)-1)\.dll')
    if ($runtimeImports.Count -gt 0) {
        throw "Hook DLL depends on an unbundled MinGW runtime: $($runtimeImports -join ', ')"
    }

    $hookTestSource = Join-Path $repoRoot 'tests\cpp\hook_tests.cpp'
    if (-not (Test-Path -LiteralPath $hookTestSource)) { throw 'Required native test source is missing.' }
    $hookTestExe = Join-Path $buildRoot 'hook-tests.exe'
    $testArgs = @(
        '-O2', '-std=c++20', '-D_WIN32_WINNT=0x0601',
        "-I$includeRoot", "-I$hookSrcRoot",
        $hookTestSource
    ) + $hookLibSources + $objects + @('-luser32', '-lbcrypt', '-o', $hookTestExe)
    Invoke-Native $gpp.Source $testArgs
    Invoke-Native $hookTestExe @()

    Invoke-Native $python @(
        '-m', 'PyInstaller', '--noconfirm', '--clean', '--onefile', '--console',
        '--name', 'modloader_dt',
        '--paths', (Join-Path $repoRoot 'src'),
        '--distpath', $versionRoot,
        '--workpath', (Join-Path $buildRoot 'pyinstaller-work'),
        '--specpath', (Join-Path $buildRoot 'pyinstaller-spec'),
        (Join-Path $repoRoot 'src\modloader_entry.py')
    )
    Invoke-Native (Join-Path $versionRoot 'modloader_dt.exe') @('--help')

    if ($Package -or $Profile -eq 'release-win64') {
        if ($Profile -eq 'release-win64') {
            $notesPath = Join-Path $buildRoot 'release-notes.md'
            Invoke-Native $python @(
                (Join-Path $repoRoot 'scripts\extract_release_notes.py'), $version,
                '--changelog', (Join-Path $repoRoot 'CHANGELOG.md'), '--output', $notesPath
            )
        }

        $packageRoot = Join-Path $buildRoot "DirtTown-ModLoader-v$version-win64"
        New-Item -ItemType Directory -Path (Join-Path $packageRoot 'modloader') -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $versionRoot 'modloader_dt.exe') -Destination $packageRoot
        Copy-Item -LiteralPath $dllOutput -Destination (Join-Path $packageRoot 'modloader')
        Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination $packageRoot
        Copy-Item -LiteralPath (Join-Path $minhookRoot 'LICENSE.txt') -Destination (Join-Path $packageRoot 'MINHOOK-LICENSE.txt')
        Copy-Item -LiteralPath (Join-Path $luaRoot 'LICENSE.txt') -Destination (Join-Path $packageRoot 'LUA-LICENSE.txt')
        Copy-Item -LiteralPath (Join-Path $repoRoot 'README.md') -Destination $packageRoot
        Copy-Item -LiteralPath (Join-Path $repoRoot 'CHANGELOG.md') -Destination $packageRoot

        $archivePath = Join-Path $versionRoot "DirtTown-ModLoader-v$version-win64.zip"
        Compress-Archive -Path (Join-Path $packageRoot '*') -DestinationPath $archivePath -Force
        $sha256 = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
        [IO.File]::WriteAllText("$archivePath.sha256", "$sha256  $(Split-Path $archivePath -Leaf)`n", [Text.UTF8Encoding]::new($false))
        Invoke-Native $python @(
            (Join-Path $repoRoot 'scripts\verify_release.py'), $archivePath,
            '--checksum', "$archivePath.sha256",
            '--profile', 'release-win64'
        )
        if ($Profile -eq 'release-win64') {
            Copy-Item -LiteralPath $notesPath -Destination (Join-Path $versionRoot 'release-notes.md') -Force
        }
        Write-Host "Release package: $archivePath"
    }

    Write-Host "Build output: $versionRoot"
} finally {
    $resolvedBuildRoot = [IO.Path]::GetFullPath($buildRoot)
    if ($resolvedBuildRoot.StartsWith($expectedTempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path $resolvedBuildRoot -Leaf).StartsWith('DirtTownModLoaderBuild-', [StringComparison]::Ordinal)) {
        Remove-Item -LiteralPath $resolvedBuildRoot -Recurse -Force
    }
}
