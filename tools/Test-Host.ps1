[CmdletBinding()]
param(
    # CI runs these four complete wrappers in separate jobs. Local runs retain
    # the complete sequential matrix unless this explicit switch is supplied.
    [switch] $SkipSecurityOperators,
    # CI runs the matrix as parallel shards (.github/workflows/host-validation.yml).
    # All, the default, runs every shard here in the original order.
    [ValidateSet('All', 'Native', 'Python', 'SecurityNative', 'SecurityPythonA', 'SecurityPythonB')]
    [string] $Shard = 'All'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent $PSScriptRoot
$compilerCandidates = @()
if ($env:OPENTRAIL_MSYS2_ROOT) {
    $compilerCandidates += @(
        (Join-Path $env:OPENTRAIL_MSYS2_ROOT 'ucrt64\bin\g++.exe'),
        (Join-Path $env:OPENTRAIL_MSYS2_ROOT 'mingw64\bin\g++.exe')
    )
}
$compilerCandidates += @(
    'C:\msys64\ucrt64\bin\g++.exe',
    'C:\msys64\mingw64\bin\g++.exe'
)
$pathCompiler = Get-Command g++.exe -ErrorAction SilentlyContinue |
    Select-Object -First 1
if ($pathCompiler) {
    $compilerCandidates += $pathCompiler.Source
}
$compiler = $compilerCandidates |
    Select-Object -Unique |
    Where-Object { Test-Path -LiteralPath $_ } |
    Select-Object -First 1

if (-not $compiler) {
    throw 'A native GCC compiler was not found. Install the MSYS2 UCRT64 GCC toolchain first.'
}

$compilerDirectory = Split-Path -Parent $compiler
$env:Path = "$compilerDirectory;$env:Path"

$python = Get-Command python -ErrorAction SilentlyContinue
if ($null -eq $python) {
    throw 'Python was not found for the OpenTrail host validation matrix.'
}

$runNative = $Shard -in @('All', 'Native')
$runPython = $Shard -in @('All', 'Python')
$securityPart = @{ All = 'all'; SecurityNative = 'native'; SecurityPythonA = 'python-a'; SecurityPythonB = 'python-b' }[$Shard]

$buildDirectory = Join-Path $projectRoot "build\host-tests\run-$PID"
New-Item -ItemType Directory -Force -Path $buildDirectory | Out-Null
# Pinned libsodium download cache (tests/host/security_policy_lifecycle/dependencies.py).
if (-not $env:OPENTRAIL_LIBSODIUM_CACHE) {
    $env:OPENTRAIL_LIBSODIUM_CACHE = Join-Path $projectRoot 'build\dependency-cache\libsodium'
}

# Native shard: structural preamble, the C++ host builds and the diagnostic CLI
# smoke tests. The block bodies below keep their original indentation.
if ($runNative) {

# Check the same CMake selector used by the Heltec stack test before starting
# the long matrix. Importing the test definitions does not execute its tests.
$cmakePreflight = @'
import pathlib, runpy, shutil, sys
selector = runpy.run_path(sys.argv[1], run_name="opentrail_preflight")["cmake_command"]
candidate = selector()
if not pathlib.Path(candidate).is_file() and not shutil.which(candidate):
    raise SystemExit("CMake candidate is not an existing executable")
'@
& $python.Source -B -c $cmakePreflight (Join-Path $projectRoot 'tests\host\heltec_v4_ble_stack_config_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Heltec CMake prerequisite failed before host validation.' }

# The Windows Loader has no dependency on earlier host build output. Run its
# read-only environment/path preflight, then its one real validation early.
& (Join-Path $projectRoot 'tools\Test-WindowsLoader.ps1') -PreflightOnly
& (Join-Path $projectRoot 'tools\Test-WindowsLoader.ps1')

# Run checkout-sensitive target and frozen-harness contracts before the long
# native matrix so structural target changes fail in seconds, not at the end.
foreach ($containedSuite in @('radiolib_busy_source', 'noise_xk_contained_firmware', 'noise_xk_contained_endpoint', 'noise_xk_contained_runtime', 'noise_xk_contained_execution', 'noise_xk_receipt_observation_endpoint', 'noise_xk_receipt_observation_execution', 'noise_xk_console_source_probe', 'noise_xk_console_firmware_source', 'usb_console_binding', 'noise_xk_receipt_firmware_source', 'receipt_console_binding', 'receipt_ready_admission', 'noise_xk_console_execution_package')) {
    & $python.Source (Join-Path $projectRoot "tests\host\${containedSuite}_tests.py")
    if ($LASTEXITCODE -ne 0) { throw "Radio containment suite failed: $containedSuite" }
}
& $python.Source (Join-Path $projectRoot 'tools\region_selection_catalog.py')
if ($LASTEXITCODE -ne 0) { throw 'Generated saved-region catalog differs.' }
# OT-0304: inert phone automation and current readback/ACK admission.
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\standard_settings_phone_observation_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Standard settings phone observation tests failed.' }
# OT-218: exact-span BLE custody, real transport composition and observer admission.
foreach ($bleTrialTest in @('ble_confirmation_trial_tests.py', 'ble_confirmation_trial_transport_tests.py', 'ble_confirmation_operator_tests.py', 'ble_startup_diagnostics_tests.py')) {
    & $python.Source -X utf8 -B (Join-Path $projectRoot ('tests\host\' + $bleTrialTest))
    if ($LASTEXITCODE -ne 0) { throw "BLE trial test failed: $bleTrialTest" }
}
# OT-0101e: one-device GNSS custody and privacy-safe observation preparation.
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gnss_observation_trial_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'GNSS observation trial tests failed.' }

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gnss_lifecycle_trial_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'GNSS lifecycle sequence and restoration tests failed.' }
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gnss_lifecycle_handoff_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'GNSS lifecycle handoff tests failed.' }
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gnss_lifecycle_handoff_cli_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'GNSS lifecycle handoff CLI tests failed.' }

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\connection_diagnostic_capture_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Connection diagnostic capture tests failed.' }

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\connection_diagnostic_trial_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Connection diagnostic custody and operator tests failed.' }

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\connection_stack_retest_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Connection stack retest admission tests failed.' }

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\connection_capture_custody_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'Connection capture process-lifetime tests failed.' }

$fastStructuralTests = @(
    @{ File = 'host_validation_checkout_tests.py'; Failure = 'Host validation history checkout tests failed.' },
    @{ File = 'heltec_development_identity_tests.py'; Failure = 'Development device identity tests failed.' },
    @{ File = 'historical_target_dependency_boundary_tests.py'; Failure = 'Historical/live target dependency boundary tests failed.' },
    @{ File = 'crypto_benchmark_baseline_historical_tests.py'; Failure = 'OTCBL0 historical successor tests failed.' },
    @{ File = 'crypto_benchmark_baseline_historical_harness_tests.py'; Failure = 'OTCBL0 historical successor tamper tests failed.' },
    @{ File = 'raw_byte_checkout_policy_tests.py'; Failure = 'Authoritative raw-byte checkout policy tests failed.' },
    @{ File = 'heltec_v4_bench_target_tests.py'; Failure = 'Heltec V4 bench target admission tests failed.' },
    @{ File = 'compatibility_registry_tests.py'; Failure = 'Compatibility registry and page disagree (D-353).' },
    @{ File = 'f12_cut_watch_tests.py'; Failure = 'F12 power-cut log check tests failed.' },
    @{ File = 'wio_tracker_l1_target_tests.py'; Failure = 'Wio Tracker L1 radio-off target admission tests failed.' },
    @{ File = 'heltec_v43_radio_off_target_tests.py'; Failure = 'Heltec V4.3 radio-off target admission tests failed.' },
    @{ File = 'heltec_v43_radio_check_target_tests.py'; Failure = 'Heltec V4.3 radio check target admission tests failed.' },
    @{ File = 'heltec_v4_ble_stack_config_tests.py'; Failure = 'Heltec V4 BLE stack configuration admission tests failed.' },
    @{ File = 'gateway_settings_tests.py'; Failure = 'Gateway settings tests failed.' },
    @{ File = 'repeater_settings_tests.py'; Failure = 'Repeater settings tests failed.' },
    @{ File = 'part_version_tests.py'; Failure = 'Version number tests failed.' },
    @{ File = 'command_length_tests.py'; Failure = 'Compile command length tests failed.' },
    @{ File = 'group_urgent_text_tests.py'; Failure = 'Urgent group text tests failed.' },
    @{ File = 'heltec_v4_factory_reset_storage_tests.py'; Failure = 'Heltec V4 factory-reset storage admission tests failed.' },
    @{ File = 'factory_reset_state_partition_tests.py'; Failure = 'Factory-reset state partition tests (each board, its own partition table) failed.' },
    @{ File = 'enrollment_identity_nvs_tests.py'; Failure = 'Identity NVS and factory-reset behavioral tests failed.' },
    @{ File = 'public_profile_settings_tests.py'; Failure = 'Public profile settings behavioral tests failed.' },
    @{ File = 'heltec_v4_bench_partition_transition_tests.py'; Failure = 'Heltec V4 protected-storage transition admission tests failed.' },
    @{ File = 'ot120_candidate_build_harness_tests.py'; Failure = 'OT-120 candidate build-harness tests failed.' },
    @{ File = 'ot121_candidate_benchmark_harness_tests.py'; Failure = 'OT-121/OT-123 candidate benchmark-harness tests failed.' },
    @{ File = 'ot123_monocypher_candidate_benchmark_harness_tests.py'; Failure = 'OT-123 Monocypher benchmark-harness tests failed.' },
    @{ File = 'ot123_monocypher_preparation_tests.py'; Failure = 'OT-123 Monocypher preparation tests failed.' },
    @{ File = 'ot130_monocypher_bundle_authority_tests.py'; Failure = 'OT-130 Monocypher immutable bundle/authority host tests failed.' },
    @{ File = 'ot138_monocypher_boot_control_investigation_tests.py'; Failure = 'OT-138 Monocypher boot/control investigation host tests failed.' },
    @{ File = 'ot149_mbedtls_psa_preparation_tests.py'; Failure = 'OT-149 mbedTLS/PSA preparation tests failed.' },
    @{ File = 'ot149_mbedtls_psa_harness_tests.py'; Failure = 'OT-149 mbedTLS/PSA harness tests failed.' },
    @{ File = 'ot151_mbedtls_psa_corrected_target_tests.py'; Failure = 'OT-151 mbedTLS/PSA corrected-target tests failed.' },
    @{ File = 'firmwright_tests.py'; Failure = 'Firmwright linker and checker tests failed.' }
)
foreach ($test in $fastStructuralTests) {
    & $python.Source (Join-Path $projectRoot "tests\host\$($test.File)")
    if ($LASTEXITCODE -ne 0) {
        throw $test.Failure
    }
}

function Invoke-ExpectedNativeFailure {
    param(
        [Parameter(Mandatory = $true)]
        [string] $Executable,
        [Parameter(Mandatory = $true)]
        [string] $Argument
    )

    $previousPreference = $ErrorActionPreference
    try {
        # Windows PowerShell converts native stderr into ErrorRecord objects.
        # Keep expected negative CLI evidence capturable under the script-wide
        # Stop preference, then restore that preference immediately.
        $ErrorActionPreference = 'Continue'
        $output = & $Executable $Argument 2>&1
        $exitCode = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $previousPreference
    }

    [PSCustomObject]@{
        ExitCode = $exitCode
        Text = (@($output | ForEach-Object { $_.ToString() }) -join "`n")
    }
}

# Exact BLE host task observation: behavioral guard and target lifecycle wiring.
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\companion_host_stack_observer_tests.py') --output-root (Join-Path $buildDirectory 'companion-host-stack')
if ($LASTEXITCODE -ne 0) { throw 'BLE host stack observation tests failed.' }

