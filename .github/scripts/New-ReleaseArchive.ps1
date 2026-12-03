param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [Parameter(Mandatory)][string]$Destination,
    [string]$ReleaseTag
)

$ErrorActionPreference = 'Stop'
$source = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$build = (Resolve-Path $BuildDirectory).Path
$version = (Get-Item -LiteralPath (Join-Path $build 'ace88.exe')).VersionInfo.ProductVersion
if ($version -cnotmatch '^\d+\.\d+\.\d+$') {
    throw "Unexpected ace88.exe version: $version"
}
if ($ReleaseTag -and $ReleaseTag -cne "v$version") {
    throw "The tag must match the application version (v$version), got $ReleaseTag"
}

$directory = (New-Item -ItemType Directory -Path $Destination -Force).FullName
$name = "ace88-$version-windows-x64"
$stage = Join-Path $directory $name
if (Test-Path -LiteralPath $stage) {
    throw "The staging directory already exists: $stage"
}
$null = New-Item -ItemType Directory -Path $stage
foreach ($file in 'ace88.exe', 'ace88-rhythm-rom.exe', 'SDL3.dll', 'SDL3-LICENSE.txt') {
    Copy-Item -LiteralPath (Join-Path $build $file) -Destination $stage
}
foreach ($file in 'README.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'docs/USAGE.md', 'docs/BUILD.md',
                  'third_party/ymfm/LICENSE', 'third_party/chips/LICENSE') {
    $target = Join-Path $stage $file
    $null = New-Item -ItemType Directory -Path (Split-Path $target -Parent) -Force
    Copy-Item -LiteralPath (Join-Path $source $file) -Destination $target
}

$zip = Join-Path $directory "$name.zip"
Compress-Archive -Path $stage -DestinationPath $zip
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
[IO.File]::WriteAllText("$zip.sha256", "$hash  $name.zip" + [char]10)
Get-Item -LiteralPath $zip, "$zip.sha256"
