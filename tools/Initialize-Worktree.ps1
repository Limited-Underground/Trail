[CmdletBinding()]
param(
    # Another checkout of this repository that already has the pinned components. By default every
    # other worktree of this repository is tried, in the order `git worktree list` gives them.
    [string] $From,
    # The Android SDK folder. By default ANDROID_HOME, then ANDROID_SDK_ROOT, then the standard
    # Android Studio place under the user's local application data.
    [string] $AndroidSdk,
    # Only report what is there and what is missing; change nothing.
    [switch] $Check
)

# I-103: a fresh worktree (or clone) lacks three things Git does not carry, so the Heltec V4 bench
# target (Link Test included) does not configure and Gradle does not find the Android SDK:
#   1. the pinned libsodium sources   tests\benchmarks\crypto\esp_idf\espressif_libsodium_1_0_22\managed_components\espressif__libsodium
#   2. the pinned RadioLib component  firmware\targets\heltec_v4_bench\managed_components\jgromes__radiolib
#   3. android\local.properties       (sdk.dir), unless ANDROID_HOME is set in every shell that runs Gradle
# This script copies 1 and 2 from another checkout on this PC, after checking them, and writes 3.
# It downloads nothing, replaces nothing that is already there and touches no device.
# With no other checkout to copy from, the ESP-IDF component manager fetches both components on the
# first online `idf.py reconfigure` (their versions and hashes are pinned in the dependencies.lock files).

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$sodiumProject = 'tests\benchmarks\crypto\esp_idf\espressif_libsodium_1_0_22'
$components = @(
    [pscustomobject]@{
        Name = 'libsodium 1.0.22 (espressif/libsodium)'
        Path = Join-Path $sodiumProject 'managed_components\espressif__libsodium'
        Lock = Join-Path $sodiumProject 'dependencies.lock'
        LockKey = 'espressif/libsodium'
        Manifest = Join-Path $sodiumProject 'source-manifest.sha256'
    },
    [pscustomobject]@{
        Name = 'RadioLib 7.7.1 (jgromes/radiolib)'
        Path = 'firmware\targets\heltec_v4_bench\managed_components\jgromes__radiolib'
        Lock = 'firmware\targets\heltec_v4_bench\dependencies.lock'
        LockKey = 'jgromes/radiolib'
        Manifest = $null
    }
)

function Get-LockedHash([string] $lockPath, [string] $key) {
    # dependencies.lock: "  <key>:" followed by "    component_hash: <64 hex>".
    $lines = Get-Content -LiteralPath $lockPath
    for ($i = 0; $i -lt $lines.Count - 1; $i++) {
        if ($lines[$i] -match "^\s+$([regex]::Escape($key)):\s*$" -and
            $lines[$i + 1] -match '^\s+component_hash:\s*([0-9a-f]{64})\s*$') { return $Matches[1] }
    }
    throw "No component_hash for $key in $lockPath"
}

# Why a component folder is not the pinned one, or $null when it is.
function Test-Component([string] $folder, $component) {
    if (-not (Test-Path -LiteralPath $folder -PathType Container)) { return 'not there' }
    $marker = Join-Path $folder '.component_hash'
    $locked = Get-LockedHash (Join-Path $root $component.Lock) $component.LockKey
    if (-not (Test-Path -LiteralPath $marker -PathType Leaf)) { return 'no .component_hash file' }
    if ((Get-Content -LiteralPath $marker -Raw).Trim() -ne $locked) { return 'its .component_hash is not the locked one' }
    if (-not $component.Manifest) { return $null }
    # The committed inventory names every file with its size and SHA-256: the folder must match it exactly.
    $expected = @{}
    foreach ($line in Get-Content -LiteralPath (Join-Path $root $component.Manifest)) {
        $name, $size, $sha = $line -split "`t"
        $expected[$name] = "$size $sha"
    }
    $base = (Resolve-Path -LiteralPath $folder).Path.TrimEnd('\') + '\'
    $seen = 0
    foreach ($file in Get-ChildItem -LiteralPath $folder -Recurse -File -Force) {
        if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { return "a link inside: $($file.FullName)" }
        $name = $file.FullName.Substring($base.Length).Replace('\', '/')
        if (-not $expected.ContainsKey($name)) { return "an extra file: $name" }
        $sha = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($expected[$name] -ne "$($file.Length) $sha") { return "a changed file: $name" }
        $seen++
    }
    if ($seen -ne $expected.Count) { return "$($expected.Count - $seen) files missing" }
    return $null
}

function Get-OtherCheckouts {
    if ($From) { return @((Resolve-Path -LiteralPath $From).Path) }
    $here = (Resolve-Path -LiteralPath $root).Path
    $listed = & git -C $root worktree list --porcelain 2>$null
    if ($LASTEXITCODE -ne 0) { return @() }
    return @($listed | Where-Object { $_ -like 'worktree *' } | ForEach-Object { $_.Substring(9).Replace('/', '\') } |
        Where-Object { (Test-Path -LiteralPath $_ -PathType Container) -and ((Resolve-Path -LiteralPath $_).Path -ne $here) })
}

$missing = 0
foreach ($component in $components) {
    $target = Join-Path $root $component.Path
    $why = Test-Component $target $component
    if (-not $why) { "OK       $($component.Name)"; continue }
    if (Test-Path -LiteralPath $target) {
        # Never replaced by this script: a person decides what to do with a folder that is not the pinned one.
        "PROBLEM  $($component.Name): $target is there but is not the pinned component ($why)"
        $missing++
        continue
    }
    $source = $null
    foreach ($checkout in Get-OtherCheckouts) {
        $candidate = Join-Path $checkout $component.Path
        if (-not (Test-Component $candidate $component)) { $source = $candidate; break }
    }
    if (-not $source) {
        "MISSING  $($component.Name): no other checkout has the pinned copy. Run an online ``idf.py reconfigure`` in its project, or pass -From <checkout>."
        $missing++
    } elseif ($Check) {
        "MISSING  $($component.Name): would be copied from $source"
        $missing++
    } else {
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        Copy-Item -LiteralPath $source -Destination $target -Recurse
        $why = Test-Component $target $component
        if ($why) { throw "$($component.Name): the copy in $target is not the pinned component ($why)" }
        "COPIED   $($component.Name) from $source"
    }
}

$properties = Join-Path $root 'android\local.properties'
if (Test-Path -LiteralPath $properties -PathType Leaf) {
    "OK       android\local.properties"
} else {
    $sdk = @($AndroidSdk, $env:ANDROID_HOME, $env:ANDROID_SDK_ROOT,
        $(if ($env:LOCALAPPDATA) { Join-Path $env:LOCALAPPDATA 'Android\Sdk' })) |
        Where-Object { $_ -and (Test-Path -LiteralPath (Join-Path $_ 'platforms') -PathType Container) } | Select-Object -First 1
    if (-not $sdk) {
        "MISSING  android\local.properties: no Android SDK found. Pass -AndroidSdk <folder> or set ANDROID_HOME."
        $missing++
    } elseif ($Check) {
        "MISSING  android\local.properties: would point to $sdk"
        $missing++
    } else {
        # Forward slashes need no escaping in a properties file. The file is ignored by Git (it names a local path).
        Set-Content -LiteralPath $properties -Value "sdk.dir=$((Resolve-Path -LiteralPath $sdk).Path.Replace('\', '/'))" -Encoding ascii
        "WROTE    android\local.properties (sdk.dir=$sdk)"
    }
}

if ($missing) { "$missing item(s) need attention."; exit 1 }
"This checkout is ready for the Heltec V4 bench build and for Gradle."
exit 0