$commonArguments = @(
    '-std=c++17',
    '-Wall',
    '-Wextra',
    '-Wpedantic',
    '-Werror',
    '-O2',
    '-I', (Join-Path $projectRoot 'firmware\components\radio\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\radio\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\companion\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\protocol\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\identity\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\delivery\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\gateway\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\diagnostics\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\diagnostics\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\location\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\location\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\maps\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\integration\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\persistence\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\persistence\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\security\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\security_evaluation\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\security\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\simulation\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\time\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\time\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\power\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\power\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\ui\include'),
    '-I', (Join-Path $projectRoot 'firmware\components\ui\test_support'),
    '-I', (Join-Path $projectRoot 'firmware\components\update\include'),
    '-I', (Join-Path $projectRoot 'firmware\targets\portable_client\include'),
    '-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'),
    '-I', (Join-Path $projectRoot 'tests\host\fixtures\libsodium_noise_xk'),
    '-I', (Join-Path $projectRoot 'tests\benchmarks\crypto\adapters\libsodium_noise_xk_v0'),
    '-I', (Join-Path $projectRoot 'tests\host\fixtures\monocypher_api'),
    '-I', (Join-Path $projectRoot 'tests\benchmarks\crypto\adapters\monocypher_api_v0'),
    '-I', (Join-Path $projectRoot 'tests\benchmarks\crypto\esp_idf\ot121_candidate_benchmarks\monocypher_ot129\main')
)

