[CmdletBinding()]
param(
    [string] $Tag,
    [string] $OutputRoot,
    [switch] $Package,
    [switch] $InstallToGame
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $OutputRoot) { $OutputRoot = Join-Path $repoRoot 'dist' }
$OutputRoot = [IO.Path]::GetFullPath($OutputRoot)

function Invoke-Native {
    param([string] $Program, [string[]] $Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed with exit code $LASTEXITCODE"
    }
}

$versionMatch = [regex]::Match(
    (Get-Content -Raw (Join-Path $repoRoot 'modloader.py')),
    "(?m)^VERSION\s*=\s*'(?<version>\d+\.\d+\.\d+)'"
)
if (-not $versionMatch.Success) { throw 'Could not read VERSION from modloader.py.' }
$version = $versionMatch.Groups['version'].Value
$hookVersionMatch = [regex]::Match(
    (Get-Content -Raw (Join-Path $repoRoot 'hook_bridge.py')),
    "(?m)^HOOK_VERSION\s*=\s*'(?<version>\d+\.\d+\.\d+)'"
)
if (-not $hookVersionMatch.Success -or $hookVersionMatch.Groups['version'].Value -ne $version) {
    throw 'VERSION in modloader.py and HOOK_VERSION in hook_bridge.py must match.'
}

if ($Package -and -not $Tag) { throw '-Package requires a version tag such as v0.8.0.' }
if ($Tag) {
    if ($Tag -notmatch '^v(?<version>\d+\.\d+\.\d+)$') {
        throw "Invalid release tag '$Tag'; expected vX.Y.Z."
    }
    if ($Matches.version -ne $version) {
        throw "Tag $Tag does not match source version $version."
    }
    if (-not $Package) { throw 'A release tag can only be used together with -Package.' }
}

$gcc = Get-Command gcc -ErrorAction SilentlyContinue
$gpp = Get-Command g++ -ErrorAction SilentlyContinue
if (-not $gcc -or -not $gpp) { throw 'MinGW-w64 gcc and g++ must be available in PATH.' }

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
Invoke-Native $python @('-m', 'pip', 'install', '--disable-pip-version-check', '-r', (Join-Path $repoRoot 'requirements-build.txt'))

$buildRoot = Join-Path ([IO.Path]::GetTempPath()) ("DirtTownModLoaderBuild-" + [guid]::NewGuid().ToString('N'))
$buildRoot = [IO.Path]::GetFullPath($buildRoot)
$expectedTempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\') + '\'
$versionRoot = Join-Path $OutputRoot "v$version"
$dllOutput = Join-Path $versionRoot 'modloader\dirt_town_mod_overlay.dll'
New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
New-Item -ItemType Directory -Path (Split-Path $dllOutput -Parent) -Force | Out-Null

try {
    $minhookRoot = Join-Path $repoRoot 'hook\third_party\minhook'
    $sourceRoot = Join-Path $minhookRoot 'src'
    $includeRoot = Join-Path $minhookRoot 'include'
    $objectRoot = Join-Path $buildRoot 'minhook-objects'
    New-Item -ItemType Directory -Path $objectRoot -Force | Out-Null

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

    $linkArguments = @(
        '-shared', '-O2', '-std=c++20', '-static-libgcc', '-static-libstdc++',
        '-D_WIN32_WINNT=0x0601', "-I$includeRoot",
        (Join-Path $repoRoot 'hook\dirt_town_mod_overlay.cpp')
    )
    $linkArguments += $objects
    $linkArguments += @('-luser32', '-lgdi32', '-lbcrypt', '-o', $dllOutput)
    Invoke-Native $gpp.Source $linkArguments

    Invoke-Native $python @(
        '-m', 'PyInstaller', '--noconfirm', '--clean', '--onefile', '--console',
        '--name', 'modloader_dt', '--distpath', $versionRoot,
        '--workpath', (Join-Path $buildRoot 'pyinstaller-work'),
        '--specpath', (Join-Path $buildRoot 'pyinstaller-spec'),
        (Join-Path $repoRoot 'modloader.py')
    )

    if ($Package) {
        $notesPath = Join-Path $buildRoot 'release-notes.md'
        Invoke-Native $python @(
            (Join-Path $repoRoot 'scripts\extract_release_notes.py'), $version,
            '--changelog', (Join-Path $repoRoot 'CHANGELOG.md'), '--output', $notesPath
        )
        $tagRef = "${Tag}^{commit}"
        Invoke-Native git @('-C', $repoRoot, 'rev-parse', '--verify', $tagRef)
        $sourceZip = Join-Path $buildRoot 'source.zip'
        Invoke-Native git @('-C', $repoRoot, 'archive', '--format=zip', "--output=$sourceZip", $Tag)

        $packageRoot = Join-Path $buildRoot "DirtTown-ModLoader-v$version"
        New-Item -ItemType Directory -Path (Join-Path $packageRoot 'modloader') -Force | Out-Null
        New-Item -ItemType Directory -Path (Join-Path $packageRoot 'src') -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $versionRoot 'modloader_dt.exe') -Destination $packageRoot
        Copy-Item -LiteralPath $dllOutput -Destination (Join-Path $packageRoot 'modloader')
        Copy-Item -LiteralPath (Join-Path $repoRoot 'hook\third_party\minhook\LICENSE.txt') -Destination (Join-Path $packageRoot 'MINHOOK-LICENSE.txt')
        Copy-Item -LiteralPath (Join-Path $repoRoot 'README.md') -Destination $packageRoot
        Copy-Item -LiteralPath (Join-Path $repoRoot 'CHANGELOG.md') -Destination $packageRoot
        Expand-Archive -LiteralPath $sourceZip -DestinationPath (Join-Path $packageRoot 'src')

        $archivePath = Join-Path $versionRoot "DirtTown-ModLoader-v$version.zip"
        Compress-Archive -Path (Join-Path $packageRoot '*') -DestinationPath $archivePath -Force
        $sha256 = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
        [IO.File]::WriteAllText("$archivePath.sha256", "$sha256  $(Split-Path $archivePath -Leaf)`n", [Text.UTF8Encoding]::new($false))
        Copy-Item -LiteralPath $notesPath -Destination (Join-Path $versionRoot 'release-notes.md') -Force
        Write-Host "Release package: $archivePath"
    }

    if ($InstallToGame) {
        $gameRoot = Split-Path $repoRoot -Parent
        $gameModloaderDir = Join-Path $gameRoot 'modloader'
        New-Item -ItemType Directory -Path $gameModloaderDir -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $versionRoot 'modloader_dt.exe') -Destination (Join-Path $gameRoot 'modloader_dt.exe') -Force
        Copy-Item -LiteralPath $dllOutput -Destination (Join-Path $gameModloaderDir 'dirt_town_mod_overlay.dll') -Force
        Write-Host "Installed executable and hook DLL into $gameRoot"
    }

    Write-Host "Build output: $versionRoot"
} finally {
    $resolvedBuildRoot = [IO.Path]::GetFullPath($buildRoot)
    if ($resolvedBuildRoot.StartsWith($expectedTempRoot, [StringComparison]::OrdinalIgnoreCase) -and
        (Split-Path $resolvedBuildRoot -Leaf).StartsWith('DirtTownModLoaderBuild-', [StringComparison]::Ordinal)) {
        Remove-Item -LiteralPath $resolvedBuildRoot -Recurse -Force
    }
}
