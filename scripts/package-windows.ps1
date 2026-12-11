#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][string]$QtRoot,
    [string]$OutputDirectory = 'dist',
    [string]$ExpectedTag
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

    $sourceUrl = "https://download.qt.io/archive/qt/6.8/$qtVersion/submodules/qtbase-everywhere-src-$qtVersion.tar.xz"
    # The bundled notices were extracted from the Qt Base source archive above.
    Write-Host "Adding Qt Base $qtVersion license texts and attribution"
    $notices = Join-Path $stage "Qt-$qtVersion-Notices"
    [IO.Compression.ZipFile]::ExtractToDirectory("$PSScriptRoot/qtbase-$qtVersion-notices.zip", $notices)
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

    Write-Host 'Creating the Windows ZIP'
    $stagedZip = Join-Path $scratch "$name.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($stage, $stagedZip, 'Optimal', $true)
    $smoke = Join-Path $scratch 'smoke'
    [IO.Compression.ZipFile]::ExtractToDirectory($stagedZip, $smoke)
    Write-Host 'Checking the packaged CLI without Qt on PATH'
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