$builds = @(
    @{
        Name = 'host-only durable device inbox model'
        Output = Join-Path $buildDirectory 'device_inbox_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\device_inbox.cpp'),
            (Join-Path $projectRoot 'tests\host\device_inbox_tests.cpp')
        )
    },
    @{
        Name = 'connection diagnostics sensor display 1'
        Output = Join-Path $buildDirectory 'connection_diagnostics_1_tests.exe'
        Arguments = @('-pthread', '-DOPENTRAIL_CONNECTION_DIAGNOSTICS=1', '-DOPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_startup_display.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'tests\host\connection_diagnostics_tests.cpp')
        )
    },
    @{
        Name = 'connection diagnostics sensor display 0'
        Output = Join-Path $buildDirectory 'connection_diagnostics_0_tests.exe'
        Arguments = @('-pthread', '-DOPENTRAIL_CONNECTION_DIAGNOSTICS=1', '-DOPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY=0')
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_startup_display.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'tests\host\connection_diagnostics_tests.cpp')
        )
    },
    @{
        Name = 'evaluation confirmation runtime fault guard'
        Output = Join-Path $buildDirectory 'security_confirmation_runtime_guard_tests.exe'
        Sources = @((Join-Path $projectRoot 'tests\host\security_confirmation_runtime_guard_tests.cpp'))
    },
    @{
        Name = 'evaluation confirmation shared wire parity'
        Output = Join-Path $buildDirectory 'companion_confirmation_codec_tests.exe'
        RunArguments = @((Join-Path $projectRoot 'tests\fixtures\companion_confirmation_v1.json'))
        Sources = @((Join-Path $projectRoot 'tests\host\companion_confirmation_codec_tests.cpp'))
    },
    @{
        Name = 'benchmark-only libsodium Noise XK composition'
        Output = Join-Path $buildDirectory 'libsodium_noise_xk_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\benchmarks\crypto\adapters\libsodium_noise_xk_v0\noise_xk_libsodium.c'),
            (Join-Path $projectRoot 'tests\host\libsodium_noise_xk_composition_tests.cpp')
        )
    },
    @{
        Name = 'benchmark-only Monocypher API adapter'
        Output = Join-Path $buildDirectory 'monocypher_benchmark_api_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\benchmarks\crypto\adapters\monocypher_api_v0\monocypher_benchmark_api.c'),
            (Join-Path $projectRoot 'tests\host\monocypher_benchmark_api_tests.cpp')
        )
    },
    @{
        Name = 'real Monocypher Ed25519 RFC 8032 vector'
        Output = Join-Path $buildDirectory 'monocypher_real_ed25519_vector_tests.exe'
        Arguments = @(
            '-I', (Join-Path $projectRoot 'tests\benchmarks\crypto\monocypher\4.0.3\source\src\optional'),
            '-I', (Join-Path $projectRoot 'tests\benchmarks\crypto\monocypher\4.0.3\source\src')
        )
        Sources = @(
            (Join-Path $projectRoot 'tests\benchmarks\crypto\monocypher\4.0.3\source\src\monocypher.c'),
            (Join-Path $projectRoot 'tests\benchmarks\crypto\monocypher\4.0.3\source\src\optional\monocypher-ed25519.c'),
            (Join-Path $projectRoot 'tests\host\monocypher_real_ed25519_vector_tests.cpp')
        )
    },
    @{
        Name = 'OT-129 benchmark control protocol'
        Output = Join-Path $buildDirectory 'ot129_control_protocol_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\benchmarks\crypto\esp_idf\ot121_candidate_benchmarks\monocypher_ot129\main\ot129_control_protocol.c'),
            (Join-Path $projectRoot 'tests\host\ot129_control_protocol_tests.cpp')
        )
    },
    @{
        Name = 'radio transport'
        Output = Join-Path $buildDirectory 'radio_transport_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'tests\host\radio_transport_tests.cpp')
        )
    },
    @{
        Name = 'packet codec'
        Output = Join-Path $buildDirectory 'packet_codec_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\packet_codec_tests.cpp')
        )
    },
    @{
        Name = 'generic quick-status payload codec'
        Output = Join-Path $buildDirectory 'quick_status_codec_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\protocol\src\quick_status_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\quick_status_codec_tests.cpp')
        )
    },
    @{
        Name = 'BLE companion protocol and session admission'
        Output = Join-Path $buildDirectory 'companion_protocol_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protocol_tests.cpp')
        )
    },
    @{
        Name = 'fixed public companion BLE link information'
        Output = Join-Path $buildDirectory 'companion_public_link_info_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_link_info.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_public_link_info_tests.cpp')
        )
    },
    @{
        Name = 'configuration profile 0.2 shared codec parity'
        Output = Join-Path $buildDirectory 'companion_configuration_codec_tests.exe'
        RunArguments = @((Join-Path $projectRoot 'tests\fixtures\companion_configuration_v02.tsv').Replace('\', '/'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_configuration_codec_tests.cpp')
        )
    },
    @{
        Name = 'composed configuration name time and region dispatcher'
        Output = Join-Path $buildDirectory 'companion_configuration_dispatcher_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_dispatcher.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_region_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_time_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_location_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_sharing.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_stays_on.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_configuration_dispatcher_tests.cpp')
        )
    },
    @{
        Name = 'protected durable group lifecycle'
        Output = Join-Path $buildDirectory 'companion_group_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_join_claims.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_confirmation_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_message_numbers.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_group_owner_tests.cpp')
        )
    },
    @{
        Name = 'composed configuration name time and region dispatcher with groups nearby'
        Output = Join-Path $buildDirectory 'companion_configuration_dispatcher_nearby_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'), '-DOPENTRAIL_GROUPS_NEARBY=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_nearby_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_dispatcher.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_region_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_time_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_location_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_sharing.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_stays_on.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_configuration_dispatcher_tests.cpp')
        )
    },
    @{
        Name = 'composed configuration name time and region dispatcher with server direct messages'
        Output = Join-Path $buildDirectory 'companion_configuration_dispatcher_server_direct_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'), '-DOPENTRAIL_SERVER_DIRECT=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_server_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_dispatcher.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_region_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_time_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_location_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_sharing.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_stays_on.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_configuration_dispatcher_tests.cpp')
        )
    },
    @{
        Name = 'protected durable group lifecycle with groups nearby'
        Output = Join-Path $buildDirectory 'companion_group_owner_nearby_tests.exe'
        Arguments = @('-DOPENTRAIL_GROUPS_NEARBY=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_nearby_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_join_claims.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_confirmation_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_message_numbers.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_group_owner_tests.cpp')
        )
    },
    @{
        Name = 'evaluation confirmation profile and dispatcher'
        Output = Join-Path $buildDirectory 'companion_confirmation_dispatcher_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_dispatcher.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_region_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_time_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_confirmation_dispatcher_tests.cpp')
        )
    },
    @{
        Name = 'saved-region codec and transaction owner'
        Output = Join-Path $buildDirectory 'companion_region_owner_tests.exe'
        RunArguments = @((Join-Path $projectRoot 'tests\fixtures\companion_configuration_v03.tsv').Replace('\', '/'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_region_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_region_owner_tests.cpp')
        )
    },
    @{
        Name = 'target region storage with deterministic NVS seam'
        Output = Join-Path $buildDirectory 'companion_region_storage_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'), '-I', (Join-Path $projectRoot 'tests\host\fixtures\name_nvs'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_region_storage.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\first_region.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_region_storage_tests.cpp')
        )
    },
    @{
        Name = 'ThinkNode G3 serial download command'
        Output = Join-Path $buildDirectory 'serial_download_mode_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'))
        Sources = @((Join-Path $projectRoot 'tests\host\serial_download_mode_tests.cpp'))
    },
    @{
        Name = 'target name storage with deterministic NVS seam'
        Output = Join-Path $buildDirectory 'companion_name_storage_tests.exe'
        Arguments = @(
            '-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'),
            '-I', (Join-Path $projectRoot 'tests\host\fixtures\name_nvs')
        )
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_name_storage.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_name_storage_tests.cpp')
        )
    },
    @{
        Name = 'target trust storage with an NVS of the real size (I-373)'
        Output = Join-Path $buildDirectory 'direct_trust_storage_tests.exe'
        Arguments = @(
            '-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'),
            '-I', (Join-Path $projectRoot 'tests\host\fixtures\trust_nvs')
        )
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\direct_trust_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\direct_trust_storage_tests.cpp')
        )
    },
    @{
        Name = 'target ended-chat storage (I-538)'
        Output = Join-Path $buildDirectory 'direct_ended_storage_tests.exe'
        Arguments = @(
            '-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'),
            '-I', (Join-Path $projectRoot 'tests\host\fixtures\trust_nvs')
        )
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\direct_ended_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\direct_ended_storage_tests.cpp')
        )
    },
    @{
        Name = 'host device-name transaction owner'
        Output = Join-Path $buildDirectory 'companion_device_name_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_device_name_owner_tests.cpp')
        )
    },
    @{
        Name = 'device-name candidate payload parity'
        Output = Join-Path $buildDirectory 'companion_device_name_codec_tests.exe'
        RunArguments = @((Join-Path $projectRoot 'tests\fixtures\companion_device_name_v1.tsv').Replace('\', '/'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_device_name_codec_tests.cpp')
        )
    },
    @{
        Name = 'BLE companion semantic payload codecs'
        Output = Join-Path $buildDirectory 'companion_semantics_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_semantics_tests.cpp')
        )
    },
    @{
        Name = 'device-side companion request coordinator'
        Output = Join-Path $buildDirectory 'companion_request_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_request_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'selected enrollment pending request lifecycle'
        Output = Join-Path $buildDirectory 'selected_enrollment_request_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\selected_enrollment_request_owner_tests.cpp')
        )
    },
    @{
        Name = 'one-connection companion GATT session lifecycle'
        Output = Join-Path $buildDirectory 'companion_gatt_session_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_gatt_session_tests.cpp')
        )
    },
    @{
        Name = 'one-phone companion application authorization'
        Output = Join-Path $buildDirectory 'companion_authorization_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization wire contract'
        Output = Join-Path $buildDirectory 'companion_authorization_wire_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_wire_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization durable persistence and bond binding'
        Output = Join-Path $buildDirectory 'companion_authorization_persistence_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_persistence_tests.cpp')
        )
    },
    @{
        Name = 'two-slot companion authorization protected store'
        Output = Join-Path $buildDirectory 'companion_authorization_protected_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_protected_store.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_protected_store_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization storage transition admission'
        Output = Join-Path $buildDirectory 'companion_authorization_storage_transition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_storage_transition.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_storage_transition_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization storage recovery route'
        Output = Join-Path $buildDirectory 'companion_authorization_storage_recovery_route_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_storage_recovery_route.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_storage_recovery_route_tests.cpp')
        )
    },
    @{
        Name = 'companion protected-key provider admission'
        Output = Join-Path $buildDirectory 'companion_protected_key_provider_admission_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protected_key_provider_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protected_key_provider_admission_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization rollback-floor provider'
        Output = Join-Path $buildDirectory 'companion_authorization_rollback_floor_provider_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_rollback_floor_provider.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_rollback_floor_provider_tests.cpp')
        )
    },
    @{
        Name = 'companion protected-root inventory'
        Output = Join-Path $buildDirectory 'companion_protected_root_inventory_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protected_root_inventory.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protected_root_inventory_tests.cpp')
        )
    },
    @{
        Name = 'companion protected-root inventory reader route'
        Output = Join-Path $buildDirectory 'companion_protected_root_inventory_reader_route_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protected_root_inventory_reader_route.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protected_root_inventory_reader_route_tests.cpp')
        )
    },
    @{
        Name = 'Heltec protected-root key-roster adapter'
        Output = Join-Path $buildDirectory 'companion_protected_root_key_roster_adapter_tests.exe'
        Sources = @(
            '-I',
            (Join-Path $projectRoot 'tests\host\ot081_esp_idf'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_protected_root_key_roster_adapter.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protected_root_key_roster_adapter_tests.cpp')
        )
    },
    @{
        Name = 'companion rollback-floor descriptor viability'
        Output = Join-Path $buildDirectory 'companion_rollback_floor_descriptor_viability_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_rollback_floor_descriptor_viability.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_rollback_floor_descriptor_viability_tests.cpp')
        )
    },
    @{
        Name = 'companion SECURE_VERSION rollback-floor viability'
        Output = Join-Path $buildDirectory 'companion_rollback_floor_secure_version_viability_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_rollback_floor_secure_version_viability.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_rollback_floor_secure_version_viability_tests.cpp')
        )
    },
    @{
        Name = 'Heltec protected-root configuration-security adapter'
        Output = Join-Path $buildDirectory 'companion_protected_root_configuration_security_adapter_tests.exe'
        Sources = @(
            '-I',
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main'),
            '-I',
            (Join-Path $projectRoot 'tests\host\ot082_esp_idf'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_protected_root_configuration_security_adapter.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_protected_root_configuration_security_adapter_tests.cpp')
        )
    },
    @{
        Name = 'companion authorization protected KV slot media'
        Output = Join-Path $buildDirectory 'companion_authorization_protected_kv_media_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_protected_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_protected_kv_media.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_protected_kv_media_tests.cpp')
        )
    },
    @{
        Name = 'Heltec companion authorization NVS backend'
        Output = Join-Path $buildDirectory 'companion_authorization_nvs_backend_tests.exe'
        Sources = @(
            '-I',
            (Join-Path $projectRoot 'tests\host\ot068_esp_idf'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_nvs_backend.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_nvs_backend_tests.cpp')
        )
    },
    @{
        Name = 'Heltec companion authorization NVS context owner'
        Output = Join-Path $buildDirectory 'companion_authorization_nvs_context_tests.exe'
        Sources = @(
            '-I',
            (Join-Path $projectRoot 'tests\host\ot069_esp_idf'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_nvs_backend.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_nvs_context.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_nvs_context_tests.cpp')
        )
    },
    @{
        Name = 'Heltec companion authorization NVS disabled preflight'
        Output = Join-Path $buildDirectory 'companion_authorization_nvs_context_disabled_tests.exe'
        Sources = @(
            '-DOT069_SECURITY_CONFIG_DISABLED=1',
            '-I',
            (Join-Path $projectRoot 'tests\host\ot069_esp_idf'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_nvs_backend.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_nvs_context.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_nvs_context_disabled_tests.cpp')
        )
    },
    @{
        Name = 'private bond GATT authority composition'
        Output = Join-Path $buildDirectory 'companion_gatt_authority_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authority_composition.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_gatt_authority_composition_tests.cpp')
        )
    },
    @{
        Name = 'bounded companion BLE runtime owner'
        Output = Join-Path $buildDirectory 'companion_ble_runtime_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_ble_runtime_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_ble_runtime_owner_tests.cpp')
        )
    },
    @{
        Name = 'fresh companion BLE pairing window'
        Output = Join-Path $buildDirectory 'companion_pairing_window_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\security\test_support\fake_secure_random.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_pairing_window.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_pairing_window_tests.cpp')
        )
    },
    @{
        Name = 'companion physical factory-reset gesture'
        Output = Join-Path $buildDirectory 'companion_factory_reset_gesture_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_factory_reset_gesture.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_factory_reset_gesture_tests.cpp')
        )
    },
    @{
        Name = 'durable device factory-reset executor'
        Output = Join-Path $buildDirectory 'device_factory_reset_executor_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\device_factory_reset_executor.cpp'),
            (Join-Path $projectRoot 'tests\host\device_factory_reset_executor_tests.cpp')
        )
    },
    @{
        Name = 'protected companion factory-reset command authority'
        Output = Join-Path $buildDirectory 'companion_factory_reset_authority_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\device_factory_reset_executor.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_factory_reset_authority.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_factory_reset_authority_tests.cpp')
        )
    },
    @{
        Name = 'Pairing storage key slots (I-058)'
        Output = Join-Path $buildDirectory 'pairing_storage_key_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\pairing_storage_key_tests.cpp')
        )
    },
    @{
        Name = 'Pairing slot RAM cache (I-066)'
        Output = Join-Path $buildDirectory 'pairing_slot_cache_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\pairing_slot_cache_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 startup display state owner'
        Output = Join-Path $buildDirectory 'heltec_startup_display_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_startup_display.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_startup_display_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 battery conversion'
        Output = Join-Path $buildDirectory 'heltec_v4_battery_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\heltec_v4_battery_tests.cpp')
        )
    },
    @{
        Name = 'MeshTrail Repeater screens, paging and GPS clock'
        Output = Join-Path $buildDirectory 'repeater_screens_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'tests\host\repeater_screens_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 GNSS satellite observer'
        Output = Join-Path $buildDirectory 'heltec_v4_gnss_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_gnss.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_gnss_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 request-time GNSS snapshot bridge'
        Output = Join-Path $buildDirectory 'heltec_v4_gnss_snapshot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_gnss.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_gnss_snapshot_tests.cpp')
        )
    },
    @{
        Name = 'restricted companion GATT authorization lifecycle'
        Output = Join-Path $buildDirectory 'companion_gatt_authorization_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_gatt_authorization_tests.cpp')
        )
    },
    @{
        Name = 'real-callback companion GATT authorization adapter'
        Output = Join-Path $buildDirectory 'companion_gatt_authorization_adapter_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization_adapter.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_gatt_authorization_adapter_tests.cpp')
        )
    },
    @{
        Name = 'V1 durable bond owner and protected GATT admission'
        Output = Join-Path $buildDirectory 'companion_v1_bond_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_v1_bond_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_v1_bond_owner_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 protected-storage read-only probe'
        Output = Join-Path $buildDirectory 'companion_authorization_storage_probe_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_authorization_storage_probe_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4 bench companion coordinator boot self-check'
        Output = Join-Path $buildDirectory 'heltec_v4_bench_companion_self_check_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_protocol.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_semantics.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_request_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_session.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_gatt_authorization_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_authorization_persistence.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_ble_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_boot_self_check.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\companion_authorization_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_bench_companion_self_check_tests.cpp')
        )
    },
    @{
        Name = 'protected packet budget'
        Output = Join-Path $buildDirectory 'protected_packet_budget_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\protected_packet_budget.cpp'),
            (Join-Path $projectRoot 'tests\host\protected_packet_budget_tests.cpp')
        )
    },
    @{
        Name = 'packet transport integration'
        Output = Join-Path $buildDirectory 'packet_transport_integration_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\packet_transport_integration_tests.cpp')
        )
    },
    @{
        Name = 'identity model'
        Output = Join-Path $buildDirectory 'identity_model_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\identity_model.cpp'),
            (Join-Path $projectRoot 'tests\host\identity_model_tests.cpp')
        )
    },
    @{
        Name = 'group access lifecycle'
        Output = Join-Path $buildDirectory 'group_access_controller_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_access_controller.cpp'),
            (Join-Path $projectRoot 'tests\host\group_access_controller_tests.cpp')
        )
    },
    @{
        Name = 'group roster record and acceptance (V1 pairwise groups, step 1)'
        Output = Join-Path $buildDirectory 'group_roster_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'tests\host\group_roster_tests.cpp')
        )
    },
    @{
        Name = 'group pair authority, binding and epochs (V1 pairwise groups, step 2)'
        Output = Join-Path $buildDirectory 'group_pair_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'tests\host\group_pair_tests.cpp')
        )
    },
    @{
        Name = 'QR group invitation contract (D-163 host-only)'
        Output = Join-Path $buildDirectory 'group_qr_invite_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_qr_invite_tests.cpp')
        )
    },
    @{
        Name = 'V1 protected location frame'
        Output = Join-Path $buildDirectory 'v1_location_frame_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'tests\host\v1_location_frame_tests.cpp')
        )
    },
    @{
        Name = 'V1 protected companion location owner'
        Output = Join-Path $buildDirectory 'companion_location_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_location_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_sharing.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_stays_on.cpp'),
            (Join-Path $projectRoot 'tests\host\companion_location_owner_tests.cpp')
        )
    },
    @{
        Name = 'V1 foreground location lease, consent and dispatch'
        Output = Join-Path $buildDirectory 'v1_location_sharing_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_sharing.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\v1_location_stays_on.cpp'),
            (Join-Path $projectRoot 'tests\host\v1_location_sharing_tests.cpp')
        )
    },
    @{
        Name = 'group frame, receiving and delivery state (V1 pairwise groups, step 3a)'
        Output = Join-Path $buildDirectory 'group_frame_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_inbox.cpp'),
            (Join-Path $projectRoot 'tests\host\group_frame_tests.cpp')
        )
    },
    @{
        Name = 'durable group message numbers (V1 pairwise groups, step 3b)'
        Output = Join-Path $buildDirectory 'group_message_number_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_message_numbers.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_message_number_tests.cpp')
        )
    },
    @{
        Name = 'durable QR receipts and invite consumption (F8 step 2b)'
        Output = Join-Path $buildDirectory 'group_qr_receipts_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_qr_receipts_tests.cpp')
        )
    },
    @{
        Name = 'QR-joined pair keys on the board (F8 step 2d-3, D-179)'
        Output = Join-Path $buildDirectory 'group_qr_pair_keys_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_pair_keys.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_qr_pair_keys_tests.cpp')
        )
    },
    @{
        Name = 'combined board storage budget (D-163)'
        Output = Join-Path $buildDirectory 'board_storage_budget_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\board_storage_budget_tests.cpp')
        )
    },
    @{
        Name = 'indexed group pair storage (V1 pairwise groups, step 3b)'
        Output = Join-Path $buildDirectory 'group_pair_index_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'tests\host\group_pair_index_tests.cpp')
        )
    },
    @{
        Name = 'kept received group texts (D-377 part 1, I-465)'
        Output = Join-Path $buildDirectory 'group_kept_inbox_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_kept_inbox.cpp'),
            (Join-Path $projectRoot 'tests\host\group_kept_inbox_tests.cpp')
        )
    },
    @{
        Name = 'kept sent group texts (D-377 part 2)'
        Output = Join-Path $buildDirectory 'group_kept_outbox_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_kept_outbox.cpp'),
            (Join-Path $projectRoot 'tests\host\group_kept_outbox_tests.cpp')
        )
    },
    @{
        Name = 'direct message storage areas (OT-0712)'
        Output = Join-Path $buildDirectory 'server_direct_areas_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\server_direct_areas.cpp'),
            (Join-Path $projectRoot 'tests\host\server_direct_areas_tests.cpp')
        )
    },
    @{
        Name = 'direct message kinds and kept records (OT-0713)'
        Output = Join-Path $buildDirectory 'server_direct_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\server_direct_areas.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\server_direct_wire.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\server_direct_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'tests\host\server_direct_store_tests.cpp')
        )
    },
    @{
        Name = 'gateway link dev-0: JSON, WebSocket framing and outbox (D-374, D-385)'
        Output = Join-Path $buildDirectory 'gateway_link_dev0_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_link_dev0.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_link_dev0_tests.cpp')
        )
    },
    @{
        Name = 'secure gateway link: what a link may carry, the key and the waits (D-465)'
        Output = Join-Path $buildDirectory 'gateway_secure_link_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_link_dev0.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_secure_link_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands dev-1: decoding, results, repeats and events (D-374)'
        Output = Join-Path $buildDirectory 'gateway_commands_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_link_dev0.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_commands_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands dev-1: decoding, results, repeats and events (D-374), with direct messages'
        Output = Join-Path $buildDirectory 'gateway_commands_direct_tests.exe'
        Arguments = @('-DOPENTRAIL_SERVER_DIRECT=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_link_dev0.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_commands_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands dev-1: decoding, results, repeats and events (D-374), with groups nearby'
        Output = Join-Path $buildDirectory 'gateway_commands_nearby_tests.exe'
        Arguments = @('-DOPENTRAIL_GROUPS_NEARBY=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_link_dev0.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_commands_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands on the durable group owner (D-374)'
        Output = Join-Path $buildDirectory 'gateway_group_port_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_group_port.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_join_claims.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_confirmation_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_group_port_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands on the durable group owner (D-374), with direct messages'
        Output = Join-Path $buildDirectory 'gateway_group_port_direct_tests.exe'
        Arguments = @('-DOPENTRAIL_SERVER_DIRECT=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_server_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_group_port.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_join_claims.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_confirmation_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_group_port_tests.cpp')
        )
    },
    @{
        Name = 'gateway link commands on the durable group owner (D-374), with groups nearby'
        Output = Join-Path $buildDirectory 'gateway_group_port_nearby_tests.exe'
        Arguments = @('-DOPENTRAIL_GROUPS_NEARBY=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_nearby_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_commands.cpp'),
            (Join-Path $projectRoot 'firmware\components\gateway\src\gateway_group_port.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_group_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_device_name_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_qr_invite.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_join_claims.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_qr_receipts.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_configuration_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_direct_configuration.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_public_profile_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\companion\src\companion_confirmation_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\gateway_group_port_tests.cpp')
        )
    },
    @{
        Name = 'durable group receive window (V1 pairwise groups, step 3b)'
        Output = Join-Path $buildDirectory 'group_receive_state_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_inbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_receive_state.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_receive_state_tests.cpp')
        )
    },
    @{
        Name = 'durable group roster and roster-first transition (V1 pairwise groups, step 3c)'
        Output = Join-Path $buildDirectory 'durable_group_roster_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\durable_group_roster_tests.cpp')
        )
    },
    @{
        Name = 'durable group pair records and lanes (V1 pairwise groups, step 3c)'
        Output = Join-Path $buildDirectory 'group_pair_records_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\identity\src\group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\group_pair.cpp'),
            (Join-Path $projectRoot 'firmware\components\identity\src\durable_group_roster.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_index.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\group_pair_records.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\outbound_counter_lease_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_pair_records_tests.cpp')
        )
    },
    @{
        Name = 'durable group board receipt ACK (V1 pairwise groups, D-120)'
        Output = Join-Path $buildDirectory 'group_ack_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_ack.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_receive_state.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_inbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\group_frame.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\group_ack_tests.cpp')
        )
    },
    @{
        Name = 'product LoRa driver (V1 F5, R1 review F2 to F5)'
        Output = Join-Path $buildDirectory 'heltec_v4_lora_driver_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'tests\host\heltec_v4_lora_stubs'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_lora.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_lora_driver_tests.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp')
        )
    },
    @{
        Name = 'signed USB update session and trial boot (A11 step 3)'
        Output = Join-Path $buildDirectory 'usb_update_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\usb_update.cpp'),
            (Join-Path $projectRoot 'tests\host\usb_update_tests.cpp')
        )
    },
    @{
        Name = 'product LoRa driver, Heltec V4.3 build (D-371: KCT8103L front end, -5 dBm cap, board check)'
        Output = Join-Path $buildDirectory 'heltec_v43_lora_driver_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'tests\host\heltec_v4_lora_stubs'), '-DOPENTRAIL_BOARD_HELTEC_V43=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_lora.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_lora_driver_tests.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp')
        )
    },
    @{
        Name = 'product LoRa driver, ThinkNode G3 build (D-396: G3 pins, RF switch, memory check)'
        Output = Join-Path $buildDirectory 'thinknode_g3_lora_driver_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'tests\host\heltec_v4_lora_stubs'), '-DOPENTRAIL_BOARD_THINKNODE_G3=1')
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_lora.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_v4_lora_driver_tests.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp')
        )
    },
    @{
        Name = 'radio SPI bounce copy, no per-transfer allocation (I-347)'
        Output = Join-Path $buildDirectory 'spi_bounce_transfer_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\radio_hal'))
        Sources = @(
            (Join-Path $projectRoot 'tests\host\spi_bounce_transfer_tests.cpp')
        )
    },
    @{
        Name = 'bench LoRa link test beacon (V1 F5, step R1)'
        Output = Join-Path $buildDirectory 'lora_link_test_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\lora_link_test_tests.cpp')
        )
    },
    @{
        Name = 'LoRa first-pairing frame (V1 F5, step R2a)'
        Output = Join-Path $buildDirectory 'pairing_frame_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\pairing_frame_tests.cpp')
        )
    },
    @{
        Name = 'LoRa first-pairing coordinator (V1 F5, step R2a)'
        Output = Join-Path $buildDirectory 'pairing_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\pairing_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'delivery controller'
        Output = Join-Path $buildDirectory 'delivery_controller_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'tests\host\delivery_controller_tests.cpp')
        )
    },
    @{
        Name = 'duplicate window'
        Output = Join-Path $buildDirectory 'duplicate_window_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'tests\host\duplicate_window_tests.cpp')
        )
    },
    @{
        Name = 'duplicate checkpoint codec'
        Output = Join-Path $buildDirectory 'duplicate_checkpoint_codec_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\duplicate_checkpoint_codec_tests.cpp')
        )
    },
    @{
        Name = 'duplicate checkpoint store'
        Output = Join-Path $buildDirectory 'duplicate_checkpoint_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'tests\host\duplicate_checkpoint_store_tests.cpp')
        )
    },
    @{
        Name = 'duplicate checkpoint key/value storage adapter'
        Output = Join-Path $buildDirectory 'duplicate_checkpoint_kv_storage_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_kv_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\duplicate_checkpoint_kv_storage_tests.cpp')
        )
    },
    @{
        Name = 'delivery integration'
        Output = Join-Path $buildDirectory 'delivery_integration_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'tests\host\delivery_integration_tests.cpp')
        )
    },
    @{
        Name = 'controlled forwarding'
        Output = Join-Path $buildDirectory 'forwarding_controller_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\forwarding_controller.cpp'),
            (Join-Path $projectRoot 'tests\host\forwarding_controller_tests.cpp')
        )
    },
    @{
        Name = 'immutable single repeater'
        Output = Join-Path $buildDirectory 'single_repeater_forwarder_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'tests\host\single_repeater_forwarder_tests.cpp')
        )
    },
    @{
        Name = 'reboot-safe repeater replay'
        Output = Join-Path $buildDirectory 'single_repeater_replay_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\single_repeater_replay_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'repeater lifecycle supervision'
        Output = Join-Path $buildDirectory 'repeater_lifecycle_controller_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_lifecycle_controller.cpp'),
            (Join-Path $projectRoot 'tests\host\repeater_lifecycle_controller_tests.cpp')
        )
    },
    @{
        Name = 'repeater dispatch budgets'
        Output = Join-Path $buildDirectory 'repeater_dispatch_controller_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_lifecycle_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_dispatch_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'tests\host\repeater_dispatch_controller_tests.cpp')
        )
    },
    @{
        Name = 'repeater host driver contract'
        Output = Join-Path $buildDirectory 'repeater_driver_contract_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_lifecycle_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_dispatch_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'tests\host\repeater_driver_contract_tests.cpp')
        )
    },
    @{
        Name = 'P1-Pro SX1262 adapter'
        Output = Join-Path $buildDirectory 'p1pro_sx1262_radio_port_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_lifecycle_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_dispatch_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\targets\sensecap_solar_p1_pro_smoke\src\p1pro_sx1262_radio_port.cpp'),
            (Join-Path $projectRoot 'tests\host\p1pro_sx1262_radio_port_tests.cpp')
        )
    },
    @{
        Name = 'P1-Pro actual Arduino backend'
        Output = Join-Path $buildDirectory 'p1pro_sx1262_backend_tests.exe'
        Arguments = @('-DARDUINO', '-I', (Join-Path $projectRoot 'tests\host\support\p1pro_sx1262'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_window.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\duplicate_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_forwarder.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\single_repeater_replay_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_lifecycle_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\repeater_dispatch_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\targets\sensecap_solar_p1_pro_smoke\src\p1pro_sx1262_radio_port.cpp'),
            (Join-Path $projectRoot 'tests\host\p1pro_sx1262_backend_tests.cpp')
        )
    },
    @{
        Name = 'Wio Tracker L1 radio-off board'
        Output = Join-Path $buildDirectory 'wio_l1_board_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\wio_l1_board_tests.cpp')
        )
    },
    @{
        Name = 'Wio Tracker L1 internal-flash storage'
        Output = Join-Path $buildDirectory 'wio_l1_storage_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\wio_tracker_l1_radio_off\src\wio_l1_flash_journal.cpp'),
            (Join-Path $projectRoot 'firmware\targets\wio_tracker_l1_radio_off\src\wio_l1_journal_kv.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\persistent_storage_kv.cpp'),
            (Join-Path $projectRoot 'tests\host\wio_l1_storage_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4.3 radio-off board'
        Output = Join-Path $buildDirectory 'heltec_v43_board_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\heltec_v43_board_tests.cpp')
        )
    },
    @{
        Name = 'Heltec V4.3 radio-on board layer'
        Output = Join-Path $buildDirectory 'heltec_v43_radio_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\heltec_v43_radio_tests.cpp')
        )
    },
    @{
        Name = 'priority queue'
        Output = Join-Path $buildDirectory 'priority_queue_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'tests\host\priority_queue_tests.cpp')
        )
    },
    @{
        Name = 'priority delivery integration'
        Output = Join-Path $buildDirectory 'priority_delivery_integration_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'tests\host\priority_delivery_integration_tests.cpp')
        )
    },
    @{
        Name = 'bounded console writer host evaluation'
        Output = Join-Path $buildDirectory 'bounded_console_writer_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\bounded_console_writer_tests.cpp')
        )
    },
    @{
        Name = 'USB FIFO console transport'
        Output = Join-Path $buildDirectory 'usb_fifo_console_transport_tests.exe'
        Sources = @((Join-Path $projectRoot 'tests\host\usb_fifo_console_transport_tests.cpp'))
    },
    @{
        Name = 'bounded receipt formatter'
        Output = Join-Path $buildDirectory 'bounded_receipt_formatter_tests.exe'
        Sources = @((Join-Path $projectRoot 'tests\host\bounded_receipt_formatter_tests.cpp'))
    },
    @{
        Name = 'diagnostics logger'
        Output = Join-Path $buildDirectory 'logger_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\logger.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\test_support\memory_log_sink.cpp'),
            (Join-Path $projectRoot 'tests\host\logger_tests.cpp')
        )
    },
    @{
        Name = 'GPS/location abstraction'
        Output = Join-Path $buildDirectory 'location_tracker_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'tests\host\location_tracker_tests.cpp')
        )
    },
    @{
        Name = 'position payload codec'
        Output = Join-Path $buildDirectory 'position_codec_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'tests\host\position_codec_tests.cpp')
        )
    },
    @{
        Name = 'bounded position broadcast scheduler'
        Output = Join-Path $buildDirectory 'position_broadcast_scheduler_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'tests\host\position_broadcast_scheduler_tests.cpp')
        )
    },
    @{
        Name = 'opt-in breadcrumb archive session'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_transport.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_tests.cpp')
        )
    },
    @{
        Name = 'bounded breadcrumb archive outbox'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_outbox_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_outbox_tests.cpp')
        )
    },
    @{
        Name = 'checked-time breadcrumb archive retry coordinator'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_retry_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_retry_tests.cpp')
        )
    },
    @{
        Name = 'privacy-safe breadcrumb archive presentation'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_presentation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_presentation_tests.cpp')
        )
    },
    @{
        Name = 'single-read breadcrumb archive snapshot presentation'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_snapshot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_snapshot_tests.cpp')
        )
    },
    @{
        Name = 'single-owner breadcrumb archive UI coordinator'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_ui_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_ui_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_ui_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'serialized breadcrumb archive snapshot adapter'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_snapshot_adapter_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_ui_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_snapshot_adapter_tests.cpp')
        )
    },
    @{
        Name = 'serialized breadcrumb archive runtime owner'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_runtime_owner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_runtime_owner_tests.cpp')
        )
    },
    @{
        Name = 'revision-bound local breadcrumb archive consent'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_consent_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_consent.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_consent_tests.cpp')
        )
    },
    @{
        Name = 'complete local breadcrumb archive workflow coordinator'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_workflow_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_consent.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_workflow_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'durable breadcrumb archive workflow bootstrap'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_workflow_bootstrap_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_consent.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_bootstrap.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\breadcrumb_archive_session_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_workflow_bootstrap_tests.cpp')
        )
    },
    @{
        Name = 'exact-revision breadcrumb archive navigation handoff'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_navigation_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_consent.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_bootstrap.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_navigation_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\breadcrumb_archive_session_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_navigation_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'optional breadcrumb archive parent page'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_parent_page_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_outbox.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\breadcrumb_archive_retry.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_breadcrumb_archive_remote.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_snapshot_adapter.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_runtime_owner.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_consent.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_workflow_bootstrap.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_navigation_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\breadcrumb_archive_parent_page_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\breadcrumb_archive_session_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_parent_page_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'local position sharing privacy control'
        Output = Join-Path $buildDirectory 'position_sharing_control_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\position_sharing_control_tests.cpp')
        )
    },
    @{
        Name = 'experimental position packet priority admission'
        Output = Join-Path $buildDirectory 'position_packet_admission_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_packet_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\position_packet_admission_tests.cpp')
        )
    },
    @{
        Name = 'loss-aware priority to delivery handoff'
        Output = Join-Path $buildDirectory 'priority_delivery_handoff_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_packet_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'tests\host\priority_delivery_handoff_tests.cpp')
        )
    },
    @{
        Name = 'checked-time outbound service coordination'
        Output = Join-Path $buildDirectory 'outbound_service_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_packet_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_service_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\outbound_service_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'fail-visible outbound position safety'
        Output = Join-Path $buildDirectory 'outbound_position_safety_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_service_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_position_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\outbound_position_safety_tests.cpp')
        )
    },
    @{
        Name = 'checked-time outbound position commands'
        Output = Join-Path $buildDirectory 'outbound_position_command_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_service_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_position_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\outbound_position_command_tests.cpp')
        )
    },
    @{
        Name = 'single-owner position sharing UI coordination'
        Output = Join-Path $buildDirectory 'position_sharing_ui_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_service_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_position_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_ui_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\position_sharing_ui_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'position sharing UI state observation'
        Output = Join-Path $buildDirectory 'position_sharing_ui_observation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\delivery_controller.cpp'),
            (Join-Path $projectRoot 'firmware\components\delivery\src\priority_queue.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_broadcast_scheduler.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_position_broadcast_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\priority_delivery_handoff.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_service_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\outbound_position_control.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\position_sharing_ui_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\position_sharing_ui_observation_tests.cpp')
        )
    },
    @{
        Name = 'position packet integration'
        Output = Join-Path $buildDirectory 'position_packet_integration_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\test_support\fake_radio_transport.cpp'),
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\location_tracker.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\src\position_codec.cpp'),
            (Join-Path $projectRoot 'firmware\components\location\test_support\fake_gps_provider.cpp'),
            (Join-Path $projectRoot 'tests\host\position_packet_integration_tests.cpp')
        )
    },
    @{
        Name = 'MeshTrail radio profiles'
        Output = Join-Path $buildDirectory 'radio_profile_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\radio_profile_tests.cpp')
        )
    },
    @{
        Name = 'MeshTrail region radio plans (I-155)'
        Output = Join-Path $buildDirectory 'region_radio_plan_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\region_radio_plan_tests.cpp')
        )
    },
    @{
        Name = 'MeshTrail hopping ledger and radio ordering'
        Output = Join-Path $buildDirectory 'hopping_tx_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\hopping_tx.cpp'),
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'tests\host\hopping_tx_tests.cpp')
        )
    },
    @{
        Name = 'LoRa airtime'
        Output = Join-Path $buildDirectory 'lora_airtime_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'tests\host\lora_airtime_tests.cpp')
        )
    },
    @{
        Name = 'waits before the air by priority, several boards on one channel (I-633)'
        Output = Join-Path $buildDirectory 'air_access_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'tests\host\air_access_tests.cpp')
        )
    },
    @{
        Name = 'group load model'
        Output = Join-Path $buildDirectory 'group_load_model_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\components\simulation\src\group_load_model.cpp'),
            (Join-Path $projectRoot 'tests\host\group_load_model_tests.cpp')
        )
    },
    @{
        Name = 'persistent configuration'
        Output = Join-Path $buildDirectory 'configuration_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\configuration_store_tests.cpp')
        )
    },
    @{
        Name = 'persistent key/value storage adapter'
        Output = Join-Path $buildDirectory 'persistent_storage_kv_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\configuration_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\persistent_storage_kv.cpp'),
            (Join-Path $projectRoot 'tests\host\persistent_storage_kv_tests.cpp')
        )
    },
    @{
        Name = 'outbound counter key/value composition'
        Output = Join-Path $buildDirectory 'outbound_counter_kv_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\outbound_counter_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\persistent_storage_kv.cpp'),
            (Join-Path $projectRoot 'tests\host\outbound_counter_kv_composition_tests.cpp')
        )
    },
    @{
        Name = 'breadcrumb archive session lease key/value composition'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_session_lease_kv_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\breadcrumb_archive_session_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\persistent_storage_kv.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_session_lease_kv_composition_tests.cpp')
        )
    },
    @{
        Name = 'ACK session key/value composition'
        Output = Join-Path $buildDirectory 'ack_responder_session_kv_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\ack_responder_session_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\persistent_storage_kv.cpp'),
            (Join-Path $projectRoot 'tests\host\ack_responder_session_kv_composition_tests.cpp')
        )
    },
    @{
        Name = 'critical alert acknowledgement codec'
        Output = Join-Path $buildDirectory 'critical_alert_ack_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack.cpp'),
            (Join-Path $projectRoot 'tests\host\critical_alert_ack_tests.cpp')
        )
    },
    @{
        Name = 'critical alert ACK responder'
        Output = Join-Path $buildDirectory 'critical_alert_ack_responder_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack_responder.cpp'),
            (Join-Path $projectRoot 'tests\host\critical_alert_ack_responder_tests.cpp')
        )
    },
    @{
        Name = 'ACK responder session store'
        Output = Join-Path $buildDirectory 'ack_responder_session_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack_responder.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\src\ack_responder_session_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\ack_responder_session_store_tests.cpp')
        )
    },
    @{
        Name = 'outbound counter lease store'
        Output = Join-Path $buildDirectory 'outbound_counter_lease_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\outbound_counter_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\outbound_counter_lease_store_tests.cpp')
        )
    },
    @{
        Name = 'breadcrumb archive session lease store'
        Output = Join-Path $buildDirectory 'breadcrumb_archive_session_lease_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\persistence\src\breadcrumb_archive_session_lease_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\persistence\test_support\memory_persistent_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\breadcrumb_archive_session_lease_store_tests.cpp')
        )
    },
    @{
        Name = 'protected reassembly'
        Output = Join-Path $buildDirectory 'protected_reassembly_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\protocol\src\protected_reassembly.cpp'),
            (Join-Path $projectRoot 'tests\host\protected_reassembly_tests.cpp')
        )
    },
    @{
        Name = 'AEAD nonce composition'
        Output = Join-Path $buildDirectory 'aead_nonce_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\security\src\aead_nonce.cpp'),
            (Join-Path $projectRoot 'tests\host\aead_nonce_tests.cpp')
        )
    },
    @{
        Name = 'traffic-key derivation context'
        Output = Join-Path $buildDirectory 'traffic_key_context_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\security\src\traffic_key_context.cpp'),
            (Join-Path $projectRoot 'tests\host\traffic_key_context_tests.cpp')
        )
    },
    @{
        Name = 'secure randomness boundary'
        Output = Join-Path $buildDirectory 'secure_random_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\security\test_support\fake_secure_random.cpp'),
            (Join-Path $projectRoot 'tests\host\secure_random_tests.cpp')
        )
    },
    @{
        Name = 'OLED trusted-context time admission owner'
        Output = Join-Path $buildDirectory 'oled_time_admission_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_time_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\oled_time_admission_tests.cpp')
        )
    },
    @{
        Name = 'OLED phone-synchronized clock presentation'
        Output = Join-Path $buildDirectory 'oled_clock_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'tests\host\oled_clock_tests.cpp')
        )
    },
    @{
        Name = 'Heltec OLED actual panel port with host I/O fixtures'
        Output = Join-Path $buildDirectory 'heltec_oled_port_tests.exe'
        Arguments = @('-I', (Join-Path $projectRoot 'tests\host\fixtures\heltec_oled'))
        Sources = @(
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_v4_oled.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_startup_display.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_oled_port_tests.cpp')
        )
    },
    @{
        Name = 'Heltec OLED target presentation mapping'
        Output = Join-Path $buildDirectory 'heltec_oled_presentation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\targets\heltec_v4_bench\main\heltec_oled_presentation.cpp'),
            (Join-Path $projectRoot 'tests\host\heltec_oled_presentation_tests.cpp')
        )
    },
    @{
        Name = 'air frame families and versions (D-353, newer partners ignored and counted)'
        Output = Join-Path $buildDirectory 'air_frame_version_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'tests\host\air_frame_version_tests.cpp')
        )
    },
    @{
        Name = 'OLED fixed-frame presentation and priority'
        Output = Join-Path $buildDirectory 'oled_presentation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\time\src\oled_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\oled_presentation.cpp'),
            (Join-Path $projectRoot 'tests\host\oled_presentation_tests.cpp')
        )
    },
    @{
        Name = 'monotonic clock boundary'
        Output = Join-Path $buildDirectory 'monotonic_clock_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\time\src\monotonic_clock.cpp'),
            (Join-Path $projectRoot 'firmware\components\time\test_support\fake_monotonic_counter_source.cpp'),
            (Join-Path $projectRoot 'tests\host\monotonic_clock_tests.cpp')
        )
    },
    @{
        Name = 'power state boundary'
        Output = Join-Path $buildDirectory 'power_state_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\power\src\power_state.cpp'),
            (Join-Path $projectRoot 'firmware\components\power\test_support\fake_power_status_source.cpp'),
            (Join-Path $projectRoot 'tests\host\power_state_tests.cpp')
        )
    },
    @{
        Name = 'local display and input boundary'
        Output = Join-Path $buildDirectory 'local_interface_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\local_interface_tests.cpp')
        )
    },
    @{
        Name = 'compact 128-column status footer'
        Output = Join-Path $buildDirectory 'compact_status_footer_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'tests\host\compact_status_footer_tests.cpp')
        )
    },
    @{
        Name = 'compact status footer canonical adapters'
        Output = Join-Path $buildDirectory 'compact_status_footer_adapters_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\compact_status_footer.cpp'),
            (Join-Path $projectRoot 'tests\host_support\compact_status_footer_adapters.cpp'),
            (Join-Path $projectRoot 'tests\host\compact_status_footer_adapters_tests.cpp')
        )
    },
    @{
        Name = 'revision-safe generic quick-status menu'
        Output = Join-Path $buildDirectory 'quick_status_menu_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\quick_status_menu_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\quick_status_menu_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'bounded portable UI shell and logical render plan'
        Output = Join-Path $buildDirectory 'portable_ui_shell_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\portable_ui_render_plan.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\update_recovery_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\portable_ui_shell.cpp'),
            (Join-Path $projectRoot 'tests\host\portable_ui_shell_tests.cpp')
        )
    },
    @{
        Name = 'quick-status parent page and restored selection handoff'
        Output = Join-Path $buildDirectory 'quick_status_parent_page_coordinator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\quick_status_menu_coordinator.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\quick_status_parent_page_coordinator.cpp'),
            (Join-Path $projectRoot 'tests\host\quick_status_parent_page_coordinator_tests.cpp')
        )
    },
    @{
        Name = 'map activation guard'
        Output = Join-Path $buildDirectory 'map_activation_guard_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'tests\host\map_activation_guard_tests.cpp')
        )
    },
    @{
        Name = 'map selector checkpoint'
        Output = Join-Path $buildDirectory 'map_selector_checkpoint_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_checkpoint_tests.cpp')
        )
    },
    @{
        Name = 'recoverable map selector store'
        Output = Join-Path $buildDirectory 'map_selector_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_store_tests.cpp')
        )
    },
    @{
        Name = 'map selector key-value storage adapter'
        Output = Join-Path $buildDirectory 'map_selector_kv_storage_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_kv_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_kv_storage_tests.cpp')
        )
    },
    @{
        Name = 'map selector boot coordinator'
        Output = Join-Path $buildDirectory 'map_selector_boot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_boot.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_boot_tests.cpp')
        )
    },
    @{
        Name = 'map selector transition coordinator'
        Output = Join-Path $buildDirectory 'map_selector_transition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_transition.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_transition_tests.cpp')
        )
    },
    @{
        Name = 'map selector candidate coordinator'
        Output = Join-Path $buildDirectory 'map_selector_candidate_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_candidate.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_candidate_tests.cpp')
        )
    },
    @{
        Name = 'map selector first baseline coordinator'
        Output = Join-Path $buildDirectory 'map_selector_baseline_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_baseline.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_baseline_tests.cpp')
        )
    },
    @{
        Name = 'map selector reseed service authorization'
        Output = Join-Path $buildDirectory 'map_selector_reseed_authorization_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reseed_authorization.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_reseed_authorization_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted-generation boundary'
        Output = Join-Path $buildDirectory 'map_selector_trusted_generation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_generation_tests.cpp')
        )
    },
    @{
        Name = 'map selector reset and replacement policy'
        Output = Join-Path $buildDirectory 'map_selector_reset_policy_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reset_policy.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_reset_policy_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected-domain authorization'
        Output = Join-Path $buildDirectory 'map_selector_domain_authorization_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reset_policy.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_authorization.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_authorization_tests.cpp')
        )
    },
    @{
        Name = 'map selector trust-domain lifecycle record'
        Output = Join-Path $buildDirectory 'map_selector_domain_record_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_record_tests.cpp')
        )
    },
    @{
        Name = 'recoverable map selector trust-domain store'
        Output = Join-Path $buildDirectory 'map_selector_domain_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_store_tests.cpp')
        )
    },
    @{
        Name = 'map selector domain key/value storage adapter'
        Output = Join-Path $buildDirectory 'map_selector_domain_kv_storage_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_kv_storage.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_kv_storage_tests.cpp')
        )
    },
    @{
        Name = 'authorized map selector trust-domain provisioner'
        Output = Join-Path $buildDirectory 'map_selector_domain_provisioner_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reset_policy.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_provisioner.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_provisioner_tests.cpp')
        )
    },
    @{
        Name = 'recoverable map selector trust-domain activation'
        Output = Join-Path $buildDirectory 'map_selector_domain_activation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_activation.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_activation_tests.cpp')
        )
    },
    @{
        Name = 'read-only active map selector trust-domain boot'
        Output = Join-Path $buildDirectory 'map_selector_domain_boot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_boot.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_boot_tests.cpp')
        )
    },
    @{
        Name = 'domain-aware map selector candidate entry'
        Output = Join-Path $buildDirectory 'map_selector_domain_candidate_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_candidate.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_candidate.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_candidate_tests.cpp')
        )
    },
    @{
        Name = 'restart-safe domain-aware map selector trial boot'
        Output = Join-Path $buildDirectory 'map_selector_domain_trial_boot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_boot.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_trial_boot.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_trial_boot_tests.cpp')
        )
    },
    @{
        Name = 'domain-aware map selector runtime transitions'
        Output = Join-Path $buildDirectory 'map_selector_domain_transition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_boot.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_transition.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_record.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_trial_boot.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_domain_transition.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_domain_transition_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted boot coordinator'
        Output = Join-Path $buildDirectory 'map_selector_trusted_boot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_boot.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_boot.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_boot_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted baseline coordinator'
        Output = Join-Path $buildDirectory 'map_selector_trusted_baseline_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_baseline.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_baseline.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_baseline_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted candidate coordinator'
        Output = Join-Path $buildDirectory 'map_selector_trusted_candidate_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_candidate.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_candidate.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_candidate_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted transition coordinator'
        Output = Join-Path $buildDirectory 'map_selector_trusted_transition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_transition.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_transition.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_transition_tests.cpp')
        )
    },
    @{
        Name = 'authorized map selector reseed coordinator'
        Output = Join-Path $buildDirectory 'map_selector_reseed_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reseed_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reseed.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_reseed_tests.cpp')
        )
    },
    @{
        Name = 'map selector protected trusted reseed coordinator'
        Output = Join-Path $buildDirectory 'map_selector_trusted_reseed_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\maps\src\map_activation_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reseed_authorization.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_reseed.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_generation.cpp'),
            (Join-Path $projectRoot 'firmware\components\maps\src\map_selector_trusted_reseed.cpp'),
            (Join-Path $projectRoot 'tests\host\map_selector_trusted_reseed_tests.cpp')
        )
    },
    @{
        Name = 'update boot guard'
        Output = Join-Path $buildDirectory 'update_boot_guard_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'tests\host\update_boot_guard_tests.cpp')
        )
    },
    @{
        Name = 'firmware-install board preflight'
        Output = Join-Path $buildDirectory 'firmware_install_preflight_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\firmware_install_preflight.cpp'),
            (Join-Path $projectRoot 'tests\host\firmware_install_preflight_tests.cpp')
        )
    },
    @{
        Name = 'firmware-bundle admission'
        Output = Join-Path $buildDirectory 'firmware_bundle_admission_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\firmware_bundle_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\firmware_bundle_admission_tests.cpp')
        )
    },
    @{
        Name = 'firmware-write admission composition'
        Output = Join-Path $buildDirectory 'firmware_write_admission_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\firmware_install_preflight.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\firmware_bundle_admission.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\firmware_write_admission.cpp'),
            (Join-Path $projectRoot 'tests\host\firmware_write_admission_tests.cpp')
        )
    },
    @{
        Name = 'update state checkpoint'
        Output = Join-Path $buildDirectory 'update_checkpoint_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'tests\host\update_checkpoint_tests.cpp')
        )
    },
    @{
        Name = 'recoverable update checkpoint store'
        Output = Join-Path $buildDirectory 'update_checkpoint_store_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'tests\host\update_checkpoint_store_tests.cpp')
        )
    },
    @{
        Name = 'update checkpoint key/value storage adapter'
        Output = Join-Path $buildDirectory 'update_checkpoint_kv_storage_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_kv_storage.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'tests\host\update_checkpoint_kv_storage_tests.cpp')
        )
    },
    @{
        Name = 'typed update recovery boot coordinator'
        Output = Join-Path $buildDirectory 'update_recovery_boot_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_boot.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_boot_tests.cpp')
        )
    },
    @{
        Name = 'verified update recovery save coordinator'
        Output = Join-Path $buildDirectory 'update_recovery_save_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_save.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_save_tests.cpp')
        )
    },
    @{
        Name = 'durable update recovery lifecycle transitions'
        Output = Join-Path $buildDirectory 'update_recovery_transition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_save.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_transition.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_transition_tests.cpp')
        )
    },
    @{
        Name = 'redacted update recovery operator status'
        Output = Join-Path $buildDirectory 'update_recovery_status_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_checkpoint_store.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_boot_guard.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_boot.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_save.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_transition.cpp'),
            (Join-Path $projectRoot 'firmware\components\update\src\update_recovery_status.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_status_tests.cpp')
        )
    },
    @{
        Name = 'versioned update recovery diagnostic event'
        Output = Join-Path $buildDirectory 'update_recovery_diagnostics_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\logger.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\test_support\memory_log_sink.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_diagnostics_tests.cpp')
        )
    },
    @{
        Name = 'versioned position sharing UI diagnostic event'
        Output = Join-Path $buildDirectory 'position_sharing_ui_diagnostics_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\logger.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\position_sharing_ui_diagnostics.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\test_support\memory_log_sink.cpp'),
            (Join-Path $projectRoot 'tests\host\position_sharing_ui_diagnostics_tests.cpp')
        )
    },
    @{
        Name = 'update-recovery diagnostic operator decoding'
        Output = Join-Path $buildDirectory 'update_recovery_diagnostic_operator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_diagnostic_operator_tests.cpp')
        )
    },
    @{
        Name = 'bounded production ring log sink'
        Output = Join-Path $buildDirectory 'ring_log_sink_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\logger.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\ring_log_sink.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'tests\host\ring_log_sink_tests.cpp')
        )
    },
    @{
        Name = 'position-sharing UI diagnostic operator decoding'
        Output = Join-Path $buildDirectory 'position_sharing_ui_diagnostic_operator_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\position_sharing_ui_diagnostics.cpp'),
            (Join-Path $projectRoot 'tests\host\position_sharing_ui_diagnostic_operator_tests.cpp')
        )
    },
    @{
        Name = 'semantic update recovery presentation'
        Output = Join-Path $buildDirectory 'update_recovery_presentation_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\update_recovery_presentation.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\test_support\fake_local_interface.cpp'),
            (Join-Path $projectRoot 'tests\host\update_recovery_presentation_tests.cpp')
        )
    },
    @{
        Name = 'portable-client target composition'
        Output = Join-Path $buildDirectory 'portable_client_composition_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\power\src\power_state.cpp'),
            (Join-Path $projectRoot 'firmware\components\ui\src\local_interface.cpp'),
            (Join-Path $projectRoot 'firmware\targets\portable_client\src\portable_client_composition.cpp'),
            (Join-Path $projectRoot 'tests\host\portable_client_composition_tests.cpp')
        )
    },
    @{
        Name = 'critical alert ingress'
        Output = Join-Path $buildDirectory 'critical_alert_ingress_tests.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert.cpp'),
            (Join-Path $projectRoot 'tests\host\critical_alert_ingress_tests.cpp')
        )
    },
    @{
        Name = 'packet codec CLI'
        Output = Join-Path $buildDirectory 'packet_codec_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\protocol\src\packet_codec.cpp'),
            (Join-Path $projectRoot 'tools\PacketCodecCli.cpp')
        )
        Run = $false
    },
    @{
        Name = 'critical alert bridge CLI'
        Output = Join-Path $buildDirectory 'critical_alert_bridge_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack.cpp'),
            (Join-Path $projectRoot 'firmware\components\integration\src\critical_alert_ack_responder.cpp'),
            (Join-Path $projectRoot 'tools\CriticalAlertBridgeCli.cpp')
        )
        Run = $false
    },
    @{
        Name = 'group load CLI'
        Output = Join-Path $buildDirectory 'group_load_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\radio\src\lora_airtime.cpp'),
            (Join-Path $projectRoot 'firmware\components\simulation\src\group_load_model.cpp'),
            (Join-Path $projectRoot 'tools\GroupLoadCli.cpp')
        )
        Run = $false
    },
    @{
        Name = 'position-sharing UI diagnostic CLI'
        Output = Join-Path $buildDirectory 'position_sharing_ui_diagnostic_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\position_sharing_ui_diagnostics.cpp'),
            (Join-Path $projectRoot 'tools\PositionSharingUiDiagnosticCli.cpp')
        )
        Run = $false
    },
    @{
        Name = 'update-recovery diagnostic CLI'
        Output = Join-Path $buildDirectory 'update_recovery_diagnostic_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'tools\UpdateRecoveryDiagnosticCli.cpp')
        )
        Run = $false
    },
    @{
        Name = 'unified OpenTrail diagnostic CLI'
        Output = Join-Path $buildDirectory 'opentrail_diagnostic_cli.exe'
        Sources = @(
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\position_sharing_ui_diagnostics.cpp'),
            (Join-Path $projectRoot 'firmware\components\diagnostics\src\update_recovery_diagnostics.cpp'),
            (Join-Path $projectRoot 'tools\OpenTrailDiagnosticCli.cpp')
        )
        Run = $false
    }
)

