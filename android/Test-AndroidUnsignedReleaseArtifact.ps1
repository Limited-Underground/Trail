[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $JdkRoot,
    [Parameter(Mandatory = $true)]
    [string] $AndroidSdkRoot,
    [Parameter(Mandatory = $true)]
    [string] $ArtifactPath,

    [switch] $V1Production
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Assert-Condition {
    param(
        [Parameter(Mandatory = $true)]
        [bool] $Condition,
        [Parameter(Mandatory = $true)]
        [string] $Message
    )
    if (-not $Condition) {
        throw $Message
    }
}

function Invoke-CheckedText {
    param(
        [Parameter(Mandatory = $true)]
        [string] $FilePath,
        [Parameter(Mandatory = $true)]
        [string[]] $Arguments,
        [Parameter(Mandatory = $true)]
        [string] $Failure
    )
    $output = @(& $FilePath @Arguments 2>&1)
    if ($LASTEXITCODE -ne 0) {
        throw $Failure
    }
    return ($output -join "`n")
}

function Get-PackagedResourcePath {
    param(
        [Parameter(Mandatory = $true)]
        [string] $ResourceDump,
        [Parameter(Mandatory = $true)]
        [string] $ResourceName
    )
    $lines = $ResourceDump -split "`r?`n"
    for ($index = 0; $index -lt $lines.Count; $index++) {
        if ($lines[$index] -notmatch [regex]::Escape(":xml/${ResourceName}:")) {
            continue
        }
        $last = [Math]::Min($index + 3, $lines.Count - 1)
        for ($candidate = $index + 1; $candidate -le $last; $candidate++) {
            if ($lines[$candidate] -match '\bresource 0x') {
                break
            }
            if ($lines[$candidate] -match '\(string8\)\s+"([^"]+)"') {
                return $Matches[1]
            }
        }
    }
    throw 'A required packaged XML resource could not be located.'
}

function Assert-ExclusionDomains {
    param(
        [Parameter(Mandatory = $true)]
        [string] $XmlTree
    )
    $requiredDomains = @('database', 'external', 'file', 'root', 'sharedpref')
    $blocks = @([regex]::Matches($XmlTree, '(?ms)^\s*E: exclude\b.*?(?=^\s*E: exclude\b|\z)'))
    Assert-Condition ($blocks.Count -eq $requiredDomains.Count) 'Packaged backup exclusions have an unexpected entry count.'
    $domains = @()
    foreach ($block in $blocks) {
        $domain = [regex]::Matches($block.Value, 'A: domain="([^"]+)"')
        $paths = [regex]::Matches($block.Value, 'A: path="([^"]+)"')
        Assert-Condition ($domain.Count -eq 1) 'Each packaged backup exclusion must contain one domain.'
        Assert-Condition ($paths.Count -eq 1 -and $paths[0].Groups[1].Value -eq '.') 'Each packaged backup exclusion must contain exactly path dot.'
        $domains += $domain[0].Groups[1].Value
    }
    $domains = @($domains | Sort-Object)
    $expected = @($requiredDomains | Sort-Object)
    Assert-Condition (-not (Compare-Object -ReferenceObject $expected -DifferenceObject $domains)) 'Packaged backup exclusions differ from the exact domain allowlist.'
}

$java = Join-Path $JdkRoot 'bin\java.exe'
$buildTools = Join-Path $AndroidSdkRoot 'build-tools\35.0.0'
$aapt = Join-Path $buildTools 'aapt.exe'
$apksigner = Join-Path $buildTools 'apksigner.bat'
$dexdump = Join-Path $buildTools 'dexdump.exe'
foreach ($required in @($java, $aapt, $apksigner, $dexdump, $ArtifactPath)) {
    Assert-Condition (Test-Path -LiteralPath $required -PathType Leaf) 'A required OT-087 artifact-inspection input is unavailable.'
}

$env:JAVA_HOME = (Resolve-Path -LiteralPath $JdkRoot).Path
$artifact = (Resolve-Path -LiteralPath $ArtifactPath).Path
$item = Get-Item -LiteralPath $artifact
Assert-Condition ($item.Length -gt 0 -and $item.Length -le 256MB) 'OT-087 artifact size exceeds the bounded inspection limit.'

$badging = Invoke-CheckedText $aapt @('dump', 'badging', $artifact) 'Packaged application identity inspection failed.'
$package = [regex]::Match($badging, "(?m)^package: name='([^']+)' versionCode='([^']+)' versionName='([^']+)'")
Assert-Condition $package.Success 'Packaged application identity is missing.'
Assert-Condition ($package.Groups[1].Value -eq 'io.github.nbjelanovic.otclient') 'Packaged application ID differs from the accepted value.'
Assert-Condition ($package.Groups[2].Value -eq '1') 'Packaged version code differs from the accepted value.'
Assert-Condition ($package.Groups[3].Value -eq '1.0.0') 'Packaged version name differs from the accepted value.'
Assert-Condition ($badging -match "(?m)^sdkVersion:'26'$" ) 'Packaged minimum SDK differs from the accepted value.'
Assert-Condition ($badging -match "(?m)^targetSdkVersion:'36'$" ) 'Packaged target SDK differs from the accepted value.'
Assert-Condition ($badging -notmatch '(?m)^application-debuggable') 'Release artifact must not be debuggable.'

$permissionsText = Invoke-CheckedText $aapt @('dump', 'permissions', $artifact) 'Packaged permission inspection failed.'
$permissionLines = @($permissionsText -split "`r?`n" | Where-Object { $_ -match '^uses-permission' })
$permissions = @()
foreach ($line in $permissionLines) {
    $parsed = [regex]::Match($line, "^uses-permission(?:-sdk-[0-9]+)?: name='([^']+)'$")
    Assert-Condition $parsed.Success 'Packaged permission output contains an unrecognized uses-permission form.'
    $permissions += $parsed.Groups[1].Value
}
$permissions = @($permissions | Sort-Object)
$expectedPermissions = @(
    # D-287 (location stays on): this phone's GPS feeds the device in the background, under a location-type
    # foreground service; admitted by ConnectedDeviceManifestPolicyTest since OT-0451.
    'android.permission.ACCESS_BACKGROUND_LOCATION',
    'android.permission.ACCESS_COARSE_LOCATION',
    'android.permission.ACCESS_FINE_LOCATION',
    'android.permission.FOREGROUND_SERVICE_LOCATION',
    'android.permission.BLUETOOTH_CONNECT',
    'android.permission.BLUETOOTH_SCAN',
    'android.permission.CAMERA',
    'android.permission.FOREGROUND_SERVICE',
    'android.permission.FOREGROUND_SERVICE_CONNECTED_DEVICE',
    'android.permission.POST_NOTIFICATIONS',
    'android.permission.RECEIVE_BOOT_COMPLETED',
    'android.permission.USE_FULL_SCREEN_INTENT',
    'io.github.nbjelanovic.otclient.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION'
) | Sort-Object
Assert-Condition ($permissions.Count -eq $expectedPermissions.Count) 'Packaged permission count differs from the exact allowlist.'
Assert-Condition (-not (Compare-Object -ReferenceObject $expectedPermissions -DifferenceObject $permissions)) 'Packaged permissions differ from the exact allowlist.'

$manifest = Invoke-CheckedText $aapt @('dump', 'xmltree', $artifact, 'AndroidManifest.xml') 'Packaged manifest inspection failed.'
Assert-Condition ($manifest -match 'android:allowBackup.*\(type 0x12\)0x0') 'Packaged manifest must disable backup.'
Assert-Condition ($manifest -notmatch 'android:debuggable') 'Packaged manifest must not enable debugging.'
Assert-Condition ($manifest -notmatch 'android:testOnly') 'Packaged manifest must not be test-only.'
Assert-Condition ($manifest -notmatch '(?m)^\s*E: instrumentation') 'Packaged manifest must not contain instrumentation.'
foreach ($forbidden in @('PublicLinkAutomaticTerminationPolicy', 'PublicLinkProbeInstrumentation')) {
    Assert-Condition ($manifest -notmatch [regex]::Escape($forbidden)) 'Packaged manifest contains an OT-085 test-only component.'
}
# OT-177: the V1-Test diagnostic recorder and its storage must never reach production.
$forbiddenDiagnostics = @(
    'V1TestConnectionLog',
    'V1TestConnectionTraceMachine',
    'V1TestTraceEmission',
    'AndroidV1TestLogStorage',
    'V1TestLogRuntime',
    'V1TestRecordingConnector',
    'V1TestServiceObservation',
    'V1TestApplication',
    'V1TestLogActivity',
    'V1TestMainActivity',
    'V1ScreenGalleryActivity',
    'V1TestConnectionCategory',
    'V1TestLogShare',
    'shareV1TestConnectionLog',
    # OT-0664: only the debug build tells the walk logger how a text goes; the tracer is in test builds.
    'walklogger',
    'V1TextTracer'
)
foreach ($forbidden in $forbiddenDiagnostics) {
    Assert-Condition ($manifest -notmatch [regex]::Escape($forbidden)) 'Packaged manifest contains an OT-177 test-only diagnostic component.'
}

if ($V1Production) {
    # JNI debuggability is a Gradle build-type setting without an APK manifest attribute.
    $appBuild = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'app\build.gradle.kts')
    $release = [regex]::Matches($appBuild, '(?ms)^[ \t]*getByName\("release"\)\s*\{(?<body>[^{}]*)\}')
    Assert-Condition ($release.Count -eq 1) 'V1 production requires one explicit release build type.'
    foreach ($setting in @('isDebuggable', 'isJniDebuggable')) {
        $settingWrites = [regex]::Matches($release[0].Groups['body'].Value, "\b${setting}\s*=")
        $disabled = $release[0].Groups['body'].Value -match "(?m)^[ \t]*${setting}[ \t]*=[ \t]*false[ \t]*\r?$"
        Assert-Condition ($settingWrites.Count -eq 1 -and $disabled) "Disable $setting in the release build type."
    }

    # A custom Application can opt into the evaluation profile or attach the V1-Test recorder.
    $application = [regex]::Match($manifest, '(?ms)^[ \t]*E: application\b[^\r\n]*\r?\n(?<attributes>.*?)(?=^[ \t]*E:|\z)')
    Assert-Condition $application.Success 'V1 production application manifest element is missing.'
    Assert-Condition ($application.Groups['attributes'].Value -notmatch 'android:name') 'V1 production requires the default Application.'
    Assert-Condition ($manifest -notmatch '(?m)^[ \t]*E: profileable\b') 'V1 production must not be profileable.'
}

