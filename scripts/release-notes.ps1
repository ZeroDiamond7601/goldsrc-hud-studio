#Requires -Version 7.4
param(
    [Parameter(Mandatory)][ValidatePattern('^v\d+\.\d+\.\d+$')][string]$Tag,
    [string[]]$PublishedTags = @(),
    [string]$Repository = 'ZeroDiamond7601/goldsrc-hud-studio'
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$url = "https://github.com/$Repository"
$head = git rev-parse HEAD
$preview = $Tag -in $PublishedTags -and $Tag -notin @(git tag --points-at HEAD)
$previous = @(git tag --merged HEAD --sort=-version:refname) |
    Where-Object { $_ -cmatch '^v\d+\.\d+\.\d+$' -and $_ -in $PublishedTags -and
        ($preview -or [version]$_.Substring(1) -lt [version]$Tag.Substring(1)) } |
    Select-Object -First 1
$range = if ($previous) { "$previous..HEAD" } else { 'HEAD' }
$groups = [ordered]@{ 'New features' = @(); 'Fixes' = @(); 'Other changes' = @() }
$seen = @{}
foreach ($line in (git log --no-merges --format='%H %s' $range)) {
    $sha, $title = $line -split ' ', 2
    if (!$title -or $title -match '^(Publish Windows release|Remove completed one-time release notes workflow|Publish user-facing release notes for v[\d.]+|(?:release|bump version to) v?\d+\.\d+\.\d+)$' -or
        $title -match '\[skip notes\]') { continue }
    $group = switch -Regex ($title) {
        '^(feat|add|introduce)(\b|!)' { 'New features'; break }
        '^(fix|fixes|fixed|bugfix|resolve|correct)(\b|!)' { 'Fixes'; break }
        default { 'Other changes' }
    }
    $title = ($title -replace '^[a-z]+(?:\([^)]+\))?!?:\s+', '').Trim()
    if (!$title -or $seen[$title]) { continue }
    $seen[$title] = $true
    # Treat commit titles as plain text, including links and mentions.
    $safe = [regex]::Replace($title, '[&<>@#`*_~\[\]\\]', { param($m) "&#$([int][char]$m.Value);" })
    $groups[$group] += "- $safe ([$($sha.Substring(0,7))]($url/commit/$sha))"
}

if ($preview) { "## Changes since $Tag" } else { "## What's new in $Tag" }
''
foreach ($key in $groups.Keys) {
    if ($groups[$key].Count) {
        "### $key"
        ''
        $groups[$key]
        ''
    }
}
if (!$seen.Count) {
    'No individual changes were listed for this build.'
    ''
}
'### Windows x64'
''
'Download **GoldSrc-HUD-Studio-' + $Tag + '-win-x64.zip** under Assets, extract the entire folder, and run `GoldSrcHudStudio.exe`. The ZIP includes `goldsrc-hud.exe` for command-line use.'
''
$target = if ($preview) { $head } else { $Tag }
$changes = if ($previous) { "$url/compare/$previous...$target" } else { "$url/commits/$target" }
"[Quick start]($url#readme) · [Full changelog]($changes)"