foreach ($build in $builds) {
    $buildArguments = @(if ($build.ContainsKey('Arguments')) { $build.Arguments })
    & $compiler @buildArguments @commonArguments @($build.Sources) '-o' $build.Output
    if ($LASTEXITCODE -ne 0) {
        throw "$($build.Name) compilation failed with exit code $LASTEXITCODE."
    }

    if (-not $build.ContainsKey('Run') -or $build.Run) {
        $runArguments = @(if ($build.ContainsKey('RunArguments')) { $build.RunArguments })
        & $build.Output @runArguments
        if ($LASTEXITCODE -ne 0) {
            throw "$($build.Name) tests failed with exit code $LASTEXITCODE."
        }
    }
}

$diagnosticCli = Join-Path $buildDirectory 'position_sharing_ui_diagnostic_cli.exe'
$diagnosticOutput = & $diagnosticCli 'OTPD0=C0012040' 2>&1
if ($LASTEXITCODE -ne 0 -or
    $diagnosticOutput -ne 'event=presentation outcome=succeeded notice=stopped reason=none frame_presented=1 state_changed=0 sharing_contained=0 sensitive_detail_redacted=1') {
    throw 'Position-sharing UI diagnostic CLI canonical smoke test failed.'
}
$invalidDiagnostic = Invoke-ExpectedNativeFailure $diagnosticCli 'OTPD0=c0012040'
if ($invalidDiagnostic.ExitCode -eq 0 -or
    $invalidDiagnostic.Text -ne 'OTPD0 decode failed: invalid_message') {
    throw 'Position-sharing UI diagnostic CLI invalid-input smoke test failed.'
}