$resourceDump = Invoke-CheckedText $aapt @('dump', '--values', 'resources', $artifact) 'Packaged resource-table inspection failed.'
$supportProviders = @([regex]::Matches($manifest, '(?ms)^(?<indent>[ \t]*)E: provider\b.*?(?=^\k<indent>E:|\z)') |
    Where-Object { $_.Value -match 'android:name[^\r\n]*="androidx\.core\.content\.FileProvider"' })
Assert-Condition ($supportProviders.Count -eq 1) 'Packaged support export must have exactly one FileProvider.'
$supportProvider = $supportProviders[0].Value
Assert-Condition ($supportProvider -match 'android:authorities[^\r\n]*="io\.github\.nbjelanovic\.otclient\.support-files"') 'Packaged support provider authority differs from the application scope.'
Assert-Condition ($supportProvider -match 'android:exported.*\(type 0x12\)0x0') 'Packaged support provider must not be exported.'
Assert-Condition ($supportProvider -match 'android:grantUriPermissions.*\(type 0x12\)0xffffffff') 'Packaged support provider must use explicit URI grants.'
Assert-Condition ($supportProvider -match 'android\.support\.FILE_PROVIDER_PATHS') 'Packaged support provider paths metadata is missing.'
$supportPath = Get-PackagedResourcePath $resourceDump 'support_file_paths'
$supportRules = Invoke-CheckedText $aapt @('dump', 'xmltree', $artifact, $supportPath) 'Packaged support-path inspection failed.'
$supportElements = @([regex]::Matches($supportRules, '(?m)^\s*E: ([a-z-]+)\b') | ForEach-Object { $_.Groups[1].Value })
Assert-Condition (($supportElements -join ',') -eq 'paths,cache-path') 'Packaged support sharing must expose only one cache path.'
Assert-Condition ($supportRules -match 'A: path="support-reports/"') 'Packaged support sharing must be confined to support-reports.'
$backupPath = Get-PackagedResourcePath $resourceDump 'backup_rules'
$extractionPath = Get-PackagedResourcePath $resourceDump 'data_extraction_rules'
$backupRules = Invoke-CheckedText $aapt @('dump', 'xmltree', $artifact, $backupPath) 'Packaged backup-rule inspection failed.'
$extractionRules = Invoke-CheckedText $aapt @('dump', 'xmltree', $artifact, $extractionPath) 'Packaged data-extraction-rule inspection failed.'
Assert-Condition ($backupRules -match '(?m)^E: full-backup-content') 'Packaged full-backup rules have the wrong root.'
Assert-ExclusionDomains $backupRules
Assert-Condition ($extractionRules -match '(?m)^E: data-extraction-rules') 'Packaged data-extraction rules have the wrong root.'
$cloudMarker = [regex]::Match($extractionRules, '(?m)^\s*E: cloud-backup')
$transferMarker = [regex]::Match($extractionRules, '(?m)^\s*E: device-transfer')
Assert-Condition ($cloudMarker.Success -and $transferMarker.Success -and $cloudMarker.Index -lt $transferMarker.Index) 'Packaged data-extraction branches are missing or out of order.'
$cloudRules = $extractionRules.Substring($cloudMarker.Index, $transferMarker.Index - $cloudMarker.Index)
$transferRules = $extractionRules.Substring($transferMarker.Index)
Assert-ExclusionDomains $cloudRules
Assert-ExclusionDomains $transferRules

