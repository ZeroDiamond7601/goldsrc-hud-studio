#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][string]$QtRoot,
    [string]$OutputDirectory = 'dist',
    [string]$ExpectedTag,
    [string]$QtSourceArchive
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$projectDirectory = Split-Path $PSScriptRoot -Parent
$build = (Resolve-Path -LiteralPath $BuildDirectory).Path
$qt = (Resolve-Path -LiteralPath $QtRoot).Path
$app = Get-Item -LiteralPath (Join-Path $build 'Release/GoldSrcHudStudio.exe')
$version = $app.VersionInfo.ProductVersion
if ($app.VersionInfo.ProductName -cne 'GoldSrc HUD Studio' -or $version -cnotmatch '^\d+\.\d+\.\d+$') {
    throw 'Build a Release copy of GoldSrc HUD Studio with valid Windows version metadata before packaging.'
}
if ($ExpectedTag -and $ExpectedTag -cne "v$version") {
    throw "Release tag $ExpectedTag does not match app version $version."
}

$qtVersion = '6.8.3'
if ((& "$qt/bin/qmake.exe" -query QT_VERSION) -ne $qtVersion) {
    throw "This packaging script expects Qt $qtVersion and carries the notices for that version."
}

$name = "GoldSrc-HUD-Studio-v$version-win-x64"
$output = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName
$archive = Join-Path $output "$name.zip"
$checksum = "$archive.sha256"
if ((Test-Path -LiteralPath $archive) -or (Test-Path -LiteralPath $checksum)) {
    throw "The package or checksum already exists at $output."
}

$temp = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).Path
$scratch = Join-Path $temp "goldsrc-hud-package-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $scratch | Out-Null
try {
    $stage = Join-Path $scratch $name
    cmake --install $build --config Release --prefix $stage
    & "$qt/bin/windeployqt.exe" --release --no-compiler-runtime --no-translations `
        --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler `
        --skip-plugin-types generic,iconengines,imageformats,networkinformation,tls `
        "$stage/GoldSrcHudStudio.exe"

    $sourceName = "qtbase-everywhere-src-$qtVersion"
    $sourceUrl = "https://download.qt.io/archive/qt/6.8/$qtVersion/submodules/$sourceName.tar.xz"
    $source = $QtSourceArchive
    if (-not $source) {
        $source = Join-Path $scratch "$sourceName.tar.xz"
        curl.exe --fail --location --retry 3 --silent --show-error --output $source $sourceUrl
    }
    $sourceHash = '56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80'
    if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $sourceHash) {
        throw "Qt Base $qtVersion source checksum does not match the Qt release."
    }
    $source = (Resolve-Path -LiteralPath $source).Path
    tar.exe -xf $source -C $scratch "$sourceName/LICENSES" "$sourceName/src/3rdparty"

    $sourceDirectory = Join-Path $scratch $sourceName
    $notices = (New-Item -ItemType Directory -Path "$stage/Qt-$qtVersion-Notices").FullName
    Copy-Item -LiteralPath "$sourceDirectory/LICENSES" -Destination $notices -Recurse
    Get-ChildItem -LiteralPath "$sourceDirectory/src/3rdparty" -Recurse -File |
        Where-Object { $_.Name -match '^(LICENSE|LICENCE|COPYING|COPYRIGHT|NOTICE)([.\-_]|$)|^qt_attribution\.json$' } |
        ForEach-Object {
            $relative = [IO.Path]::GetRelativePath($sourceDirectory, $_.FullName)
            $target = Join-Path $notices $relative
            New-Item -ItemType Directory -Path (Split-Path $target) -Force | Out-Null
            Copy-Item -LiteralPath $_.FullName -Destination $target
        }
    Copy-Item -LiteralPath "$qt/sbom/qtbase-$qtVersion.spdx" -Destination $notices
    Copy-Item -LiteralPath "$projectDirectory/README.md" -Destination $stage
    @"
GoldSrc HUD Studio $version for Windows x64

Open GoldSrcHudStudio.exe. Keep the DLLs and plugin folders beside it.
Command-line tool: goldsrc-hud.exe --help

If Windows reports a missing Microsoft Visual C++ runtime, install the x64
redistributable from https://aka.ms/vc14/vc_redist.x64.exe

The app dynamically links Qt Base $qtVersion under LGPL-3.0-only. See
Qt-$qtVersion-Notices for the license texts, bundled third-party notices,
and the Qt Base software bill of materials. The Qt shared libraries can
be replaced with a compatible modified build. The corresponding source
is available at $sourceUrl

See README.md for usage and build instructions.
"@ | Set-Content -LiteralPath "$stage/START-HERE.txt" -Encoding utf8

    $stagedZip = Join-Path $scratch "$name.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($stage, $stagedZip, 'Optimal', $true)
    $smoke = Join-Path $scratch 'smoke'
    [IO.Compression.ZipFile]::ExtractToDirectory($stagedZip, $smoke)
    $savedPath = $env:PATH
    try {
        $env:PATH = "$env:SystemRoot/System32;$env:SystemRoot"
        $cliVersion = & "$smoke/$name/goldsrc-hud.exe" --version
        if ($cliVersion -cne "goldsrc-hud $version") {
            throw "The packaged CLI returned an unexpected version: $cliVersion"
        }
    } finally {
        $env:PATH = $savedPath
    }
    $hash = (Get-FileHash -LiteralPath $stagedZip -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::Copy($stagedZip, $archive)
    "$hash  $name.zip`n" | Set-Content -LiteralPath $checksum -Encoding ascii -NoNewline
    Write-Host "Packaged $archive"
} finally {
    Remove-Item -LiteralPath $scratch -Recurse -Force
}