$recoveryDiagnosticCli = Join-Path $buildDirectory 'update_recovery_diagnostic_cli.exe'
$recoveryDiagnosticOutput = & $recoveryDiagnosticCli 'OTRD0=D0105084' 2>&1
if ($LASTEXITCODE -ne 0 -or
    $recoveryDiagnosticOutput -ne 'operation=boot state=operational reason=clean_baseline action=continue_operation operation_succeeded=1 normal_operation_blocked=0 attention_required=0 reboot_required=0 confirmation_required=0 cleanup_required=0 sensitive_detail_redacted=1') {
    throw 'Update-recovery diagnostic CLI canonical smoke test failed.'
}
$invalidRecovery = Invoke-ExpectedNativeFailure $recoveryDiagnosticCli 'OTRD0=d0105084'
if ($invalidRecovery.ExitCode -eq 0 -or
    $invalidRecovery.Text -ne 'OTRD0 decode failed: invalid_message') {
    throw 'Update-recovery diagnostic CLI invalid-input smoke test failed.'
}

$unifiedDiagnosticCli = Join-Path $buildDirectory 'opentrail_diagnostic_cli.exe'
$unifiedPositionOutput = & $unifiedDiagnosticCli 'OTPD0=C0012040' 2>&1
if ($LASTEXITCODE -ne 0 -or
    $unifiedPositionOutput -ne 'record=position_ui event=presentation outcome=succeeded notice=stopped reason=none frame_presented=1 state_changed=0 sharing_contained=0 sensitive_detail_redacted=1') {
    throw 'Unified diagnostic CLI position-record smoke test failed.'
}
$unifiedRecoveryOutput = & $unifiedDiagnosticCli 'OTRD0=D0105084' 2>&1
if ($LASTEXITCODE -ne 0 -or
    $unifiedRecoveryOutput -ne 'record=update_recovery operation=boot state=operational reason=clean_baseline action=continue_operation operation_succeeded=1 normal_operation_blocked=0 attention_required=0 reboot_required=0 confirmation_required=0 cleanup_required=0 sensitive_detail_redacted=1') {
    throw 'Unified diagnostic CLI recovery-record smoke test failed.'
}
$invalidUnified = Invoke-ExpectedNativeFailure $unifiedDiagnosticCli 'OTXX0=00000000'
if ($invalidUnified.ExitCode -eq 0 -or
    $invalidUnified.Text -ne 'diagnostic decode failed: unsupported_record') {
    throw 'Unified diagnostic CLI unsupported-record smoke test failed.'
}
$malformedUnified = Invoke-ExpectedNativeFailure $unifiedDiagnosticCli 'OTPD0=c0012040'
if ($malformedUnified.ExitCode -eq 0 -or
    $malformedUnified.Text -ne 'position_ui decode failed: invalid_message') {
    throw 'Unified diagnostic CLI malformed-record smoke test failed.'
}
}