Add-Type -AssemblyName System.IO.Compression.FileSystem
$tempRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
$dexRoot = [IO.Path]::GetFullPath((Join-Path $tempRoot ('OpenTrail.OT087.Dex.' + [IO.Path]::GetRandomFileName())))
Assert-Condition ($dexRoot.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase)) 'The OT-087 DEX temp target is unsafe.'
$archive = $null
$dexCount = 0
New-Item -ItemType Directory -Path $dexRoot | Out-Null
try {
    $archive = [IO.Compression.ZipFile]::OpenRead($artifact)
    $entries = @($archive.Entries | ForEach-Object { $_.FullName })
    if ($V1Production) {
        $nativeDebugEntries = @($entries | Where-Object { $_ -match '(?i)(?:^|/)(?:gdbserver|gdb\.setup|lldb-server)(?:$|/)' })
        Assert-Condition ($nativeDebugEntries.Count -eq 0) 'V1 production contains native debug tooling.'
    }
    $signatureEntries = @($entries | Where-Object { $_ -match '(?i)^META-INF/(?:MANIFEST\.MF|[^/]+\.(?:SF|RSA|DSA|EC))$' })
    Assert-Condition ($signatureEntries.Count -eq 0) 'Unsigned artifact unexpectedly contains a v1 signature surface.'
    $dexEntries = @($archive.Entries | Where-Object { $_.FullName -match '^classes(?:[0-9]+)?\.dex$' })
    Assert-Condition ($dexEntries.Count -gt 0 -and $dexEntries.Count -le 16) 'Release artifact DEX count is outside the bounded inspection limit.'
    $totalDexBytes = ($dexEntries | Measure-Object -Property Length -Sum).Sum
    Assert-Condition ($totalDexBytes -le 256MB) 'Release artifact DEX payload exceeds the bounded inspection limit.'
    $dexCount = $dexEntries.Count
    foreach ($entry in $dexEntries) {
        Assert-Condition ($entry.Length -gt 0 -and $entry.Length -le 64MB) 'A packaged DEX entry exceeds the bounded inspection limit.'
        $destination = Join-Path $dexRoot $entry.FullName
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination, $false)
        $checksumOutput = @(& $dexdump -c $destination 2>&1)
        Assert-Condition ($LASTEXITCODE -eq 0 -and ($checksumOutput -join "`n") -match 'Checksum verified') 'Packaged DEX checksum verification failed.'
        $dexStrings = @(& $dexdump -s $destination 2>&1)
        Assert-Condition ($LASTEXITCODE -eq 0) 'Packaged DEX string inspection failed.'
        $forbiddenMatches = @(
            $dexStrings |
                Select-String -SimpleMatch -Pattern @('PublicLinkAutomaticTerminationPolicy', 'PublicLinkProbeInstrumentation')
        )
        Assert-Condition ($forbiddenMatches.Count -eq 0) 'Packaged DEX contains an OT-085 test-only helper.'
        $diagnosticMatches = @($dexStrings | Select-String -SimpleMatch -Pattern $forbiddenDiagnostics)
        Assert-Condition ($diagnosticMatches.Count -eq 0) 'Packaged DEX contains an OT-177 test-only diagnostic class.'
        if ($V1Production) {
            $productionExclusions = @(
                'V1Test',
                'V1ScreenGalleryActivity',
                'FakeCompanionTransport',
                'DeterministicGroupLocationFixtures',
                'ModeChoicePanel',
                'LocalTestPanel',
                'androidx/compose/ui/tooling/ComposeViewAdapter',
                'androidx/compose/ui/test/',
                'androidx/test/runner/'
            )
            $included = @($dexStrings | Select-String -SimpleMatch -Pattern $productionExclusions |
                Select-Object -ExpandProperty Pattern -Unique)
            Assert-Condition ($included.Count -eq 0) ('V1 production DEX contains debug or bench contents: ' + ($included -join ', '))
        }
    }
} finally {
    if ($null -ne $archive) {
        $archive.Dispose()
    }
    if (Test-Path -LiteralPath $dexRoot) {
        Remove-Item -LiteralPath $dexRoot -Recurse -Force
    }
}
Assert-Condition (-not (Test-Path -LiteralPath $dexRoot)) 'OT-087 DEX temp cleanup failed.'