# Python shard: the Python host suites through the Windows simulator.
if ($runPython) {
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\firmwright_hooks_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Firmwright Claude Code hook tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\f7_bench_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'F7 bench record tool tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\repeater_power_session_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Repeater power session and relay budget tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\pc_member_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'PC member tool tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\pc_member_groups_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'PC member tool group tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\pc_member_direct_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'PC member tool direct chat tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\pc_member_gui_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'PC member tool test page tests failed.'
}

& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gateway_link_client_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Gateway link test client tests failed.'
}

# D-465: the board's TLS code against a stand-in server; builds the pinned Mbed TLS.
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\gateway_tls_link_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Secure gateway link tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot147_heltec_v4_live_status_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-147 Heltec V4 live-status authority tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot147_heltec_v4_live_status_success_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-147 Heltec V4 live-status success record tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot164_heltec_v4_ble_pairing_window_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-164 Heltec V4 BLE pairing-window authority tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot164_heltec_v4_ble_pairing_window_v0_receipt_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-164 Heltec V4 BLE pairing-window V0 receipt tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot164_heltec_v4_ble_pairing_window_v1_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-164 Heltec V4 BLE pairing-window V1 authority tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot164_heltec_v4_ble_pairing_window_v1_success_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-164 Heltec V4 BLE pairing-window V1 success record tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\protected_storage_transition_evidence_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Protected-storage transition evidence verifier tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\heltec_v4_protected_storage_recovery_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 protected-storage recovery-bundle tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\heltec_v4_protected_storage_provider_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 protected-storage provider-plan tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\protected_root_rollback_floor_descriptor_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 rollback-floor descriptor viability plan tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\protected_root_secure_version_floor_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 SECURE_VERSION rollback-floor viability plan tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\heltec_v4_protected_root_inventory_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 protected-root inventory-plan tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\protected_root_inventory_reader_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 protected-root inventory reader-route plan tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\protected_root_configuration_security_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'Heltec V4 protected-root configuration/security plan tests failed.'
}


& (Join-Path $projectRoot 'tests\host\wio_tracker_l1_preflight_tests.ps1')
if (-not $?) {
    throw 'Wio Tracker L1 preflight host tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\meshcore_channel_lease_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "MeshCore channel lease tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\meshcore_gnss_status_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "MeshCore GNSS status tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\wio_tracker_l1_gnss_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Wio Tracker L1 GNSS authority tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\wio_tracker_l1_gnss_lifecycle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Wio Tracker L1 GNSS lifecycle tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\windows_usb_candidate_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Windows USB candidate tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\meshcore_runtime_evidence_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "MeshCore runtime evidence tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\loader_inspection_view_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Loader inspection view tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\field_test_log_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Field-test log tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\pilot_result_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Four-person pilot result tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_benchmark_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Crypto benchmark evidence tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_benchmark_readiness_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "OTCBR0 candidate-readiness tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_candidate_source_lock_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "OTCSL0 candidate source-lock admission tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_mbedtls_static_eligibility_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCMSE0 Mbed TLS static-eligibility tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_candidate_acquisition_inspection_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCAI0 candidate acquisition-inspection tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_libsodium_managed_import_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTLMI0 libsodium managed-import tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_libsodium_source_lock_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCSLA0 libsodium source-lock admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_monocypher_source_lock_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTMSLA0 Monocypher source-lock admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_received_target_profile_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTRTPA0 exact received-target profile admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_mbedtls_psa_source_lock_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTMPSLA0 mbedTLS/PSA source-lock admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_final_candidate_build_configuration_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCBCGA0 final candidate build-configuration admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_api_config_acceptance_contract_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCAC0 per-candidate API/config acceptance-contract tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_mbedtls_api_config_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCAPIA0 mbedTLS/PSA API/config admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_libsodium_api_config_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTLAPIA0 libsodium API/config admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_monocypher_api_config_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTMAPIA0 Monocypher API/config admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_second_node_target_profile_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTRTPA1 second-node exact-profile admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}
& $python.Source (Join-Path $projectRoot 'tests\host\crypto_candidate_import_build_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCIBC1 candidate import/build admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot121_local_primitive_frame_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-121 local-primitive frame tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot123_monocypher_frame_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-123 Monocypher frame tests failed with exit code {0}.' -f $LASTEXITCODE)
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot123_monocypher_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-123 Monocypher runner tests failed with exit code {0}.' -f $LASTEXITCODE)
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot125_monocypher_retry_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-125 Monocypher retry authority host tests failed.'
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot125_monocypher_retry_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-125 Monocypher retry runner host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot126_monocypher_retry_abort_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-126 Monocypher retry abort host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot127_monocypher_retry_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-127 Monocypher retry authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot127_monocypher_retry_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-127 Monocypher retry runner host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot128_monocypher_retry_abort_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-128 Monocypher second corrective-retry abort host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot129_monocypher_firmware_contract_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-129 Monocypher firmware contract host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot129_monocypher_protocol_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-129 Monocypher protocol runner host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot132_monocypher_protocol_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-132 Monocypher opaque-preamble protocol runner host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot135_monocypher_protocol_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-135 Monocypher byte-bounded opaque-preamble protocol runner host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot139_monocypher_quiet_target_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-139 Monocypher quiet-target host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot140_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-140 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot140_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-140 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot140_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-140 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot142_monocypher_corrected_target_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-142 corrected Monocypher target host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot143_monocypher_corrected_target_build_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-143 corrected Monocypher build-evidence host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot143_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-143 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot143_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-143 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot143_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-143 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot144_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-144 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot144_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-144 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot144_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-144 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot144_monocypher_binding_consistency_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-144 Monocypher binding-consistency host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot130_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-130 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot131_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-131 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot131_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-131 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot131_monocypher_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-131 Monocypher abort record host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot133_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-133 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot133_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-133 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot133_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-133 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot133_monocypher_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-133 Monocypher abort record host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot136_monocypher_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-136 Monocypher restoration-safe coordinator host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot136_monocypher_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-136 Monocypher executable bundle/authority host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot136_monocypher_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-136 Monocypher hardware adapter host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot137_monocypher_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-137 Monocypher abort record host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\ot146_monocypher_success_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw 'OT-146 Monocypher success record host tests failed.'
}
& $python.Source (Join-Path $projectRoot 'tests\host\crypto_radio_profile_contract_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTRPF0 direct-radio profile evidence-contract tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_radio_profile_execution_contract_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTRPX1 direct-radio execution-contract tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_radio_profile_evidence_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTRPE1/OTRPA1 direct-radio evidence/admission tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_benchmark_execution_plan_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTCBR1/OTCBX1 successor-readiness/plan tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_phase_two_reconciliation_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTP2CR0 Phase 2 corpus reconciliation tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_noise_xk_radio_cost_preparation_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTNXRP0 Noise XK radio-cost preparation tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_cost_target_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT153FW0 Noise XK radio firmware target tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT153NXR0 Noise XK radio runner tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT153NXBP0 Noise XK executable bundle tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT153NXCR0 Noise XK restoration coordinator tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT154NXRA0 Noise XK radio preparation/authority tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot153_noise_xk_radio_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT153NXHA0 Noise XK hardware adapter tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot155_noise_xk_radio_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT155NXAR0 Noise XK radio abort-record tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\noise_xk_buffered_receipt_endpoint_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Buffered Noise XK receipt endpoint tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\noise_xk_ready_composition_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Ready-first buffered Noise XK composition tests failed with exit code {0}.' -f $LASTEXITCODE)
}