$signatureOutput = @(& $apksigner verify --verbose $artifact 2>&1)
$signatureText = $signatureOutput -join "`n"
Assert-Condition ($LASTEXITCODE -ne 0) 'OT-087 artifact must remain unsigned.'
Assert-Condition ($signatureText -match 'DOES NOT VERIFY' -and $signatureText -match 'Missing META-INF/MANIFEST\.MF') 'OT-087 artifact did not produce the exact unsigned result.'

$hash = (Get-FileHash -LiteralPath $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Output 'OT087_UNSIGNED_RELEASE_ARTIFACT=PASS'
if ($V1Production) {
    Write-Output 'V1_PRODUCTION_APK_SURFACES=PASS'
}
Write-Output 'OT087_APPLICATION_ID=io.github.nbjelanovic.otclient'
Write-Output 'OT087_VERSION_CODE=1'
Write-Output 'OT087_VERSION_NAME=1.0.0'
Write-Output 'OT087_MIN_SDK=26'
Write-Output 'OT087_TARGET_SDK=36'
Write-Output ('OT087_PERMISSION_COUNT=' + $permissions.Count)
Write-Output ('OT087_DEX_COUNT=' + $dexCount)
Write-Output ('OT177_TEST_ONLY_DIAGNOSTICS_EXCLUDED=' + $forbiddenDiagnostics.Count)
Write-Output ('OT087_SIZE_BYTES=' + $item.Length)
Write-Output ('OT087_SHA256=' + $hash)
Write-Output 'OT087_SIGNATURE=UNSIGNED'
Write-Output 'OT087_TEMP_CLEANUP=PASS'
exit 0