foreach ($readinessTest in @('noise_xk_ready_firmware_source_tests.py', 'noise_xk_solicited_endpoint_tests.py', 'noise_xk_solicited_runner_tests.py')) {
    & $python.Source (Join-Path $projectRoot ('tests\host\' + $readinessTest))
    if ($LASTEXITCODE -ne 0) {
        throw ('Solicited readiness validation failed: {0} (exit {1}).' -f $readinessTest, $LASTEXITCODE)
    }
}

& $python.Source (Join-Path $projectRoot 'tests\host\noise_xk_role_recovery_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Per-role Noise XK recovery coordinator tests failed with exit code {0}.' -f $LASTEXITCODE)
}

foreach ($executionTest in @('noise_xk_solicited_coordinator_tests.py', 'noise_xk_solicited_backend_tests.py', 'noise_xk_solicited_execution_tests.py', 'noise_xk_solicited_bundle_tests.py', 'noise_xk_retry_diagnostics_tests.py', 'noise_xk_diagnostic_execution_tests.py', 'noise_xk_startup_execution_tests.py')) {
    & $python.Source (Join-Path $projectRoot ('tests\host\' + $executionTest))
    if ($LASTEXITCODE -ne 0) {
        throw ('Solicited execution validation failed: {0} (exit {1}).' -f $executionTest, $LASTEXITCODE)
    }
}

& $python.Source (Join-Path $projectRoot 'tests\host\noise_xk_bound_backend_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Bound Noise XK backend tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\noise_xk_source_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Noise XK source bundle tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot156_noise_xk_radio_runtime_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-156 reset-aware Noise XK runtime tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot156_noise_xk_radio_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-156 reset-aware Noise XK runner tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot157_noise_xk_radio_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-157 reset-aware Noise XK coordinator tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot157_noise_xk_radio_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-157 reset-aware Noise XK hardware-adapter tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot157_noise_xk_radio_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-157 reset-aware Noise XK bundle tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot158_noise_xk_radio_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT158NXRA0 reset-aware Noise XK radio preparation/authority tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot159_noise_xk_radio_preconsumption_blockage_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT159NXB0 Noise XK pre-consumption blockage tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot160_noise_xk_radio_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-160 corrected Noise XK coordinator tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot160_noise_xk_radio_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-160 corrected Noise XK hardware-adapter tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot161_noise_xk_radio_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-161 corrected Noise XK bundle tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot162_noise_xk_radio_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT162NXRA0 corrected Noise XK radio preparation/authority tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot163_noise_xk_radio_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT163NXAR0 Noise XK radio abort-record tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_matched_resource_accounting_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OTMRAC1/OTMRAR1 matched-resource successor tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot149_mbedtls_psa_harness_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-149 mbedTLS/PSA target harness tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot149_mbedtls_psa_frame_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-149 mbedTLS/PSA strict-frame tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_builder_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA four-build orchestration tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_bundle_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA executable/resource bundle tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_protocol_runner_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA two-gate protocol tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot151_mbedtls_psa_corrected_target_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-151 corrected mbedTLS/PSA target tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot151_mbedtls_psa_failure_transcript_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-151 mbedTLS/PSA early-failure transcript tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot151_mbedtls_psa_abort_record_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-151 mbedTLS/PSA abort-record tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_coordinator_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA restoration-safe coordinator tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_execution_authority_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA preparation/authority tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\mbedtls_comparison_execution_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Corrected mbedTLS comparison execution tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\mbedtls_comparison_hardware_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Corrected mbedTLS comparison hardware composition tests failed with exit code {0}.' -f $LASTEXITCODE)
}

foreach ($captureTest in @('libsodium_capture_protocol_tests.py', 'libsodium_capture_execution_tests.py', 'libsodium_capture_hardware_tests.py', 'libsodium_capture_scheduling_tests.py')) {
    & $python.Source (Join-Path $projectRoot ('tests\host\' + $captureTest))
    if ($LASTEXITCODE -ne 0) {
        throw ('Libsodium capture validation failed: {0} (exit {1}).' -f $captureTest, $LASTEXITCODE)
    }
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_hardware_adapter_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA hardware adapter tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\ot150_mbedtls_psa_binding_consistency_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('OT-150 mbedTLS/PSA cross-layer binding tests failed with exit code {0}.' -f $LASTEXITCODE)
}


& $python.Source (Join-Path $projectRoot 'tests\host\heltec_v4_radio_diag_source_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw ('Heltec V4 radio diagnostic source tests failed with exit code {0}.' -f $LASTEXITCODE)
}

& $python.Source (Join-Path $projectRoot 'tests\host\heltec_compact_footer_build_evidence_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "OTFBL0 compact-footer build-evidence tests failed with exit code $LASTEXITCODE."
}
& $python.Source (Join-Path $projectRoot 'tests\host\android_release_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Android operational-release admission tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\v1_v15_scope_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "V1/V1.5 scope-admission tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\ble_pairing_replacement_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "BLE pairing/replacement contract tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_runtime_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_runtime_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_operator_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_operator_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_backup_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_backup_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_backup_operator_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_backup_operator_tests.py failed.' }
& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_diagnostics_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_diagnostics_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_diagnostics_operator_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_diagnostics_operator_tests.py failed.' }


& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_endpoint_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_endpoint_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_hardware_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_hardware_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_execution_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_execution_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_package_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_package_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_control_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_control_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_replay_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_replay_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_nvs_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_nvs_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_lifecycle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_lifecycle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_console_lifecycle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_console_lifecycle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_control_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_control_tests.py failed.' }

& $python.Source -B (Join-Path $projectRoot 'tools\Test-SecuritySyncDiagnostic.py')
if ($LASTEXITCODE -ne 0) { throw 'Test-SecuritySyncDiagnostic.py failed.' }

if (-not $SkipSecurityOperators) {
    & $python.Source -B (Join-Path $projectRoot 'tools\Test-SecuritySyncOperator.py')
    if ($LASTEXITCODE -ne 0) { throw 'Test-SecuritySyncOperator.py failed.' }
}

& $python.Source -B (Join-Path $projectRoot 'tools\Test-SecurityReceiptBoundary.py')
if ($LASTEXITCODE -ne 0) { throw 'Test-SecurityReceiptBoundary.py failed.' }

if (-not $SkipSecurityOperators) {
    & $python.Source -B (Join-Path $projectRoot 'tools\Test-SecurityReceiptOperator.py')
    if ($LASTEXITCODE -ne 0) { throw 'Test-SecurityReceiptOperator.py failed.' }
}

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_lifecycle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_lifecycle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_readback_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_readback_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_observation_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_observation_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_timing_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_timing_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_runtime_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_runtime_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_execution_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_execution_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_operator_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_operator_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_operator_integration_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_operator_integration_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_input_isolated_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_input_isolated_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_runtime_bundle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_runtime_bundle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_execution_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_execution_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_operator_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_operator_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_operator_integration_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_operator_integration_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_isolated_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_isolated_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_lifecycle_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_lifecycle_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_readback_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_readback_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_stage_observation_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_stage_observation_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_target_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_target_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_policy_capture_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_policy_capture_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\entropy_runtime_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'entropy_runtime_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\security_eval_nvs_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'security_eval_nvs_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\crypto_monocypher_corrected_resource_accounting_tests.py')
if ($LASTEXITCODE -ne 0) { throw 'crypto_monocypher_corrected_resource_accounting_tests.py failed.' }

& $python.Source (Join-Path $projectRoot 'tests\host\serialized_secure_random_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Serialized secure-random lifecycle tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\secure_lora_contract_admission_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Secure-LoRa contract tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\future_concepts_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Future-concepts governance tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\map_package_manifest_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Map-package manifest tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\efuse_rehearsal_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "eFuse rehearsal tool tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tests\host\publication_safety_tests.py')
if ($LASTEXITCODE -ne 0) {
    throw "Publication-safety scanner tests failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tools\Test-PublicationSafety.py') --root $projectRoot
if ($LASTEXITCODE -ne 0) {
    throw "Publication-safety tracked-content scan failed with exit code $LASTEXITCODE."
}

& $python.Source (Join-Path $projectRoot 'tools\Test-FirmwareBundleSignatureVector.py')
if ($LASTEXITCODE -ne 0) {
    throw "Cross-tool firmware-bundle signature-vector verification failed with exit code $LASTEXITCODE."
}

& (Join-Path $projectRoot 'tools\Test-WindowsSimulator.ps1')
if (-not $?) {
    throw 'Windows simulator validation failed.'
}
}

# Current-source regression includes all five invitation suites, invitation and
# confirmation target bodies, confirmation owner and protected BLE backend.
# Historical proof runners remain available unchanged for exact proof replay.
# The Security shards each run one part of it in parallel CI jobs.
if ($securityPart) {
$currentSourceProofRoot = Join-Path $buildDirectory 'current-source-security-proof'
& $python.Source -X utf8 -B (Join-Path $projectRoot 'tests\host\security_current_source_ci.py') --output-root $currentSourceProofRoot --part $securityPart
if ($LASTEXITCODE -ne 0) { throw 'Current-source security regression matrix failed.' }
}

# The complete operator wrappers (CI runs them as separate jobs).
if ($runPython) {

# Exact invitation candidate operator: synthetic boundary and isolated launch tests.
if (-not $SkipSecurityOperators) {
    & $python.Source -X utf8 -B (Join-Path $projectRoot 'tools\Test-SecurityInvitationOperator.py')
    if ($LASTEXITCODE -ne 0) { throw 'Test-SecurityInvitationOperator.py failed.' }
}

if (-not $SkipSecurityOperators) {
    & $python.Source -X utf8 -B (Join-Path $projectRoot 'tools\Test-SecurityDeadlineOperator.py')
    if ($LASTEXITCODE -ne 0) { throw 'Test-SecurityDeadlineOperator.py failed.' }
}
}

# Every failure above throws. A shard can end on a deliberately failing native
# smoke command, so report success explicitly instead of its exit code.
exit 0
